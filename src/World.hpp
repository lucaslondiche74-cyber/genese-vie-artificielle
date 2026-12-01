#pragma once
#include "Brain.hpp"
#include "Config.hpp"
#include "Genome.hpp"
#include "Math.hpp"
#include "ThreadPool.hpp"
#include <cstdint>
#include <memory>
#include <deque>
#include <string>
#include <vector>

namespace gen {

struct Creature {
    uint32_t id = 0, parentId = 0;
    int species = 0, generation = 0;

    Vec2 pos;
    float angle = 0.f, vel = 0.f;
    float energy = 0.f, health = 1.f;
    int age = 0, cooldown = 0;
    float signal[NCHAN] = {0.f, 0.f, 0.f};  // A visible+audible, B et C audibles
    int children = 0, kills = 0, gifts = 0;

    // Mémoire individuelle : qui m'a aidé, qui m'a attaqué
    struct Memory {
        uint32_t id = 0;
        float score = 0.f;  // > 0 bienfaiteur, < 0 agresseur
    };
    static constexpr int MEMORY_SLOTS = 4;
    Memory mem[MEMORY_SLOTS];
    float recall(uint32_t who) const {
        for (const auto& m : mem)
            if (m.id == who) return m.score;
        return 0.f;
    }
    void remember(uint32_t who, float delta) {
        int slot = 0;
        for (int k = 0; k < MEMORY_SLOTS; ++k) {
            if (mem[k].id == who) { slot = k; goto found; }
            if (std::fabs(mem[k].score) < std::fabs(mem[slot].score)) slot = k;  // le plus oublié
        }
        mem[slot] = {who, 0.f};
    found:
        mem[slot].score = clampf(mem[slot].score + delta, -1.f, 1.f);
    }

    bool alive = true, eating = false, attacking = false, giving = false;
    uint64_t killTick = 0;

    // Maladie
    bool infected = false;
    float antigen = 0.f, virulence = 0.f;    // souche portée
    bool immune = false;
    float immuneAntigen = 0.f;               // souche contre laquelle on est immunisé
    bool catching = false;                   // contagion décidée en perception, appliquée ensuite
    float catchAntigen = 0.f, catchVirulence = 0.f;
    bool sawSick = false;
    float hydration = 1.f;  // 0 = déshydraté
    bool consumed = false;       // dévoré par un prédateur (sa chair a déjà été répartie)
    int target = -1, mate = -1;  // indices valables pendant un tick
    // Observatoire : ce que la créature a vécu ce tick-ci (calculé en perception)
    int kinNear = 0, allNear = 0;  // voisins (même espèce / tous) à moins de SOCIAL_RADIUS
    bool sawPredator = false;      // un carnivore étranger est en vue
    uint32_t lastAttacker = 0;     // pour détecter les chasses à plusieurs
    uint64_t lastAttackTick = 0;
    float pendingCost = 0.f;     // coût métabolique du tick, appliqué en fin d'actions
    float gained = 0.f, hurt = 0.f;  // plaisir et douleur du tick (énergie gagnée, santé perdue)
    float intake = 0.f;              // moyenne glissante de l'énergie gagnée (fraction de l'énergie max)
    float earlyIntake = 0.f;         // la même, mesurée en début de vie (âge 400)
    // Choix alimentaire (bouchées de plantes nourrissantes / toxiques) en début et en fin de vie
    int earlyGood = 0, earlyBad = 0, lateGood = 0, lateBad = 0;

    Genome g;
    Brain brain;

    float radius() const { return 2.5f + 3.f * g.size; }
    float maxEnergy() const { return 80.f * g.size * g.size; }
};

struct Species {
    int id = 0, parent = -1;
    std::string name;
    // Traits de la souche, conservés pour toujours (arbre, fiches)
    struct Traits {
        float hue = 0, diet = 0, size = 0, speed = 0, sense = 0;
    } rep;
    // Génome fondateur complet (référence pour la spéciation) : libéré quand l'espèce
    // s'éteint, pour que des millions de ticks ne remplissent pas la mémoire.
    std::shared_ptr<Genome> founder;
    int alive = 0, totalBorn = 0, peak = 0;
    uint64_t born = 0, extinct = 0;
    bool established = false;
};

struct StatSample {
    uint64_t tick = 0;
    int pop = 0, herb = 0, omni = 0, carn = 0;
    int speciesAlive = 0, speciesEstablished = 0;
    float avgSize = 0, avgSpeed = 0, avgSense = 0, avgDiet = 0, avgMutRate = 0;
    float plant = 0, meat = 0;
    int maxGeneration = 0;

