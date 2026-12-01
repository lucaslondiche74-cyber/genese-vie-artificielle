// Sauvegarde et reprise complètes d'un monde : tout l'état est écrit, y compris le
// générateur aléatoire, si bien qu'une reprise continue EXACTEMENT comme si la
// simulation ne s'était jamais arrêtée.
#include "World.hpp"
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace gen {

namespace {

constexpr char MAGIC[8] = {'G', 'E', 'N', 'E', 'S', 'E', 'S', 'V'};
constexpr uint32_t VERSION = 3;

struct Writer {
    FILE* f;
    bool ok = true;
    void raw(const void* p, size_t n) {
        if (ok && n && std::fwrite(p, 1, n, f) != n) ok = false;
    }
    template <class T>
    void pod(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        raw(&v, sizeof v);
    }
    template <class T>
    void vec(const std::vector<T>& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        pod((uint64_t)v.size());
        raw(v.data(), v.size() * sizeof(T));
    }
    void str(const std::string& s) {
        pod((uint64_t)s.size());
        raw(s.data(), s.size());
    }
};

struct Reader {
    FILE* f;
    bool ok = true;
    void raw(void* p, size_t n) {
        if (ok && n && std::fread(p, 1, n, f) != n) ok = false;
    }
    template <class T>
    void pod(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        raw(&v, sizeof v);
    }
    uint64_t count(uint64_t limit) {
        uint64_t n = 0;
        pod(n);
        if (n > limit) ok = false;
        return ok ? n : 0;
    }
    template <class T>
    void vec(std::vector<T>& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        uint64_t n = count(1ull << 32);
        v.resize(n);
        raw(v.data(), n * sizeof(T));
    }
    void str(std::string& s) {
        uint64_t n = count(1 << 20);
        s.resize(n);
        raw(s.data(), n);
    }
};

// Empreinte du format : si le code change la forme des créatures, une ancienne
// sauvegarde est refusée proprement au lieu d'être mal lue.
struct Layout {
    uint32_t creature = sizeof(Creature), genome = sizeof(Genome), config = sizeof(Config);
    uint32_t nin = NIN, nout = NOUT, nhid = NHID_MAX, sample = sizeof(StatSample);
};

} // namespace

bool World::save(const std::string& path, std::string* err) const {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) {
        if (err) *err = "impossible d'écrire " + tmp;
        return false;
    }
    Writer w{f};
    w.raw(MAGIC, sizeof MAGIC);
    w.pod(VERSION);
    w.pod(Layout{});

    w.pod(cfg);
    w.pod(rng.s);
    w.pod(tick);
    w.pod(gw);
    w.pod(gh);
    w.vec(plant);
    w.vec(meat);
    w.vec(fertility);
    w.vec(marks);
    w.vec(cover);
    w.vec(mountain);
    w.vec(water);
    w.vec(fauna);
    w.pod(nextFaunaId);
    w.vec(kind);
    w.vec(goodKind);
    w.pod(rw);
    w.pod(rh);
    w.vec(creatures);

    w.pod((uint64_t)species.size());
    for (const auto& s : species) {
        w.pod(s.id);
        w.pod(s.parent);
        w.str(s.name);
        w.pod(s.rep);
        w.pod(s.alive);
        w.pod(s.totalBorn);
        w.pod(s.peak);
        w.pod(s.born);
        w.pod(s.extinct);
        w.pod(s.established);
        uint8_t has = s.founder ? 1 : 0;
        w.pod(has);
        if (has) w.pod(*s.founder);
    }

    w.vec(history);
    w.pod((uint64_t)events.size());
    for (const auto& e : events) {
        w.pod(e.tick);
        w.str(e.text);
    }

    w.pod(maxGeneration);
    w.pod(totalBirths);
    w.pod(totalDeaths);
    w.pod(totalKills);
    w.pod(nextId);
    w.pod(lastReseedEvent);
    w.pod(popRecord);
    w.pod(firstCarnivore);
    w.pod(firstOmnivore);
    w.pod(soc);
    w.pod((uint64_t)milestones.size());
    for (const auto& m : milestones) {
        w.pod(m.streak);
        w.pod(m.done);
    }

    bool ok = w.ok && std::fflush(f) == 0;
    ok = (std::fclose(f) == 0) && ok;
    if (!ok || std::rename(tmp.c_str(), path.c_str()) != 0) {  // écriture atomique
        std::remove(tmp.c_str());
        if (err) *err = "échec d'écriture de " + path;
        return false;
    }
    return true;
}

