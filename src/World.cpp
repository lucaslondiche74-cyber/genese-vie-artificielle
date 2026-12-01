#include "World.hpp"
#include <cctype>
#include <chrono>
#include <cstdio>

namespace gen {

// ---------------------------------------------------------------------------
// Bruit de valeur tuilable (le monde est un tore, la géographie doit se raccorder)
// ---------------------------------------------------------------------------
static uint32_t hashi(int x, int y, uint32_t s) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float tileNoise(float u, float v, int px, int py, uint32_t s) {
    int x0 = (int)std::floor(u), y0 = (int)std::floor(v);
    float fx = u - x0, fy = v - y0;
    auto H = [&](int x, int y) {
        x = ((x % px) + px) % px;
        y = ((y % py) + py) % py;
        return (float)(hashi(x, y, s) & 0xffffff) / 16777216.f;
    };
    float a = H(x0, y0), b = H(x0 + 1, y0), c = H(x0, y0 + 1), d = H(x0 + 1, y0 + 1);
    float sx = smoothstep01(fx), sy = smoothstep01(fy);
    return (a + (b - a) * sx) * (1 - sy) + (c + (d - c) * sx) * sy;
}

// Aléa propre à une créature et à un tick : déterministe quel que soit le thread.
static uint64_t mixHash(uint64_t a, uint64_t b) {
    uint64_t z = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull + (a << 6) + (a >> 2));
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static float circDist(float a, float b) {
    float d = std::fabs(a - b);
    return d > 0.5f ? 1.f - d : d;
}

const char* dietLabel(float diet) {
    if (diet < 0.35f) return "herbivore";
    if (diet < 0.65f) return "omnivore";
    return "carnivore";
}

// ---------------------------------------------------------------------------
World::World(const Config& c) : cfg(c), rng(c.seed), pool(std::make_unique<ThreadPool>(c.threads)) { reset(c.seed); }

void World::reset(uint64_t seed) {
    cfg.seed = seed;
    rng = Rng(seed);
    tick = 0;
    nextId = 1;
    maxGeneration = 0;
    totalBirths = totalDeaths = totalKills = 0;
    lastReseedEvent = 0;
    popRecord = 0;
    firstCarnivore = firstOmnivore = false;
    creatures.clear();
    births.clear();
    species.clear();
    history.clear();
    events.clear();
    soc = SocialCounters{};

    gw = (int)std::ceil(cfg.worldW / cfg.cellSize);
    gh = (int)std::ceil(cfg.worldH / cfg.cellSize);
    plant.assign((size_t)gw * gh, 0.f);
    meat.assign((size_t)gw * gh, 0.f);
    fertility.assign((size_t)gw * gh, 0.f);
    marks.assign((size_t)gw * gh, 0.f);
    cover.assign((size_t)gw * gh, 0.f);
    kind.assign((size_t)gw * gh, 0);
    mountain.assign((size_t)gw * gh, 0.f);
    water.assign((size_t)gw * gh, 0.f);
    fauna.clear();
    nextFaunaId = 1;
    milestones = {
        {"★ Chasse en groupe : la plupart des proies tombent sous plusieurs chasseurs"},
        {"★ Vie en groupe : les créatures recherchent leurs semblables"},
        {"★ Les signaux ont un sens : ce qu'on émet dit ce qu'on vit"},
        {"★ Entraide : les dons entre créatures deviennent courants"},
        {"★ Réciprocité : on donne surtout à ceux qui nous ont aidés"},
        {"★ Altruisme de parentèle : on donne aux siens bien plus que le hasard"},
        {"★ Solidarité : on épargne les siens, on attaque les étrangers"},
        {"★ Territoires : le marquage du sol se généralise"},
        {"★ Apprentissage : en vieillissant, on choisit mieux sa nourriture"},
        {"★ Dialectes : les régions n'associent plus les mêmes signaux aux mêmes situations"},
    };

    // Géographie : continents fertiles, steppes et déserts
    uint32_t ns = (uint32_t)rng.next();
    for (int y = 0; y < gh; ++y) {
        for (int x = 0; x < gw; ++x) {
            float u = (x + 0.5f) / gw, v = (y + 0.5f) / gh;
            float n = 0, amp = 1, tot = 0;
            int px = 5, py = 3;
            for (int o = 0; o < 4; ++o) {
                n += amp * tileNoise(u * px, v * py, px, py, ns + (uint32_t)o * 7919u);
                tot += amp;
                amp *= 0.5f;
                px *= 2;
                py *= 2;
            }
            n /= tot;
            float f = smoothstep01(clampf((n - 0.38f) / 0.3f, 0.f, 1.f));
            size_t k = (size_t)y * gw + x;
            fertility[k] = 0.03f + 0.97f * f;
            plant[k] = fertility[k] * cfg.plantMax * 0.6f;
            // Fourrés : un second bruit, seulement sur les terres fertiles
            float m = 0, a2 = 1, t2 = 0;
            int qx = 8, qy = 5;
            for (int o = 0; o < 3; ++o) {
                m += a2 * tileNoise(u * qx, v * qy, qx, qy, (ns ^ 0x5bd1e995u) + (uint32_t)o * 104729u);
                t2 += a2;
                a2 *= 0.5f;
                qx *= 2;
                qy *= 2;
            }
            m /= t2;
            cover[k] = smoothstep01(clampf((m - 0.5f) / 0.12f, 0.f, 1.f)) * smoothstep01(clampf((f - 0.3f) / 0.4f, 0.f, 1.f));
            // Montagnes : crêtes d'un bruit de grande échelle, qui découpent le monde en régions
            float rn = 0.65f * tileNoise(u * 4, v * 3, 4, 3, ns ^ 0x27d4eb2fu) +
                       0.35f * tileNoise(u * 8, v * 6, 8, 6, ns ^ 0x165667b1u);
            float ridge = 1.f - std::fabs(2.f * rn - 1.f);
            mountain[k] = smoothstep01(clampf((ridge - 0.88f) / 0.07f, 0.f, 1.f));
            fertility[k] *= 1.f - 0.95f * mountain[k];
            // Lacs : les creux d'un autre bruit ; leurs rivages sont plus fertiles
            float ln = 0.6f * tileNoise(u * 6, v * 4, 6, 4, ns ^ 0x7feb352du) +
                       0.4f * tileNoise(u * 12, v * 8, 12, 8, ns ^ 0x846ca68bu);
            water[k] = smoothstep01(clampf((0.27f - ln) / 0.03f, 0.f, 1.f)) * (1.f - mountain[k]);
            float shore = smoothstep01(clampf((0.36f - ln) / 0.09f, 0.f, 1.f)) * (1.f - water[k]);
            fertility[k] = std::min(1.f, fertility[k] * (1.f + 0.6f * shore)) * (1.f - water[k]);
            plant[k] = fertility[k] * cfg.plantMax * 0.6f;
            cover[k] *= (1.f - mountain[k]) * (1.f - water[k]);
            // Sorte de plante : des taches de quelques cellules, moitié A, moitié B
            float kn = tileNoise(u * 40, v * 25, 40, 25, ns ^ 0x9e3779b9u);
            kind[k] = kn < 0.5f ? 0 : 1;
        }
    }

    rw = std::max(1, (int)std::ceil(cfg.worldW / cfg.regionSize));
    rh = std::max(1, (int)std::ceil(cfg.worldH / cfg.regionSize));
    goodKind.assign((size_t)rw * rh, 0);
    for (auto& g : goodKind) g = (uint8_t)rng.randint(2);

    setupSpatialGrid();

    spawnRandom(cfg.initialPopulation);
    {
        const float area = cfg.worldW * cfg.worldH / (3200.f * 2000.f);
        spawnFauna(INSECT, (int)(1500 * area * cfg.faunaDensity));
        spawnFauna(GAME, (int)(300 * area * cfg.faunaDensity));
        spawnFauna(FISH, (int)(300 * area * cfg.faunaDensity));
    }
    pushEvent("Le monde s'éveille : " + std::to_string(cfg.initialPopulation) +
              " organismes primordiaux (graine " + std::to_string(seed) + ")");
}

// ---------------------------------------------------------------------------
// Requêtes
// ---------------------------------------------------------------------------
Vec2 World::delta(Vec2 a, Vec2 b) const {
    float dx = b.x - a.x, dy = b.y - a.y;
    if (dx > cfg.worldW * 0.5f) dx -= cfg.worldW;
    else if (dx < -cfg.worldW * 0.5f) dx += cfg.worldW;
    if (dy > cfg.worldH * 0.5f) dy -= cfg.worldH;
    else if (dy < -cfg.worldH * 0.5f) dy += cfg.worldH;
    return {dx, dy};
}

int World::cellIndex(Vec2 p) const {
    int x = std::min(gw - 1, std::max(0, (int)(p.x / cfg.cellSize)));
    int y = std::min(gh - 1, std::max(0, (int)(p.y / cfg.cellSize)));
    return y * gw + x;
}

float World::foodValue(Vec2 p, float diet) const {
    int k = cellIndex(p);
    return plant[k] * (1.f - diet) + meat[k] * diet * cfg.meatEnergy;
}

float World::seasonFactor(float y) const {
    float ph = TAU * (float)(tick % (uint64_t)cfg.seasonLength) / cfg.seasonLength + PI * y / cfg.worldH;
    return 1.f + cfg.seasonAmplitude * std::sin(ph);
}

const char* World::seasonName() const {
    float ph = (float)(tick % (uint64_t)cfg.seasonLength) / cfg.seasonLength;  // nord du monde
    if (ph < 0.25f) return "Printemps";
    if (ph < 0.5f) return "Été";
    if (ph < 0.75f) return "Automne";
    return "Hiver";
}

int World::indexOf(uint32_t id) const {
    for (int i = 0; i < (int)creatures.size(); ++i)
        if (creatures[i].id == id) return i;
    return -1;
}

int World::pick(Vec2 p, float radius) const {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < (int)creatures.size(); ++i) {
        Vec2 d = delta(p, creatures[i].pos);
        float dist = length(d) - creatures[i].radius();
        if (dist < radius && dist < bd) {
            bd = dist;
            best = i;
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Naissances, espèces, événements
// ---------------------------------------------------------------------------
std::string World::makeName() {
    static const char* syl[] = {"ka", "lo", "mi", "zu", "ra", "ne", "to", "vi", "sa", "quo", "ber",
                                "dra", "fen", "gal", "hu", "jor", "lix", "mor", "nyx", "pel", "sil",
                                "tar", "ul", "vex", "yo", "zan", "cel", "or", "pha", "thé"};
    static const char* suf[] = {"us", "a", "is", "on", "ix", "ia", "um", "or"};
    std::string s;
    int n = 1 + rng.randint(2);
    for (int i = 0; i < n; ++i) s += syl[rng.randint((int)(sizeof(syl) / sizeof(*syl)))];
    s += suf[rng.randint((int)(sizeof(suf) / sizeof(*suf)))];
    s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

int World::newSpecies(const Genome& g, int parent) {
    Species s;
    s.id = (int)species.size();
    s.parent = parent;
    s.rep = {g.hue, g.diet, g.size, g.speed, g.sense};
    s.founder = std::make_shared<Genome>(g);
    s.born = tick;
    s.name = makeName();
    species.push_back(std::move(s));
    return (int)species.size() - 1;
}

void World::pushEvent(std::string text) {
    events.push_front({tick, std::move(text)});
    while (events.size() > 40) events.pop_back();
}

void World::addCreature(const Genome& g, Vec2 pos, float energy, uint32_t parentId, int sp, int gen) {
    Creature c;
    c.id = nextId++;
    c.parentId = parentId;
    c.g = g;
    c.pos = {wrapf(pos.x, cfg.worldW), wrapf(pos.y, cfg.worldH)};
    c.angle = rng.range(-PI, PI);
    c.energy = std::min(energy, c.maxEnergy());
    c.health = 1.f;
    c.generation = gen;
    c.species = sp;
    c.cooldown = cfg.reproCooldown / 2;
    maxGeneration = std::max(maxGeneration, gen);

    Species& s = species[sp];
    s.alive++;
    s.totalBorn++;
    s.peak = std::max(s.peak, s.alive);
    if (!s.established && s.alive >= cfg.establishedCount) {
        s.established = true;
        float d = s.rep.diet;
        std::string msg = "Nouvelle espèce établie : " + s.name + " (" + dietLabel(d) + ")";
        if (s.parent >= 0) msg += ", issue des " + species[s.parent].name;
        pushEvent(msg);
        if (d >= 0.65f && !firstCarnivore) {
            firstCarnivore = true;
            pushEvent("★ Premier prédateur établi : la prédation est née !");
        } else if (d >= 0.35f && d < 0.65f && !firstOmnivore) {
            firstOmnivore = true;
            pushEvent("★ Premiers omnivores établis");
        }
    }
    c.brain.init(c.g.w.data());  // le cerveau part des connexions innées
    creatures.push_back(std::move(c));
}

void World::spawnRandom(int n) {
    for (int i = 0; i < n; ++i) {
        Genome g = Genome::random(rng);
        int sp = newSpecies(g, -1);
        Creature tmp;
        tmp.g = g;
        addCreature(g, {rng.range(0, cfg.worldW), rng.range(0, cfg.worldH)}, tmp.maxEnergy() * 0.6f, 0, sp, 0);
    }
}

void World::meteor(Vec2 p, float radius) {
    int killed = 0;
    for (auto& c : creatures) {
        if (c.alive && length(delta(p, c.pos)) < radius) {
            c.alive = false;
            c.energy = 0;
            killed++;
        }
    }
    int cr = (int)std::ceil(radius / cfg.cellSize);
    int cx = (int)(p.x / cfg.cellSize), cy = (int)(p.y / cfg.cellSize);
    for (int dy = -cr; dy <= cr; ++dy)
        for (int dx = -cr; dx <= cr; ++dx) {
            if (dx * dx + dy * dy > cr * cr) continue;
            int x = ((cx + dx) % gw + gw) % gw, y = ((cy + dy) % gh + gh) % gh;
            plant[(size_t)y * gw + x] = 0;
            meat[(size_t)y * gw + x] = 0;
        }
    pushEvent("☄ Impact de météorite : " + std::to_string(killed) + " victimes");
}

// ---------------------------------------------------------------------------
// Simulation
// ---------------------------------------------------------------------------
void World::step() {
    using clk = std::chrono::steady_clock;
    auto last = clk::now();
    auto lap = [&](double& acc) {
        if (!profiling) return;
        auto now = clk::now();
        acc += std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
    };

    // Le monde change : dans chaque région, la sorte nourrissante s'inverse parfois
    const float pFlip = 1.f / cfg.flipPeriod;
    for (auto& g : goodKind)
        if (rng.chance(pFlip)) g ^= 1;
    // Réservoir sauvage : de temps en temps, une nouvelle souche passe à une créature
    if (!creatures.empty() && rng.chance(std::min(1.f, cfg.spillover * creatures.size()))) {
        Creature& c = creatures[rng.randint((int)creatures.size())];
        if (!c.infected) {
            c.infected = true;
            c.antigen = rng.uniform();
            c.virulence = rng.range(0.1f, 0.6f);
        }
    }
    growPlants();
    lap(prof.plants);
    buildGrid();
    faunaMove();
    faunaLife();
    buildFaunaGrid();
    lap(prof.grid);
    const int n = (int)creatures.size();
    // Perception + cerveaux : chaque créature ne lit que l'état du monde et n'écrit
    // que dans son propre cerveau -> parallèle et déterministe.
    // Parcours dans l'ordre de la grille : des créatures voisines lisent les mêmes cases (cache).
    pool->parallelFor(n, 32, [this](int b, int e) {
        for (int k = b; k < e; ++k) sense(sorted[k]);
    });
    lap(prof.sense);
    // Actions, en quatre phases pour paralléliser sans perdre le déterminisme :
    //  1. parallèle   : chaque créature bouge et calcule ses coûts (ne touche qu'elle-même)
    //  2. séquentielle: repas, combats, décisions de naissance (état partagé, ordre fixe)
    //  3. parallèle   : génomes des enfants (chaque naissance a sa propre graine)
    //  4. parallèle   : bilan énergétique et mort
    pool->parallelFor(n, 64, [this](int b, int e) {
        for (int i = b; i < e; ++i) actLocal(i);
    });
    strikes.clear();
    killed.clear();
    killedCoop.clear();
    for (int i = 0; i < n; ++i) actShared(i);
    shareCarcasses();
    pool->parallelFor((int)births.size(), 4, [this](int b, int e) {
        for (int k = b; k < e; ++k) buildOffspring(k);
    });
    pool->parallelFor(n, 256, [this](int b, int e) {
        for (int i = b; i < e; ++i) applyMetabolism(i);
    });
    lap(prof.act);
    resolveDeaths();
    resolveBirths();
    lap(prof.life);

    if ((int)creatures.size() < cfg.minPopulation) {
        int k = cfg.minPopulation - (int)creatures.size();
        spawnRandom(k);
        if (tick > 0 && tick - lastReseedEvent > 3000) {
            pushEvent("Ensemencement : " + std::to_string(k) + " organismes primordiaux");
            lastReseedEvent = tick;
        }
    }

    if ((int)creatures.size() > popRecord + 250 && tick > 500) {
        popRecord = (int)creatures.size();
        pushEvent("Record de population : " + std::to_string(popRecord));
    }

    if (tick % (uint64_t)cfg.statInterval == 0) sampleStats();
    lap(prof.stats);
    if (profiling) prof.ticks++;
    ++tick;
}

void World::setupSpatialGrid() {
    sgw = std::max(1, (int)(cfg.worldW / cfg.gridCell));
    sgh = std::max(1, (int)(cfg.worldH / cfg.gridCell));
    sgCellW = cfg.worldW / sgw;
    sgCellH = cfg.worldH / sgh;
    cellStart.assign((size_t)sgw * sgh + 1, 0);
    cellCursor.assign((size_t)sgw * sgh, 0);
}

void World::growPlants() {
    pool->parallelFor(gh, 8, [this](int y0, int y1) { growRows(y0, y1); });
}

void World::growRows(int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
        float s = seasonFactor((y + 0.5f) * cfg.cellSize);
        float cap = 0.6f + 0.4f * s;  // en hiver la capacité baisse : la végétation dépérit
        for (int x = 0; x < gw; ++x) {
            size_t k = (size_t)y * gw + x;
            float f = fertility[k];
            float m = cfg.plantMax * f * cap;
            float p = plant[k];
            p += cfg.plantGrowth * s * p * (1.f - p / m) + cfg.plantSeed * f * s;
            plant[k] = std::max(0.f, p);
            meat[k] *= cfg.meatDecay;
            marks[k] *= cfg.markDecay;
        }
    }
}

void World::buildGrid() {
    const int n = (int)creatures.size();
    cellOf.resize(n);
    sorted.resize(n);
    std::fill(cellStart.begin(), cellStart.end(), 0);
    for (int i = 0; i < n; ++i) {
        int cx = std::min(sgw - 1, (int)(creatures[i].pos.x / sgCellW));
        int cy = std::min(sgh - 1, (int)(creatures[i].pos.y / sgCellH));
        int c = cy * sgw + cx;
        cellOf[i] = c;
        cellStart[c + 1]++;
    }
    for (size_t c = 1; c < cellStart.size(); ++c) cellStart[c] += cellStart[c - 1];
    std::copy(cellStart.begin(), cellStart.end() - 1, cellCursor.begin());
    for (int i = 0; i < n; ++i) sorted[cellCursor[cellOf[i]]++] = i;
    snap.resize(n);
    for (int k = 0; k < n; ++k) {
        const Creature& c = creatures[sorted[k]];
        snap[k] = {c.pos.x, c.pos.y, c.radius(), c.g.size, c.g.diet, cover[cellIndex(c.pos)],
                   c.eating, c.attacking, c.giving, c.infected, c.antigen, c.virulence,
                   {c.signal[0], c.signal[1], c.signal[2]},
                   c.species, c.id};
    }
}

void World::sense(int i) {
    Creature& c = creatures[i];
    float* in = c.brain.in;
    const float range = c.g.sense, fov = c.g.fov;
    const float half = fov * 0.5f, third = fov / 6.f;
    const float norm = 1.5f / cfg.plantMax;

    // Vision de la nourriture : 3 rayons, 2 échantillons chacun
    const float angs[3] = {c.angle - fov / 3.f, c.angle, c.angle + fov / 3.f};
    for (int s = 0; s < 3; ++s) {
        float ca = std::cos(angs[s]), sa = std::sin(angs[s]);
        float v = 0, kindSum = 0, plantSum = 0;
        for (float d : {0.35f, 0.75f}) {
            Vec2 q{wrapf(c.pos.x + ca * range * d, cfg.worldW), wrapf(c.pos.y + sa * range * d, cfg.worldH)};
            v += foodValue(q, c.g.diet);
            int kq = cellIndex(q);
            kindSum += plant[kq] * (kind[kq] ? -1.f : 1.f);  // on voit la couleur, pas la valeur
            plantSum += plant[kq];
        }
        in[IN_FOOD + s] = std::tanh(v * 0.5f * norm);
        in[IN_KIND + s] = plantSum > 0.05f ? kindSum / plantSum : 0.f;
    }

    // Vision des autres créatures. Les angles relatifs se lisent avec des produits
    // scalaire et vectoriel avec la direction du regard : pas d'atan2.
    float best[3] = {1e30f, 1e30f, 1e30f};
    int bk[3] = {-1, -1, -1};
    float bestT = 1e30f, bestM = 1e30f;
    c.target = -1;
    c.mate = -1;
    const float cr = c.radius();
    const float r2 = range * range;
    const float hx = std::cos(c.angle), hy = std::sin(c.angle);
    const float cosHalf = std::cos(half), cosThird = std::cos(third), cosFront = std::cos(1.2f);
    const float W = cfg.worldW, H = cfg.worldH, hW = W * 0.5f, hH = H * 0.5f;
    const float px = c.pos.x, py = c.pos.y;
    const float socR2 = SOCIAL_RADIUS * SOCIAL_RADIUS;
    int kinNear = 0, allNear = 0;
    bool sawPredator = false;
    float hear[NCHAN] = {0.f, 0.f, 0.f};
    int sickContact = -1;
    float sickDist = 1e30f;
    forNeighbors(c.pos, std::max(range, SOCIAL_RADIUS), [&](int k) {
        if (sorted[k] == i) return;
        const Snap& o = snap[k];
        float dx = o.x - px, dy = o.y - py;
        if (dx > hW) dx -= W; else if (dx < -hW) dx += W;
        if (dy > hH) dy -= H; else if (dy < -hH) dy += H;
        float d2 = dx * dx + dy * dy;
        if (d2 < socR2) {  // observatoire : voisinage proche, toutes directions
            allNear++;
            if (o.species == c.species) kinNear++;
        }
        if (d2 > r2 || d2 == 0.f) return;  // d2 == 0 : exactement superposé, direction indéfinie
        if (o.cover > 0.f) {  // caché dans un fourré : on n'est vu que de plus près
            float vis = range * (1.f - cfg.coverHide * o.cover);
            if (d2 > vis * vis) return;
        }
        if (o.diet > 0.6f && o.species != c.species) sawPredator = true;
        {  // ouïe : tous les chants à portée, atténués avec la distance
            float att = 1.f - std::sqrt(d2) / range;
            for (int ch = 0; ch < NCHAN; ++ch) hear[ch] += o.signal[ch] * att;
        }
        float dist = std::sqrt(d2), inv = 1.f / dist;
        float dot = (dx * hx + dy * hy) * inv;    // cos de l'angle relatif
        float crs = (hx * dy - hy * dx) * inv;    // sin de l'angle relatif
        if (dist < cr + o.radius + 4.f) {
            if (o.infected && dist < sickDist) { sickDist = dist; sickContact = k; }
            if (dot > cosFront && dist < bestT) { bestT = dist; c.target = sorted[k]; }
            if (o.species == c.species && dist < bestM) { bestM = dist; c.mate = sorted[k]; }
        }
        if (dot < cosHalf) return;
        int s = dot >= cosThird ? 1 : (crs < 0.f ? 0 : 2);
        if (dist < best[s]) { best[s] = dist; bk[s] = k; }
    });
    // Contagion : le contact le plus proche est-il malade, et sa souche me correspond-elle ?
    c.catching = false;
    if (!c.infected && sickContact >= 0) {
        const Snap& o = snap[sickContact];
        float d = circDist(o.antigen, c.g.marker) / cfg.infectWidth;
        float p = cfg.infectRate * std::sqrt(o.virulence) * std::exp(-d * d);
        bool protectedByImmunity = c.immune && circDist(o.antigen, c.immuneAntigen) < 0.5f * cfg.infectWidth;
        Rng hr(mixHash(tick, c.id));
        if (!protectedByImmunity && hr.uniform() < p) {
            c.catching = true;  // la souche mute un peu en passant d'un hôte à l'autre
            c.catchAntigen = wrapf(o.antigen + hr.normal() * 0.02f, 1.f);
            c.catchVirulence = clampf(o.virulence + hr.normal() * 0.02f, 0.05f, 1.f);
        }
    }
    c.kinNear = kinNear;
    c.allNear = allNear;
    c.sawPredator = sawPredator;
    for (int s = 0; s < 3; ++s) {
        if (bk[s] >= 0) {
            const Snap& o = snap[bk[s]];
            in[IN_PROX + s] = 1.f - best[s] / range;
            in[IN_SIZE + s] = clampf(o.size / c.g.size - 1.f, -1.f, 1.f);
            in[IN_KIN + s] = (o.species == c.species) ? 1.f : -1.f;
            in[IN_SIG + s] = o.signal[0];
            in[IN_MEM + s] = c.recall(o.id);
        } else {
            in[IN_PROX + s] = in[IN_SIZE + s] = in[IN_KIN + s] = in[IN_SIG + s] = in[IN_MEM + s] = 0.f;
        }
    }
    for (int ch = 0; ch < NCHAN; ++ch) in[IN_HEAR + ch] = fastTanh(hear[ch] * 0.5f);
    {
        Vec2 q{wrapf(c.pos.x + hx * range * 0.5f, cfg.worldW), wrapf(c.pos.y + hy * range * 0.5f, cfg.worldH)};
        in[IN_SCENT_AHEAD] = fastTanh(marks[cellIndex(q)] * 0.5f);
        in[IN_SCENT_HERE] = fastTanh(marks[cellIndex(c.pos)] * 0.5f);
    }
    // Plaisir et douleur : ce que le tick précédent a apporté au corps
    in[IN_PLEASURE] = fastTanh(c.gained / (0.02f * c.maxEnergy()));
    in[IN_PAIN] = fastTanh(c.hurt * 10.f);
    in[IN_SICK_SELF] = c.infected ? 1.f : 0.f;
    in[IN_THIRST] = 1.f - c.hydration;
    {  // eau devant, sur les 3 rayons
        for (int s = 0; s < 3; ++s) {
            float ca = std::cos(angs[s]), sa = std::sin(angs[s]), wv = 0;
            for (float d : {0.35f, 0.75f}) {
                Vec2 q{wrapf(c.pos.x + ca * range * d, cfg.worldW), wrapf(c.pos.y + sa * range * d, cfg.worldH)};
                wv += water[cellIndex(q)];
            }
            in[IN_WATER + s] = 0.5f * wv;
        }
    }
    {  // petite faune en vue : le plus proche par secteur, pondéré par ce qu'il rapporte
        static constexpr float value[3] = {0.2f, 1.f, 0.6f};
        float bestF[3] = {1e30f, 1e30f, 1e30f};
        float valF[3] = {0, 0, 0};
        int cx = std::min(sgw - 1, (int)(c.pos.x / sgCellW)), cy = std::min(sgh - 1, (int)(c.pos.y / sgCellH));
        int rx = std::min((int)std::ceil(range / sgCellW), (sgw - 1) / 2), ry = std::min((int)std::ceil(range / sgCellH), (sgh - 1) / 2);
        for (int dy = -ry; dy <= ry; ++dy) {
            int yy = ((cy + dy) % sgh + sgh) % sgh;
            for (int dx = -rx; dx <= rx; ++dx) {
                int cell = yy * sgw + ((cx + dx) % sgw + sgw) % sgw;
                for (int q = faunaCellStart[cell]; q < faunaCellStart[cell + 1]; ++q) {
                    const Fauna& f = fauna[faunaSorted[q]];
                    if (!f.alive) continue;
                    float fx = f.x - c.pos.x, fy = f.y - c.pos.y;
                    if (fx > cfg.worldW * 0.5f) fx -= cfg.worldW; else if (fx < -cfg.worldW * 0.5f) fx += cfg.worldW;
                    if (fy > cfg.worldH * 0.5f) fy -= cfg.worldH; else if (fy < -cfg.worldH * 0.5f) fy += cfg.worldH;
                    float d2 = fx * fx + fy * fy;
                    if (d2 > range * range || d2 == 0.f) continue;
                    float dist = std::sqrt(d2), inv = 1.f / dist;
                    float dot = (fx * hx + fy * hy) * inv, crs = (hx * fy - hy * fx) * inv;
                    if (dot < cosHalf) continue;
                    int sec = dot >= cosThird ? 1 : (crs < 0.f ? 0 : 2);
                    if (dist < bestF[sec]) { bestF[sec] = dist; valF[sec] = value[f.type]; }
                }
            }
        }
        for (int s = 0; s < 3; ++s) in[IN_GAME + s] = bestF[s] < 1e29f ? (1.f - bestF[s] / range) * valF[s] : 0.f;
    }
    {  // ce que fait la créature la plus proche en vue (base possible de l'imitation)
        int nearest = -1;
        float nd = 1e30f;
        for (int q = 0; q < 3; ++q)
            if (bk[q] >= 0 && best[q] < nd) { nd = best[q]; nearest = bk[q]; }
        in[IN_SEE_EAT] = nearest >= 0 && snap[nearest].eating ? 1.f : 0.f;
        in[IN_SEE_ATTACK] = nearest >= 0 && snap[nearest].attacking ? 1.f : 0.f;
        in[IN_SEE_GIVE] = nearest >= 0 && snap[nearest].giving ? 1.f : 0.f;
        in[IN_SICK_NEAR] = nearest >= 0 && snap[nearest].infected ? 1.f : 0.f;
        c.sawSick = in[IN_SICK_NEAR] > 0.f;
    }

    // Proprioception
    in[IN_ENERGY] = c.energy / c.maxEnergy();
    in[IN_HEALTH] = c.health;
    in[IN_FOOD_HERE] = std::tanh(foodValue(c.pos, c.g.diet) * norm);
    {
        int kh = cellIndex(c.pos);
        in[IN_KIND_HERE] = plant[kh] > 0.05f ? (kind[kh] ? -1.f : 1.f) : 0.f;
    }
    in[IN_CLOCK] = std::sin((float)c.age * 0.08f);
    in[IN_SPEED] = c.vel / c.g.speed;

    c.brain.step(c.g.w.data(), c.g.neurons);
    // Apprentissage pendant la vie : la règle et sa modulation sont génétiques
    float m = fastTanh(c.g.mod[0] * in[IN_PLEASURE] + c.g.mod[1] * in[IN_PAIN] + c.g.mod[2]);
    c.brain.learn(c.g.eta.data(), c.g.rule, m, c.g.neurons);
}

void World::actLocal(int i) {
    Creature& c = creatures[i];
    if (!c.alive) return;
    const float* o = c.brain.out;
    const float maxE = c.maxEnergy();
    const float s2 = c.g.size * c.g.size;

    // Mouvement
    c.angle = wrapAngle(c.angle + o[OUT_TURN] * 0.22f);
    float th = o[OUT_THRUST];
    c.vel = th > 0 ? th * c.g.speed : th * c.g.speed * 0.3f;
    const int here = cellIndex(c.pos);
    {  // les fourrés freinent les grands corps (les petits s'y faufilent)
        float bulk = clampf((c.g.size - 0.6f) / 1.2f, 0.f, 1.f);
        c.vel *= 1.f - cfg.coverDrag * cover[here] * bulk;
    }
    c.vel *= 1.f - cfg.mountainDrag * mountain[here];  // les crêtes se franchissent à grand-peine
    c.vel *= 1.f - cfg.swimDrag * water[here];         // on avance mal dans l'eau
    c.pos.x = wrapf(c.pos.x + std::cos(c.angle) * c.vel, cfg.worldW);
    c.pos.y = wrapf(c.pos.y + std::sin(c.angle) * c.vel, cfg.worldH);
    c.signal[0] = o[OUT_SIGNAL];
    c.signal[1] = o[OUT_SONG_B];
    c.signal[2] = o[OUT_SONG_C];
    for (auto& m : c.mem) m.score *= cfg.memoryDecay;

    // Métabolisme : maintien du corps, déplacement, organes des sens, cerveau
    float cost = 0.018f * std::pow(c.g.size, 1.8f) + 0.004f * s2 * c.vel * c.vel +
                 0.00003f * c.g.sense * c.g.fov +
                 cfg.neuronCost * c.g.neurons + cfg.plasticityCost * c.g.plasticity();
    c.gained = 0.f;  // remis à zéro : les actions de ce tick vont les remplir
    c.hurt = 0.f;
    cost += cfg.mountainCost * mountain[here] * s2;

    // Soif : l'eau s'évapore du corps (plus vite en été) ; on boit au bord de l'eau
    {
        float heat = 0.7f + 0.3f * seasonFactor(c.pos.y);
        float ramp = cfg.toxicityRamp > 0 ? std::min(1.f, (float)tick / cfg.toxicityRamp) : 1.f;  // monde jeune
        c.hydration -= cfg.thirstRate * (0.5f + 0.5f * s2) * heat * ramp;
        float near = water[here];
        if (near < 0.3f) {  // une cellule voisine en eau suffit pour boire
            int gx = here % gw, gy = here / gw;
            for (int dy = -1; dy <= 1 && near < 0.3f; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int nk = ((gy + dy + gh) % gh) * gw + (gx + dx + gw) % gw;
                    near = std::max(near, water[nk]);
                }
        }
        if (near >= 0.3f) c.hydration += cfg.drinkRate;
        c.hydration = clampf(c.hydration, 0.f, 1.f);
        if (c.hydration <= 0.f) {
            c.health -= cfg.dehydrationHarm;
            c.hurt += cfg.dehydrationHarm;
        }
    }

    // Maladie : contagion décidée en perception, puis effets et guérison
    if (c.catching) {
        c.infected = true;
        c.antigen = c.catchAntigen;
        c.virulence = c.catchVirulence;
        c.catching = false;
    }
    if (c.infected) {
        cost += cfg.diseaseDrain * c.virulence * s2;
        c.health -= cfg.diseaseHarm * c.virulence;
        c.hurt += cfg.diseaseHarm * c.virulence;
        Rng hr(mixHash(tick ^ 0xD15EA5Eull, c.id));
        if (hr.uniform() < cfg.recoveryRate) {  // guérison : immunité contre cette souche
            c.infected = false;
            c.immune = true;
            c.immuneAntigen = c.antigen;
        }
    }
    c.eating = o[OUT_EAT] > 0;
    if (c.eating) cost += 0.003f * s2 * o[OUT_EAT];
    if (o[OUT_ATTACK] > 0 && c.target >= 0) cost += 0.01f * s2 * o[OUT_ATTACK];
    if (o[OUT_MARK] > 0) cost += cfg.markCost * o[OUT_MARK];
    c.attacking = false;
    c.giving = false;

    // Guérison
    if (c.health < 1.f && c.energy > 0.4f * maxE) {
        c.health = std::min(1.f, c.health + 0.002f);
        cost += 0.01f * s2;
    }
    if (c.cooldown > 0) c.cooldown--;
    c.age++;
    c.pendingCost = cost;
}

void World::actShared(int i) {
    Creature& c = creatures[i];
    if (!c.alive) return;
    const float* o = c.brain.out;
    const float maxE = c.maxEnergy();
    const float s2 = c.g.size * c.g.size;

    // Alimentation
    if (c.eating) {
        int k = cellIndex(c.pos);
        float bite = 0.5f * s2 * o[OUT_EAT];
        const float effP = plantEfficiency(c.g.diet), effM = meatEfficiency(c.g.diet);
        // On mange d'abord ce qu'on digère le mieux, dans la limite d'une bouchée.
        float tm = effM > 0.05f ? std::min(meat[k], bite) : 0.f;
        float tp = effP > 0.05f ? std::min(plant[k], bite - tm) : 0.f;
        if (effP * 1.f > effM * cfg.meatEnergy) {  // plutôt herbivore : les plantes d'abord
            tp = effP > 0.05f ? std::min(plant[k], bite) : 0.f;
            tm = effM > 0.05f ? std::min(meat[k], bite - tp) : 0.f;
        }
        plant[k] -= tp;
        meat[k] -= tm;
        // Plante nourrissante ou toxique ? Cela dépend de la région et du moment.
        bool good = nourishing(k);
        // pendant la jeunesse du monde, les plantes « toxiques » nourrissent encore un peu
        float young = cfg.toxicityRamp > 0 ? std::max(0.f, 1.f - (float)tick / cfg.toxicityRamp) : 0.f;
        float plantGain = tp * effP * (good ? 1.f : young);
        if (!good && tp > 0.f) {  // toxique : pas d'énergie, et la santé en pâtit (douleur)
            float ramp = cfg.toxicityRamp > 0 ? std::min(1.f, (float)tick / cfg.toxicityRamp) : 1.f;
            float harm = tp * cfg.toxicity * ramp;
            c.health -= harm;
            c.hurt += harm;
            if (c.health <= 0.f) c.alive = false;
        }
        if (tp > 0.01f) {
            (good ? soc.goodBites : soc.badBites)++;
            if (c.age < 600) (good ? c.earlyGood : c.earlyBad)++;
            else if (c.age > 1500) (good ? c.lateGood : c.lateBad)++;
        }
        float gain = plantGain + tm * effM * cfg.meatEnergy;
        c.energy += gain;
        c.gained += gain;
    }

    catchFauna(i);

    // Attaque. On peut encore frapper une proie tombée plus tôt dans ce même tick :
    // tous ceux qui la frappaient au moment de sa mort participeront à la curée.
    if (o[OUT_ATTACK] > 0 && c.target >= 0) {
        Creature& t = creatures[c.target];
        bool fallingNow = !t.alive && t.consumed && t.killTick == tick;
        if (t.alive || fallingNow) {
            float dmg = o[OUT_ATTACK] * c.g.size * (0.1f + 0.9f * c.g.diet * c.g.diet) * 0.22f / t.g.size;
            c.attacking = true;
            strikes.push_back({i, c.target, dmg});
            soc.attacks++;
            if (t.species == c.species) soc.intraAttacks++;
            if (t.alive) {
                t.health -= dmg;
                t.hurt += dmg;
                t.remember(c.id, -2.f * dmg);  // la victime se souvient de son agresseur
                // chasse à plusieurs : un autre chasseur a frappé cette proie très récemment
                bool coop = t.lastAttacker != 0 && t.lastAttacker != c.id && tick - t.lastAttackTick <= 30;
                t.lastAttacker = c.id;
                t.lastAttackTick = tick;
                if (t.health <= 0.f) {
                    t.alive = false;
                    t.consumed = true;
                    t.killTick = tick;
                    c.kills++;
                    totalKills++;
                    soc.kills++;
                    killed.push_back(c.target);
                    killedCoop.push_back(coop ? 1 : 0);
                }
            }
        }
    }

    // Don : transférer de l'énergie à la créature au contact devant soi.
    // Rien ne dit à qui, ni quand : l'altruisme, la réciprocité ou la corruption
    // devront être découverts par l'évolution.
    if (o[OUT_GIVE] > 0 && c.target >= 0) {
        Creature& t = creatures[c.target];
        if (t.alive) {
            float amount = std::min(o[OUT_GIVE] * cfg.giftFraction * maxE, c.energy - cfg.giftReserve * maxE);
            amount = std::min(amount, (t.maxEnergy() - t.energy) / cfg.giftEfficiency);
            if (amount > 0.01f) {
                bool reciprocal = c.recall(t.id) > 0.05f;  // je donne à un bienfaiteur dont je me souviens
                c.energy -= amount;
                t.energy += amount * cfg.giftEfficiency;
                t.gained += amount * cfg.giftEfficiency;
                t.remember(c.id, 4.f * amount / t.maxEnergy());
                c.giving = true;
                c.gifts++;
                soc.gifts++;
                if (t.species == c.species) soc.kinGifts++;
                if (reciprocal) soc.reciprocalGifts++;
            }
        }
    }

    // Marquage du sol (stigmergie)
    if (o[OUT_MARK] > 0) {
        int k = cellIndex(c.pos);
        marks[k] = std::min(cfg.markMax, marks[k] + 0.4f * o[OUT_MARK]);
    }

    // Décision de reproduction (le génome de l'enfant est construit ensuite, en parallèle)
    if (o[OUT_REPRO] > 0 && c.age > (int)c.g.maturity && c.cooldown == 0 && c.energy > c.g.reproFrac * maxE &&
        (int)(creatures.size() + births.size()) < cfg.maxPopulation) {
        float childE = c.g.investFrac * c.energy;
        // marge pour le corps de l'enfant, dont la taille exacte n'est connue qu'après mutation
        float bodyEstimate = cfg.bodyCost * s2 * 1.3f;
        if (c.energy - childE * 1.05f - bodyEstimate < 0.1f * maxE) return;
        c.energy -= childE * 1.05f;
        int mate = (c.mate >= 0 && creatures[c.mate].alive && rng.chance(c.g.sexual)) ? c.mate : -1;
        float a = rng.range(-PI, PI);
        Vec2 p = c.pos + Vec2{std::cos(a), std::sin(a)} * (c.radius() * 2.f);
        Birth b;
        b.pos = p;
        b.energy = childE;
        b.parentId = c.id;
        b.parentSpecies = c.species;
        b.generation = c.generation + 1;
        b.parentIdx = i;
        b.mateIdx = mate;
        b.seed = rng.next();
        births.push_back(std::move(b));
        c.cooldown = cfg.reproCooldown;
        c.children++;
    }
}

void World::buildOffspring(int k) {
    Birth& b = births[(size_t)k];
    Rng r(b.seed);
    Creature& parent = creatures[b.parentIdx];
    if (b.mateIdx >= 0)
        b.g = Genome::crossover(parent.g, creatures[b.mateIdx].g, r).mutated(r, cfg.mutationScale);
    else
        b.g = parent.g.mutated(r, cfg.mutationScale);
    // Conservation de l'énergie : le parent paie la matière du corps de l'enfant.
    // (un parent n'a qu'une naissance par tick : pas de concurrence sur son énergie)
    parent.energy -= cfg.bodyCost * b.g.size * b.g.size;
}

void World::applyMetabolism(int i) {
    Creature& c = creatures[i];
    if (!c.alive) return;
    const float maxE = c.maxEnergy();
    c.intake = c.intake * 0.99f + 0.01f * (c.gained / maxE);
    if (c.age == 400) c.earlyIntake = std::max(c.intake, 1e-6f);
    c.energy = std::min(c.energy - c.pendingCost, maxE);
    if (c.energy <= 0.f || c.health <= 0.f || c.age > cfg.maxAge) c.alive = false;
}

void World::checkMilestones(const StatSample& s) {
    // Seuls les comportements ÉVOLUÉS comptent (pas le bruit des cerveaux aléatoires du début),
    // et chaque jalon doit tenir 40 échantillons d'affilée (1 000 ticks).
    if (s.pop < 100 || s.tick < (uint64_t)cfg.milestoneMinTick) return;
    const bool cond[] = {
        s.kills >= 5 && s.coopKill > 0.4f,
        s.kinAggregation > 2.f * std::max(1.f, s.allAggregation) && s.speciesEstablished >= 2,
        s.signalMeaning > 0.45f,
        s.giftRate > 3.f,
        s.gifts >= 10 && s.giftReciprocal > 0.5f,
        s.gifts >= 10 && s.giftKin > s.contactKin + 0.25f,   // on donne aux siens bien plus que le hasard
        s.attacks >= 20 && s.intraAttack < s.contactKin - 0.3f,  // on épargne les siens
        s.markRate > 0.6f,
        s.choiceSample >= 20 && s.choiceOld > s.choiceYoung + 0.1f,
        s.dialectChance > 0.f && s.dialect > 2.f * s.dialectChance && s.dialect > 0.1f,
    };
    for (size_t k = 0; k < milestones.size() && k < sizeof(cond) / sizeof(*cond); ++k) {
        Milestone& m = milestones[k];
        m.streak = cond[k] ? m.streak + 1 : 0;
        if (!m.done && m.streak >= 40) {
            m.done = true;
            pushEvent(m.text);
        }
    }
}

void World::shareCarcasses() {
    // La proie est dévorée sur place par tous ceux qui la frappaient au moment où elle
    // est tombée, au prorata des coups portés. Le reste devient charogne.
    for (size_t kk = 0; kk < killed.size(); ++kk) {
        const int ti = killed[kk];
        const Creature& t = creatures[ti];
        float total = 0.f;
        int hunters = 0;
        for (const auto& st : strikes)
            if (st.target == ti) { total += st.damage; hunters++; }
        float carcass = 0.6f * std::max(0.f, t.energy) + cfg.corpseReturn * cfg.bodyCost * t.g.size * t.g.size;
        float left = carcass;
        if (total > 0.f) {
            for (const auto& st : strikes) {
                if (st.target != ti) continue;
                Creature& a = creatures[st.attacker];
                if (!a.alive) continue;
                float share = carcass * st.damage / total;
                const float eM = meatEfficiency(a.g.diet);
                if (eM < 0.05f) continue;  // un herbivore strict ne peut pas manger la proie
                float taken = std::max(0.f, std::min(share, (a.maxEnergy() - a.energy) / (eM * cfg.meatEnergy)));
                float gain = taken * eM * cfg.meatEnergy;
                a.energy += gain;
                a.gained += gain;
                left -= taken;
            }
        }
        // chasse à plusieurs : plusieurs chasseurs au moment de la mise à mort, ou juste avant
        if (hunters >= 2 || killedCoop[kk]) soc.coopKills++;
        depositMeat(t.pos, std::max(0.f, left));
    }
}

void World::depositMeat(Vec2 p, float amount) {
    if (amount <= 0) return;
    int cx = (int)(p.x / cfg.cellSize), cy = (int)(p.y / cfg.cellSize);
    // la moitié au centre, le reste autour
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            int x = ((cx + dx) % gw + gw) % gw, y = ((cy + dy) % gh + gh) % gh;
            meat[(size_t)y * gw + x] += amount * ((dx == 0 && dy == 0) ? 0.5f : 0.0625f);
        }
}

void World::resolveDeaths() {
    size_t i = 0;
    while (i < creatures.size()) {
        Creature& c = creatures[i];
        if (c.alive) { ++i; continue; }
        if (!c.consumed)
            depositMeat(c.pos, 0.6f * std::max(0.f, c.energy) + cfg.corpseReturn * cfg.bodyCost * c.g.size * c.g.size);
        Species& s = species[c.species];
        s.alive--;
        if (s.alive == 0) {
            s.extinct = tick;
            if (s.established)
                pushEvent("† Extinction des " + s.name + " après " + std::to_string(tick - s.born) +
                          " ticks (" + std::to_string(s.totalBorn) + " individus)");
        }
        totalDeaths++;
        if (i != creatures.size() - 1) creatures[i] = std::move(creatures.back());
        creatures.pop_back();
    }
}

void World::resolveBirths() {
    for (auto& b : births) {
        int sp = b.parentSpecies;
        const Genome* ref = species[sp].founder.get();
        if (!ref || b.g.distance(*ref) > cfg.speciesThreshold) sp = newSpecies(b.g, b.parentSpecies);
        addCreature(b.g, b.pos, b.energy, b.parentId, sp, b.generation);
        totalBirths++;
    }
    births.clear();
}

void World::sampleStats() {
    StatSample s;
    s.tick = tick;
    s.pop = (int)creatures.size();
    for (const auto& c : creatures) {
        if (c.g.diet < 0.35f) s.herb++;
        else if (c.g.diet < 0.65f) s.omni++;
        else s.carn++;
        s.avgSize += c.g.size;
        s.avgSpeed += c.g.speed;
        s.avgSense += c.g.sense;
        s.avgDiet += c.g.diet;
        s.avgMutRate += c.g.mutRate;
    }
    if (s.pop > 0) {
        float inv = 1.f / s.pop;
        s.avgSize *= inv;
        s.avgSpeed *= inv;
        s.avgSense *= inv;
        s.avgDiet *= inv;
        s.avgMutRate *= inv;
    }
    for (const auto& sp : species) {
        if (sp.alive > 0) {
            s.speciesAlive++;
            if (sp.established) s.speciesEstablished++;
        }
    }
    for (size_t k = 0; k < plant.size(); ++k) {
        s.plant += plant[k];
        s.meat += meat[k];
    }
    s.maxGeneration = maxGeneration;

    // --- Observatoire social ---
    // Agrégation : voisins observés / voisins attendus si chacun était placé au hasard.
    const double area = (double)cfg.worldW * cfg.worldH;
    const double disc = PI * SOCIAL_RADIUS * SOCIAL_RADIUS;
    double obsKin = 0, expKin = 0, obsAll = 0, expAll = 0;
    const double nAll = (double)creatures.size();
    for (const auto& c : creatures) {
        obsKin += c.kinNear;
        obsAll += c.allNear;
        expKin += (species[c.species].alive - 1) * disc / area;
        expAll += (nAll - 1) * disc / area;
    }
    s.kinAggregation = expKin > 0 ? (float)(obsKin / expKin) : 0.f;
    s.allAggregation = expAll > 0 ? (float)(obsAll / expAll) : 0.f;

    // Sens des signaux : le signal émis est-il corrélé à ce que vit l'émetteur ?
    auto corr = [&](int ch, auto ctx) {
        double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
        for (const auto& c : creatures) {
            double x = c.signal[ch], y = ctx(c) ? 1.0 : 0.0;
            n++; sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
        }
        if (n < 10) return 0.0;
        double vx = sxx - sx * sx / n, vy = syy - sy * sy / n;
        if (vx < 1e-9 || vy < 1e-9) return 0.0;
        return std::fabs((sxy - sx * sy / n) / std::sqrt(vx * vy));
    };
    double meaning = 0;
    for (int ch = 0; ch < NCHAN; ++ch)
        meaning = std::max({meaning, corr(ch, [](const Creature& c) { return c.sawPredator; }),
                            corr(ch, [](const Creature& c) { return c.eating; }),
                            corr(ch, [](const Creature& c) { return c.attacking; })});
    s.signalMeaning = (float)meaning;
    int markers = 0, contacts = 0, kinContacts = 0;
    for (const auto& c : creatures) {
        if (c.brain.out[OUT_MARK] > 0.f) markers++;
        if (c.target >= 0 && c.target < (int)creatures.size()) {
            contacts++;
            if (creatures[c.target].species == c.species) kinContacts++;
        }
    }
    s.contactKin = contacts ? (float)kinContacts / contacts : 0.f;
    {
        double nsum = 0, psum = 0, msum = 0, lsum = 0, esum = 0;  // apprentissage : rapport des sommes (robuste)
        int ln = 0;
        for (const auto& c : creatures) {
            nsum += c.g.neurons;
            psum += c.g.plasticity();
            msum += c.g.maturity;
            if (c.age > 2000 && c.earlyIntake > 1e-5f) { lsum += c.intake; esum += c.earlyIntake; ln++; }
        }
        if (s.pop) { s.avgNeurons = (float)(nsum / s.pop); s.avgPlasticity = (float)(psum / s.pop); s.avgMaturity = (float)(msum / s.pop); }
        s.learningIndex = ln >= 10 && esum > 0 ? (float)(lsum / esum) : 0.f;
    }
    {  // choix alimentaire
        int tb = soc.goodBites + soc.badBites;
        s.foodChoice = tb ? (float)soc.goodBites / tb : 0.f;
        double gm = 0, tm = 0;
        for (size_t k = 0; k < plant.size(); ++k) {
            tm += plant[k];
            if (nourishing((int)k)) gm += plant[k];
        }
        s.foodChance = tm > 0 ? (float)(gm / tm) : 0.f;
        // mêmes individus, jeunes puis adultes : seul l'apprentissage peut expliquer un progrès
        long eg = 0, eb = 0, lg = 0, lb = 0;
        int n = 0;
        for (const auto& c : creatures) {
            if (c.earlyGood + c.earlyBad >= 10 && c.lateGood + c.lateBad >= 10) {
                eg += c.earlyGood; eb += c.earlyBad; lg += c.lateGood; lb += c.lateBad; n++;
            }
        }
        s.choiceSample = n;
        if (n >= 10) {
            s.choiceYoung = (float)eg / (eg + eb);
            s.choiceOld = (float)lg / (lg + lb);
        }
    }
    s.markRate = s.pop ? (float)markers / s.pop : 0.f;

    s.attacks = soc.attacks;
    s.kills = soc.kills;
    s.gifts = soc.gifts;
    s.intraAttack = soc.attacks ? (float)soc.intraAttacks / soc.attacks : 0.f;
    s.coopKill = soc.kills ? (float)soc.coopKills / soc.kills : 0.f;
    s.giftRate = s.pop ? 1000.f * soc.gifts / ((float)s.pop * cfg.statInterval) : 0.f;
    s.giftKin = soc.gifts ? (float)soc.kinGifts / soc.gifts : 0.f;
    s.giftReciprocal = soc.gifts ? (float)soc.reciprocalGifts / soc.gifts : 0.f;
    {  // maladies et diversité immunitaire
        int sick = 0;
        double vir = 0;
        int hist[16] = {0};
        for (const auto& c : creatures) {
            if (c.infected) { sick++; vir += c.virulence; }
            hist[std::min(15, (int)(c.g.marker * 16.f))]++;
        }
        s.prevalence = s.pop ? (float)sick / s.pop : 0.f;
        int th = 0;
        for (const auto& c : creatures) th += c.hydration < 0.2f;
        s.thirsty = s.pop ? (float)th / s.pop : 0.f;
        s.insects = faunaCount[INSECT];
        s.game = faunaCount[GAME];
        s.fish = faunaCount[FISH];
        for (int t = 0; t < 3; ++t) s.caught[t] = soc.caught[t];
        s.avgVirulence = sick ? (float)(vir / sick) : 0.f;
        double H = 0;
        for (int b = 0; b < 16; ++b)
            if (hist[b]) { double q = (double)hist[b] / s.pop; H -= q * std::log(q); }
        s.markerDiversity = s.pop ? (float)(H / std::log(16.0)) : 0.f;
    }
    {  // dialectes : « vocabulaire » de chaque grande région = signal émis quand une situation
       // est vécue, moins signal émis sinon. On compare les régions entre elles, et au hasard
       // (mêmes créatures réparties dans des régions tirées au sort).
        constexpr int RX = 3, RY = 2, NR = RX * RY, NCTX = 4;
        auto vocabDistance = [&](auto regionOf) {
            double on[NR][NCTX][NCHAN] = {}, off[NR][NCTX][NCHAN] = {};
            int non[NR][NCTX] = {}, noff[NR][NCTX] = {};
            for (const auto& c : creatures) {
                int r = regionOf(c);
                bool ctx[NCTX] = {c.sawPredator, c.eating, c.attacking, c.sawSick};
                for (int k = 0; k < NCTX; ++k) {
                    for (int ch = 0; ch < NCHAN; ++ch) (ctx[k] ? on : off)[r][k][ch] += c.signal[ch];
                    (ctx[k] ? non : noff)[r][k]++;
                }
            }
            double sum = 0;
            int cnt = 0;
            for (int a = 0; a < NR; ++a)
                for (int b = a + 1; b < NR; ++b)
                    for (int k = 0; k < NCTX; ++k) {
                        if (non[a][k] < 5 || noff[a][k] < 5 || non[b][k] < 5 || noff[b][k] < 5) continue;
                        for (int ch = 0; ch < NCHAN; ++ch) {
                            double va = on[a][k][ch] / non[a][k] - off[a][k][ch] / noff[a][k];
                            double vb = on[b][k][ch] / non[b][k] - off[b][k][ch] / noff[b][k];
                            sum += std::fabs(va - vb);
                            cnt++;
                        }
                    }
            return cnt ? (float)(sum / cnt) : 0.f;
        };
        const float W = cfg.worldW, H = cfg.worldH;
        s.dialect = vocabDistance([&](const Creature& c) {
            return std::min(RY - 1, (int)(c.pos.y / H * RY)) * RX + std::min(RX - 1, (int)(c.pos.x / W * RX));
        });
        s.dialectChance = vocabDistance([&](const Creature& c) { return (int)(mixHash(c.id, 77) % NR); });
    }
    if (s.prevalence > 0.25f && (history.empty() || history.back().prevalence <= 0.25f))
        pushEvent("Épidémie : " + std::to_string((int)(100 * s.prevalence)) + " % de la population est malade");

    soc = SocialCounters{};
    checkMilestones(s);
    for (auto& sp : species)  // libère les génomes des espèces éteintes
        if (sp.alive == 0 && sp.founder) sp.founder.reset();

    history.push_back(s);
    if ((int)history.size() > cfg.historyCap) history.erase(history.begin(), history.begin() + cfg.historyCap / 4);
}

} // namespace gen

// ===========================================================================
// Petite faune autonome
// ===========================================================================
namespace gen {

namespace {
struct FaunaKind {
    float speed, value, flee, graze, birthEnergy, startEnergy, upkeep;
    int maxAge, baseCap;
    bool aquatic;
};
//                               vitesse valeur fuite broute naissance départ entretien âge  plafond aquatique
// Calibrage : la petite faune ne consomme qu'une petite part de la production végétale.
constexpr FaunaKind KINDS[3] = {{1.0f,   2.f,   12.f, 0.005f, 0.4f,    0.2f,  0.0015f, 2500, 3000, false},   // insectes
                                {2.5f,   25.f,  70.f, 0.06f,  10.f,    5.f,   0.025f,  7000, 600,  false},   // gibier
                                {1.4f,   12.f,  25.f, 0.f,    7.f,     3.5f,  0.02f,   6000, 800,  true}};   // poissons
}  // namespace

static int faunaCap(const Config& cfg, int type) {
    const float area = cfg.worldW * cfg.worldH / (3200.f * 2000.f);
    return std::max(10, (int)(KINDS[type].baseCap * area * cfg.faunaDensity));
}

void World::spawnFauna(int type, int n) {
    const FaunaKind& K = KINDS[type];
    for (int i = 0, tries = 0; i < n && tries < n * 50; ++tries) {
        Vec2 p{rng.range(0, cfg.worldW), rng.range(0, cfg.worldH)};
        bool wet = water[cellIndex(p)] > 0.5f;
        if (wet != K.aquatic) continue;
        float a = rng.range(-PI, PI);
        fauna.push_back({p.x, p.y, std::cos(a), std::sin(a), K.startEnergy, rng.randint(K.maxAge / 2), nextFaunaId++,
                         (uint8_t)type, true});
        faunaCount[type]++;
        ++i;
    }
}

void World::faunaMove() {
    pool->parallelFor((int)fauna.size(), 128, [this](int b, int e) {
        for (int i = b; i < e; ++i) {
            Fauna& f = fauna[i];
            if (!f.alive) continue;
            const FaunaKind& K = KINDS[f.type];
            Rng hr(mixHash(tick * 7 + 3, f.id));
            // Fuite : la créature la plus proche dans le rayon de vigilance
            float fx = 0, fy = 0, best = K.flee * K.flee;
            bool threat = false;
            forNeighbors({f.x, f.y}, K.flee, [&](int k) {
                const Snap& o = snap[k];
                Vec2 d = delta({f.x, f.y}, {o.x, o.y});
                float d2 = d.x * d.x + d.y * d.y;
                if (d2 < best) { best = d2; fx = -d.x; fy = -d.y; threat = true; }
            });
            const int here = cellIndex({f.x, f.y});
            float speed;
            if (threat) {
                float l = std::sqrt(fx * fx + fy * fy) + 1e-6f;
                f.vx = fx / l;
                f.vy = fy / l;
                speed = K.speed;
            } else {  // errance, plus lente là où il y a à manger
                float a = std::atan2(f.vy, f.vx) + hr.normal() * 0.4f;
                f.vx = std::cos(a);
                f.vy = std::sin(a);
                bool food = K.aquatic || plant[here] > 1.f;
                speed = K.speed * (food ? 0.2f : 0.6f);
            }
            speed *= 1.f - 0.8f * mountain[here];
            float nx = wrapf(f.x + f.vx * speed, cfg.worldW), ny = wrapf(f.y + f.vy * speed, cfg.worldH);
            bool wet = water[cellIndex({nx, ny})] > 0.5f;
            if (wet == K.aquatic) { f.x = nx; f.y = ny; }
            else { f.vx = -f.vx; f.vy = -f.vy; }  // les terrestres évitent l'eau, les poissons la quittent pas
        }
    });
}

void World::faunaLife() {
    // Repas (séquentiel : les plantes sont partagées), vieillissement, reproduction, morts
    std::vector<Fauna> born;
    for (int t = 0; t < NFAUNA; ++t) faunaCount[t] = 0;
    for (auto& f : fauna)
        if (f.alive) faunaCount[f.type]++;
    for (auto& f : fauna) {
        if (!f.alive) continue;
        const FaunaKind& K = KINDS[f.type];
        f.age++;
        f.energy -= K.upkeep;
        int k = cellIndex({f.x, f.y});
        if (K.aquatic) {
            if (water[k] > 0.5f) f.energy += 0.03f;  // algues et plancton
        } else {
            float take = std::min(plant[k], K.graze);
            plant[k] -= take;
            f.energy += take;
        }
        if (f.energy <= 0.f || f.age > K.maxAge) {
            f.alive = false;
            continue;
        }
        if (f.energy > K.birthEnergy && faunaCount[f.type] + (int)born.size() < faunaCap(cfg, f.type)) {
            Rng hr(mixHash(tick * 7 + 5, f.id));
            float a = hr.range(-PI, PI);
            f.energy *= 0.5f;
            born.push_back({wrapf(f.x + std::cos(a) * 4.f, cfg.worldW), wrapf(f.y + std::sin(a) * 4.f, cfg.worldH),
                            std::cos(a), std::sin(a), f.energy, 0, nextFaunaId++, f.type, true});
        }
    }
    size_t i = 0;
    while (i < fauna.size()) {
        if (fauna[i].alive) { ++i; continue; }
        fauna[i] = fauna.back();
        fauna.pop_back();
    }
    fauna.insert(fauna.end(), born.begin(), born.end());
    for (int t = 0; t < NFAUNA; ++t) faunaCount[t] = 0;
    for (const auto& f : fauna) faunaCount[f.type]++;
    // Réservoir naturel : une espèce de petite faune éteinte finit par revenir de l'extérieur
    if (tick % 200 == 0)
        for (int t = 0; t < NFAUNA; ++t)
            if (faunaCount[t] < faunaCap(cfg, t) / 100) spawnFauna(t, 5);
}

void World::buildFaunaGrid() {
    const int n = (int)fauna.size();
    faunaCellStart.assign((size_t)sgw * sgh + 1, 0);
    faunaCursor.resize((size_t)sgw * sgh);
    faunaCellOf.resize(n);
    faunaSorted.resize(n);
    for (int i = 0; i < n; ++i) {
        int cx = std::min(sgw - 1, (int)(fauna[i].x / sgCellW)), cy = std::min(sgh - 1, (int)(fauna[i].y / sgCellH));
        faunaCellOf[i] = cy * sgw + cx;
        faunaCellStart[faunaCellOf[i] + 1]++;
    }
    for (size_t c = 1; c < faunaCellStart.size(); ++c) faunaCellStart[c] += faunaCellStart[c - 1];
    std::copy(faunaCellStart.begin(), faunaCellStart.end() - 1, faunaCursor.begin());
    for (int i = 0; i < n; ++i) faunaSorted[faunaCursor[faunaCellOf[i]]++] = i;
}

void World::catchFauna(int i) {
    Creature& c = creatures[i];
    const float* o = c.brain.out;
    const bool picking = o[OUT_EAT] > 0.f, hunting = o[OUT_ATTACK] > 0.f;
    if (!picking && !hunting) return;
    const float eM = meatEfficiency(c.g.diet);
    if (eM < 0.05f) return;  // un herbivore strict ne digère pas les animaux
    const float reach = c.radius() + 4.f;
    int cx = std::min(sgw - 1, (int)(c.pos.x / sgCellW)), cy = std::min(sgh - 1, (int)(c.pos.y / sgCellH));
    for (int dy = -1; dy <= 1; ++dy) {
        int yy = ((cy + dy) % sgh + sgh) % sgh;
        for (int dx = -1; dx <= 1; ++dx) {
            int cell = yy * sgw + ((cx + dx) % sgw + sgw) % sgw;
            for (int q = faunaCellStart[cell]; q < faunaCellStart[cell + 1]; ++q) {
                Fauna& f = fauna[faunaSorted[q]];
                if (!f.alive) continue;
                if (f.type == INSECT ? !picking : !hunting) continue;  // on cueille les insectes, on chasse le reste
                Vec2 d = delta(c.pos, {f.x, f.y});
                if (d.x * d.x + d.y * d.y > reach * reach) continue;
                if (f.type != INSECT) {  // le gibier et les poissons s'échappent souvent
                    Rng hr(mixHash(tick * 7 + 11, f.id));
                    if (hr.uniform() > 0.4f) continue;
                }
                f.alive = false;
                float gain = std::min(KINDS[f.type].value * eM * cfg.meatEnergy, c.maxEnergy() - c.energy);
                gain = std::max(0.f, gain);
                c.energy += gain;
                c.gained += gain;
                soc.caught[f.type]++;
                return;  // une prise par tick
            }
        }
    }
}

} // namespace gen