    // Observatoire social (sur l'intervalle écoulé depuis le dernier échantillon)
    float kinAggregation = 0;  // voisins de même espèce observés / attendus au hasard
    float allAggregation = 0;  // idem toutes espèces confondues (effet des taches de nourriture)
    float intraAttack = 0;     // part des attaques visant sa propre espèce
    float coopKill = 0;        // part des mises à mort impliquant au moins 2 chasseurs
    float signalMeaning = 0;   // |corrélation| max entre signal émis et situation vécue
    float giftRate = 0;        // dons par créature et par 1000 ticks
    float giftKin = 0;         // part des dons faits à sa propre espèce
    float giftReciprocal = 0;  // part des dons faits à un bienfaiteur dont on se souvient
    float markRate = 0;        // part des créatures qui marquent le sol
    float contactKin = 0;      // HASARD : part des contacts qui se font avec sa propre espèce

    // Intelligence
    float avgNeurons = 0, avgPlasticity = 0, avgMaturity = 0;
    float learningIndex = 0;   // gain d'efficacité au cours d'une vie (1 = aucun progrès)
    float foodChoice = 0;      // part des bouchées de plantes qui étaient nourrissantes
    float foodChance = 0;      // HASARD : part de la végétation qui est nourrissante
    float choiceYoung = 0, choiceOld = 0;  // mêmes individus : avant 600 ticks / après 1500 ticks
    int choiceSample = 0;

    // Maladies et diversité
    int insects = 0, game = 0, fish = 0;   // petite faune
    int caught[3] = {0, 0, 0};             // prises sur l'intervalle (insectes, gibier, poissons)
    float thirsty = 0;                     // part des créatures assoiffées (hydratation < 20 %)
    float prevalence = 0;      // part des créatures malades
    float avgVirulence = 0;    // virulence moyenne des souches en circulation
    float markerDiversity = 0; // diversité des types immunitaires (0 = tous pareils, 1 = maximale)
    // Dialectes : les régions associent-elles des signaux différents aux mêmes situations ?
    float dialect = 0, dialectChance = 0;
    int attacks = 0, kills = 0, gifts = 0;
};

struct Event {
    uint64_t tick;
    std::string text;
};

const char* dietLabel(float diet);

// Digestion : un intestin généraliste perd un peu d'efficacité, pas la moitié.
// Ainsi l'omnivorie est viable, et la carnivorie peut réapparaître pas à pas.
inline float plantEfficiency(float diet) { return 1.f - diet * diet; }
inline float meatEfficiency(float diet) { return 1.f - (1.f - diet) * (1.f - diet); }

constexpr float SOCIAL_RADIUS = 40.f;

class World {
public:
    explicit World(const Config& cfg);
    int threadCount() const { return pool->size(); }
    int milestonesDone() const {
        int n = 0;
        for (const auto& m : milestones) n += m.done ? 1 : 0;
        return n;
    }
    int milestonesTotal() const { return (int)milestones.size(); }
    void reset(uint64_t seed);
    // Sauvegarde / reprise exactes (voir Save.cpp)
    bool save(const std::string& path, std::string* err = nullptr) const;
    bool load(const std::string& path, std::string* err = nullptr);
    void note(std::string text) { pushEvent(std::move(text)); }
    void step();

    // Interventions de "l'observateur"
    void spawnRandom(int n);
    void meteor(Vec2 p, float radius);

    // Requêtes
    int indexOf(uint32_t id) const;
    int pick(Vec2 p, float radius) const;
    float seasonFactor(float y) const;
    const char* seasonName() const;
    Vec2 delta(Vec2 from, Vec2 to) const;
    int cellIndex(Vec2 p) const;
    float foodValue(Vec2 p, float diet) const;

    Config cfg;
    Rng rng;
    uint64_t tick = 0;

    int gw = 0, gh = 0;  // dimensions du champ de nourriture
    std::vector<float> plant, meat, fertility;
    std::vector<float> marks;  // marques déposées par les créatures (stigmergie)
    std::vector<float> cover;  // fourrés (0..1) : refuges pour les petits corps
    std::vector<float> mountain;  // crêtes (0..1) : barrières entre régions
    std::vector<float> water;     // lacs (0..1)

    // Petite faune : insectes, gibier, poissons. Pas de cerveau évolutif : des règles simples
    // (brouter, fuir, se reproduire). C'est le « décor vivant » dont dépendent les chasseurs.
    enum FaunaType : uint8_t { INSECT = 0, GAME = 1, FISH = 2, NFAUNA = 3 };
    struct Fauna {
        float x, y, vx, vy, energy;
        int age;
        uint32_t id;
        uint8_t type;
        bool alive;
    };
    std::vector<Fauna> fauna;
    int faunaCount[NFAUNA] = {0, 0, 0};
    std::vector<uint8_t> kind;     // sorte de plante de chaque cellule (0 = A, 1 = B)
    std::vector<uint8_t> goodKind; // par région : la sorte actuellement nourrissante
    int rw = 1, rh = 1;            // nombre de régions
    int regionOf(int cell) const {
        int x = cell % gw, y = cell / gw;
        int rx = std::min(rw - 1, (int)(x * cfg.cellSize / cfg.regionSize));
        int ry = std::min(rh - 1, (int)(y * cfg.cellSize / cfg.regionSize));
        return ry * rw + rx;
    }
    bool nourishing(int cell) const { return kind[cell] == goodKind[regionOf(cell)]; }