bool World::load(const std::string& path, std::string* err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = "fichier introuvable : " + path;
        return false;
    }
    Reader r{f};
    char magic[8];
    uint32_t version = 0;
    Layout layout{}, expected{};
    r.raw(magic, sizeof magic);
    r.pod(version);
    r.pod(layout);
    if (!r.ok || std::memcmp(magic, MAGIC, sizeof MAGIC) != 0) {
        std::fclose(f);
        if (err) *err = path + " n'est pas une sauvegarde de Genèse";
        return false;
    }
    if (version != VERSION || std::memcmp(&layout, &expected, sizeof layout) != 0) {
        std::fclose(f);
        if (err) *err = path + " vient d'une autre version de Genèse (format incompatible)";
        return false;
    }

    const int threads = cfg.threads;  // le nombre de threads reste celui de cette exécution
    r.pod(cfg);
    cfg.threads = threads;
    r.pod(rng.s);
    r.pod(tick);
    r.pod(gw);
    r.pod(gh);
    r.vec(plant);
    r.vec(meat);
    r.vec(fertility);
    r.vec(marks);
    r.vec(cover);
    r.vec(mountain);
    r.vec(water);
    r.vec(fauna);
    r.pod(nextFaunaId);
    r.vec(kind);
    r.vec(goodKind);
    r.pod(rw);
    r.pod(rh);
    r.vec(creatures);

    species.clear();
    uint64_t ns = r.count(1ull << 32);
    species.resize(ns);
    for (auto& s : species) {
        r.pod(s.id);
        r.pod(s.parent);
        r.str(s.name);
        r.pod(s.rep);
        r.pod(s.alive);
        r.pod(s.totalBorn);
        r.pod(s.peak);
        r.pod(s.born);
        r.pod(s.extinct);
        r.pod(s.established);
        uint8_t has = 0;
        r.pod(has);
        if (has) {
            s.founder = std::make_shared<Genome>();
            r.pod(*s.founder);
        }
        if (!r.ok) break;
    }

    r.vec(history);
    events.clear();
    uint64_t ne = r.count(1 << 20);
    for (uint64_t k = 0; k < ne && r.ok; ++k) {
        Event e;
        r.pod(e.tick);
        r.str(e.text);
        events.push_back(std::move(e));
    }

    r.pod(maxGeneration);
    r.pod(totalBirths);
    r.pod(totalDeaths);
    r.pod(totalKills);
    r.pod(nextId);
    r.pod(lastReseedEvent);
    r.pod(popRecord);
    r.pod(firstCarnivore);
    r.pod(firstOmnivore);
    r.pod(soc);
    uint64_t nm = r.count(1 << 10);
    for (uint64_t k = 0; k < nm && r.ok; ++k) {
        int streak = 0;
        bool done = false;
        r.pod(streak);
        r.pod(done);
        if (k < milestones.size()) {
            milestones[k].streak = streak;
            milestones[k].done = done;
        }
    }
    std::fclose(f);

    // Sanité minimale : tailles des champs cohérentes avec le monde
    const size_t cells = (size_t)gw * gh;
    bool sane = r.ok && plant.size() == cells && meat.size() == cells && fertility.size() == cells &&
                marks.size() == cells && cover.size() == cells && kind.size() == cells && mountain.size() == cells && water.size() == cells &&
                goodKind.size() == (size_t)rw * rh;
    for (const auto& c : creatures)
        if (c.species < 0 || c.species >= (int)species.size()) sane = false;
    if (!sane) {
        if (err) *err = path + " est corrompue ou tronquée";
        reset(cfg.seed);
        return false;
    }
    setupSpatialGrid();
    births.clear();
    for (int t = 0; t < NFAUNA; ++t) faunaCount[t] = 0;
    for (const auto& f : fauna)
        if (f.alive && f.type < NFAUNA) faunaCount[f.type]++;
    return true;
}

} // namespace gen
