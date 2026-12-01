#include "Renderer.hpp"
#include "World.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <csignal>
#include <string>

using namespace gen;

static void printUsage() {
    std::printf(
        "GENÈSE — simulation d'écosystème évolutif\n\n"
        "Usage : ./genese [options]\n"
        "  --seed N          graine du monde (défaut 42)\n"
        "  --headless TICKS  simulation sans fenêtre, affiche les statistiques\n"
        "  --report N        intervalle d'affichage en mode headless (défaut 2000)\n"
        "  --pop N           population initiale\n"
        "  --zoom Z          zoom initial de la caméra\n"
        "  --warmup TICKS    fait évoluer le monde N ticks avant d'ouvrir la fenêtre\n"
        "  --profile         (headless) temps moyen de chaque phase du tick\n"
        "  --save FICHIER    sauvegarde le monde (fin de simulation, Ctrl-C, F5 dans la fenêtre)\n"
        "  --load FICHIER    reprend un monde sauvegardé, exactement là où il s'était arrêté\n"
        "  --checkpoint N    (headless) sauvegarde aussi tous les N ticks (défaut : 100000 avec --save)\n"
        "  --bench FRAMES    mesure le temps de rendu (sans vsync) puis quitte\n"
        "  --tree            ouvre l'arbre phylogénétique au démarrage\n"
        "  --scale K         taille du monde (x K en largeur et hauteur ; 2 = 4x la surface)\n"
        "  --threads N       nombre de threads (défaut : tous les cœurs ; 1 = séquentiel)\n"
        "  --shot FRAMES     capture d'écran après N images puis quitte (test)\n"
        "  -h, --help        cette aide\n");
}

static std::atomic<bool> g_stop{false};
static void onSignal(int) { g_stop = true; }

static bool saveWorld(const World& w, const std::string& path) {
    std::string err;
    if (!w.save(path, &err)) {
        std::fprintf(stderr, "\n⚠ Sauvegarde impossible : %s\n", err.c_str());
        return false;
    }
    return true;
}