    std::vector<Creature> creatures;
    std::vector<Species> species;
    std::vector<StatSample> history;
    std::deque<Event> events;
    int maxGeneration = 0;

    // Profilage optionnel du tick (millisecondes cumulées par phase)
    bool profiling = false;
    struct Profile {
        double plants = 0, grid = 0, sense = 0, act = 0, life = 0, stats = 0;
        uint64_t ticks = 0;
    } prof;
    uint64_t totalBirths = 0, totalDeaths = 0, totalKills = 0;

private:
    struct Birth {
        Genome g;             // construit en parallèle (mutation / croisement)
        Vec2 pos;
        float energy;
        uint32_t parentId;
        int parentSpecies, generation;
        int parentIdx, mateIdx;  // indices dans creatures (valables jusqu'à resolveDeaths)
        uint64_t seed;           // graine propre à cette naissance : déterministe quel que soit le thread
    };

    void setupSpatialGrid();
    void spawnFauna(int type, int n);
    void faunaMove();          // parallèle : déplacements (fuite, broutage)
    void faunaLife();          // séquentiel : repas, reproduction, morts
    void buildFaunaGrid();
    void catchFauna(int i);    // une créature attrape-t-elle un petit animal ?
    std::vector<int> faunaCellStart, faunaCursor, faunaCellOf, faunaSorted;
    uint32_t nextFaunaId = 1;
    void growPlants();
    void growRows(int y0, int y1);
    void buildGrid();
    void sense(int i);
    void actLocal(int i);      // phase parallèle : mouvement, coûts, intentions
    void actShared(int i);     // phase séquentielle : repas, combats, décision de reproduction
    void buildOffspring(int b);  // phase parallèle : génome de l'enfant, coût du corps
    void applyMetabolism(int i);  // phase parallèle : bilan énergétique, mort
    void resolveDeaths();
    void resolveBirths();
    void sampleStats();
    void depositMeat(Vec2 p, float amount);
    void addCreature(const Genome& g, Vec2 pos, float energy, uint32_t parentId, int sp, int gen);
    int newSpecies(const Genome& g, int parent);
    void pushEvent(std::string text);
    std::string makeName();

    template <class F>
    void forNeighbors(Vec2 p, float r, F&& f) const {
        int cx = std::min(sgw - 1, (int)(p.x / sgCellW));
        int cy = std::min(sgh - 1, (int)(p.y / sgCellH));
        int rx = std::min((int)std::ceil(r / sgCellW), (sgw - 1) / 2);
        int ry = std::min((int)std::ceil(r / sgCellH), (sgh - 1) / 2);
        for (int dy = -ry; dy <= ry; ++dy) {
            int yy = ((cy + dy) % sgh + sgh) % sgh;
            for (int dx = -rx; dx <= rx; ++dx) {
                int xx = ((cx + dx) % sgw + sgw) % sgw;
                int c = yy * sgw + xx;
                for (int k = cellStart[c]; k < cellStart[c + 1]; ++k) f(k);
            }
        }
    }

    // Grille spatiale (tri par comptage, reconstruite à chaque tick)
    int sgw = 1, sgh = 1;
    float sgCellW = 1, sgCellH = 1;
    std::vector<int> cellStart, cellCursor, cellOf, sorted;
    // Instantané compact (ordre de la grille) de ce que les voisins perçoivent :
    // la perception lit ces tableaux contigus au lieu de structures Creature de 2 Ko.
    struct Snap {
        float x, y, radius, size, diet, cover;
        bool eating, attacking, giving, infected;
        float antigen, virulence;
        float signal[NCHAN];
        int species;
        uint32_t id;
    };
    std::vector<Snap> snap;

    // Combats du tick : la curée est partagée entre tous ceux qui frappaient la proie
    struct Strike {
        int attacker, target;
        float damage;
    };
    std::vector<Strike> strikes;
    std::vector<int> killed;
    std::vector<char> killedCoop;  // un autre chasseur avait frappé la proie dans les 30 derniers ticks
    void shareCarcasses();

    // Jalons sociaux (annoncés une seule fois, après un seuil tenu dans la durée)
    struct Milestone {
        const char* text;
        int streak = 0;
        bool done = false;
    };
    std::vector<Milestone> milestones;
    void checkMilestones(const StatSample& s);

    std::unique_ptr<ThreadPool> pool;
    std::vector<Birth> births;
    uint32_t nextId = 1;
    uint64_t lastReseedEvent = 0;
    int popRecord = 0;
    bool firstCarnivore = false, firstOmnivore = false;

    // Compteurs sociaux de l'intervalle en cours (phases séquentielles uniquement)
    struct SocialCounters {
        int attacks = 0, intraAttacks = 0, kills = 0, coopKills = 0;
        int gifts = 0, kinGifts = 0, reciprocalGifts = 0;
        int goodBites = 0, badBites = 0;
        int caught[3] = {0, 0, 0};
    } soc;
};

} // namespace gen