static int runHeadless(World& w, uint64_t ticks, uint64_t report, const std::string& savePath,
                       uint64_t checkpoint) {
    std::signal(SIGINT, onSignal);  // Ctrl-C : on sauvegarde avant de quitter
    std::signal(SIGTERM, onSignal);
    auto t0 = std::chrono::steady_clock::now();
    std::printf("%9s %6s %6s %6s %6s %7s %5s %6s %6s %6s %6s %6s\n", "tick", "pop", "herb", "omni", "carn",
                "espèces", "étab", "taille", "vit", "vision", "régime", "gén");
    size_t evShown = 0;
    uint64_t evTick = 0;
    uint64_t done = 0;
    for (uint64_t t = 0; t < ticks && !g_stop; ++t) {
        w.step();
        done++;
        if (!savePath.empty() && checkpoint > 0 && w.tick % checkpoint == 0) saveWorld(w, savePath);
        if ((w.tick - 1) % report == 0 && !w.history.empty()) {
            const StatSample& s = w.history.back();
            std::printf("%9llu %6d %6d %6d %6d %7d %5d %6.2f %6.2f %6.0f %6.2f %6d\n", (unsigned long long)s.tick, s.pop,
                        s.herb, s.omni, s.carn, s.speciesAlive, s.speciesEstablished, s.avgSize, s.avgSpeed,
                        s.avgSense, s.avgDiet, s.maxGeneration);
            std::printf("          social : agrégation parenté %.2f× / tous %.2f× · contacts avec sa parenté (hasard) %2.0f%% · attaques intra-espèce %2.0f%% · "
                        "chasses à plusieurs %2.0f%% · sens des signaux %.2f · dons %.2f‰ (parenté %2.0f%%, "
                        "réciproques %2.0f%%) · marquage %2.0f%%\n",
                        s.kinAggregation, s.allAggregation, 100 * s.contactKin, 100 * s.intraAttack, 100 * s.coopKill, s.signalMeaning,
                        s.giftRate, 100 * s.giftKin, 100 * s.giftReciprocal, 100 * s.markRate);
            std::printf("          cerveau : %.1f neurones · plasticité %.3f · apprentissage ×%.2f · enfance %.0f ticks · "
                        "bonnes bouchées %2.0f%% (hasard %2.0f%%) · mêmes individus jeunes %2.0f%% → adultes %2.0f%% (n=%d)\n",
                        s.avgNeurons, s.avgPlasticity, s.learningIndex, s.avgMaturity, 100 * s.foodChoice,
                        100 * s.foodChance, 100 * s.choiceYoung, 100 * s.choiceOld, s.choiceSample);
            std::printf("          monde : malades %2.0f%% (virulence %.2f) · diversité immunitaire %.2f · "
                        "dialectes %.3f (hasard %.3f)\n",
                        100 * s.prevalence, s.avgVirulence, s.markerDiversity, s.dialect, s.dialectChance);
            std::printf("          faune : insectes %d · gibier %d · poissons %d · prises %d/%d/%d · assoiffés %2.0f%%\n",
                        s.insects, s.game, s.fish, s.caught[0], s.caught[1], s.caught[2], 100 * s.thirsty);
            // événements récents (ordre chronologique)
            std::vector<const Event*> fresh;
            for (const auto& e : w.events)
                if (e.tick > evTick || (evShown == 0 && e.tick == 0)) fresh.push_back(&e);
            for (auto it = fresh.rbegin(); it != fresh.rend(); ++it)
                std::printf("          · [%llu] %s\n", (unsigned long long)(*it)->tick, (*it)->text.c_str());
            if (!w.events.empty()) evTick = w.events.front().tick;
            evShown = 1;
            std::fflush(stdout);
        }
    }
    if (g_stop) std::printf("\nInterrompu au tick %llu.\n", (unsigned long long)w.tick);
    if (!savePath.empty() && saveWorld(w, savePath))
        std::printf("Monde sauvegardé dans %s (tick %llu) : reprise avec --load %s\n", savePath.c_str(),
                    (unsigned long long)w.tick, savePath.c_str());
    ticks = done;
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("\nMonde %.0f x %.0f, %d threads.\n", w.cfg.worldW, w.cfg.worldH, w.threadCount());
    std::printf("%llu ticks en %.1f s (%.0f ticks/s). Naissances %llu, morts %llu, prédations %llu.\n",
                (unsigned long long)ticks, secs, ticks / secs, (unsigned long long)w.totalBirths,
                (unsigned long long)w.totalDeaths, (unsigned long long)w.totalKills);

    if (w.profiling && w.prof.ticks) {
        const auto& p = w.prof;
        double k = 1.0 / p.ticks, tot = (p.plants + p.grid + p.sense + p.act + p.life + p.stats) * k;
        std::printf("Profil (ms/tick, %d créatures à la fin) : végétation %.3f · grille %.3f · perception %.3f · "
                    "actions %.3f · naissances/morts %.3f · stats %.3f · total %.3f\n",
                    (int)w.creatures.size(), p.plants * k, p.grid * k, p.sense * k, p.act * k, p.life * k,
                    p.stats * k, tot);
    }
    std::vector<const Species*> alive;
    for (const auto& s : w.species)
        if (s.alive > 0) alive.push_back(&s);
    std::sort(alive.begin(), alive.end(), [](auto a, auto b) { return a->alive > b->alive; });
    std::printf("\nEspèces dominantes :\n");
    for (size_t i = 0; i < std::min<size_t>(8, alive.size()); ++i) {
        const Species* s = alive[i];
        std::printf("  %-14s %5d ind.  %-10s taille %.2f  vit %.2f  vision %.0f  âge %llu\n", s->name.c_str(),
                    s->alive, dietLabel(s->rep.diet), s->rep.size, s->rep.speed, s->rep.sense,
                    (unsigned long long)(w.tick - s->born));
    }
    return 0;
}

int main(int argc, char** argv) {
    Config cfg;
    uint64_t headless = 0, report = 2000;
    int shot = 0;
    float scale = 1.f;
    bool tree = false;
    int bench = 0;
    std::string savePath, loadPath;
    uint64_t checkpoint = 0;
    bool profile = false;
    uint64_t warmup = 0;
    float zoom = 0;
    for (int i = 1; i < argc; ++i) {
        auto next = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Option %s : valeur manquante\n", name);
                std::exit(1);
            }
            return argv[++i];
        };
        if (!std::strcmp(argv[i], "--seed")) cfg.seed = std::strtoull(next("--seed"), nullptr, 10);
        else if (!std::strcmp(argv[i], "--headless")) headless = std::strtoull(next("--headless"), nullptr, 10);
        else if (!std::strcmp(argv[i], "--report")) report = std::max<uint64_t>(1, std::strtoull(next("--report"), nullptr, 10));
        else if (!std::strcmp(argv[i], "--shot")) shot = std::atoi(next("--shot"));
        else if (!std::strcmp(argv[i], "--threads")) cfg.threads = std::atoi(next("--threads"));
        else if (!std::strcmp(argv[i], "--scale")) scale = std::max(0.25f, (float)std::atof(next("--scale")));
        else if (!std::strcmp(argv[i], "--tree")) tree = true;
        else if (!std::strcmp(argv[i], "--zoom")) zoom = (float)std::atof(next("--zoom"));
        else if (!std::strcmp(argv[i], "--warmup")) warmup = std::strtoull(next("--warmup"), nullptr, 10);
        else if (!std::strcmp(argv[i], "--profile")) profile = true;
        else if (!std::strcmp(argv[i], "--save")) savePath = next("--save");
        else if (!std::strcmp(argv[i], "--load")) loadPath = next("--load");
        else if (!std::strcmp(argv[i], "--checkpoint")) checkpoint = std::strtoull(next("--checkpoint"), nullptr, 10);
        else if (!std::strcmp(argv[i], "--bench")) bench = std::atoi(next("--bench"));
        else if (!std::strcmp(argv[i], "--pop")) cfg.initialPopulation = std::atoi(next("--pop"));
        else if (!std::strcmp(argv[i], "-h") || !std::strcmp(argv[i], "--help")) { printUsage(); return 0; }
        else { std::fprintf(stderr, "Option inconnue : %s\n", argv[i]); printUsage(); return 1; }
    }

    if (scale != 1.f) {  // agrandit le monde ; populations proportionnelles à la surface
        float a = scale * scale;
        cfg.worldW = std::round(cfg.worldW * scale / cfg.gridCell) * cfg.gridCell;
        cfg.worldH = std::round(cfg.worldH * scale / cfg.gridCell) * cfg.gridCell;
        cfg.initialPopulation = (int)(cfg.initialPopulation * a);
        cfg.minPopulation = (int)(cfg.minPopulation * a);
        cfg.maxPopulation = (int)(cfg.maxPopulation * a);
    }
    World world(cfg);
    if (!loadPath.empty()) {
        std::string err;
        if (!world.load(loadPath, &err)) {
            std::fprintf(stderr, "Reprise impossible : %s\n", err.c_str());
            return 1;
        }
        std::fprintf(stderr, "Monde repris : %s, tick %llu, %zu créatures, %zu espèces apparues.\n", loadPath.c_str(),
                     (unsigned long long)world.tick, world.creatures.size(), world.species.size());
    }
    if (!savePath.empty() && checkpoint == 0) checkpoint = 100000;
    // Fait évoluer le monde avant de commencer, avec une progression visible dans le terminal
    if (warmup > 0) {
        auto t0 = std::chrono::steady_clock::now();
        for (uint64_t t = 0; t < warmup; ++t) {
            world.step();
            if ((t + 1) % 1000 == 0 || t + 1 == warmup) {
                double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                double eta = el / (t + 1) * (warmup - t - 1);
                std::fprintf(stderr, "\rÉvolution préalable : %llu / %llu ticks (%3.0f %%) · %zu créatures · reste ~%.0f s   ",
                             (unsigned long long)(t + 1), (unsigned long long)warmup, 100.0 * (t + 1) / warmup,
                             world.creatures.size(), eta);
            }
        }
        std::fprintf(stderr, "\n");
    }
    world.profiling = profile;
    if (headless > 0) return runHeadless(world, headless, report, savePath, checkpoint);

    Renderer r(world, bench > 0);
    r.setTreeOpen(tree);
    r.setZoom(zoom);
    // Une fenêtre ouverte sur une sauvegarde est une branche : F5 ne doit pas écraser
    // le fichier d'une évolution longue qui tourne peut-être encore.
    std::string viewSave = "genese.sav";
    if (!loadPath.empty()) {
        size_t dot = loadPath.rfind(".sav");
        viewSave = (dot != std::string::npos ? loadPath.substr(0, dot) : loadPath) + "-branche.sav";
    }
    r.setSavePath(savePath.empty() ? viewSave : savePath);
    r.run(shot, "capture.png", bench);
    return 0;
}
