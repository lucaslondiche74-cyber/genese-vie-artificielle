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
        }
    }

    sgw = std::max(1, (int)(cfg.worldW / cfg.gridCell));
    sgh = std::max(1, (int)(cfg.worldH / cfg.gridCell));
    sgCellW = cfg.worldW / sgw;
    sgCellH = cfg.worldH / sgh;
    cellStart.assign((size_t)sgw * sgh + 1, 0);
    cellCursor.assign((size_t)sgw * sgh, 0);

    spawnRandom(cfg.initialPopulation);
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
    s.rep = g;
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

    growPlants();
    lap(prof.plants);
    buildGrid();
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
    for (int i = 0; i < n; ++i) actShared(i);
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
        snap[k] = {c.pos.x, c.pos.y, c.radius(), c.g.size, c.signal, c.g.diet, c.species, c.id};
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
        float v = 0;
        for (float d : {0.35f, 0.75f}) {
            Vec2 q{wrapf(c.pos.x + ca * range * d, cfg.worldW), wrapf(c.pos.y + sa * range * d, cfg.worldH)};
            v += foodValue(q, c.g.diet);
        }
        in[IN_FOOD + s] = std::tanh(v * 0.5f * norm);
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
        if (o.diet > 0.6f && o.species != c.species) sawPredator = true;
        float dist = std::sqrt(d2), inv = 1.f / dist;
        float dot = (dx * hx + dy * hy) * inv;    // cos de l'angle relatif
        float crs = (hx * dy - hy * dx) * inv;    // sin de l'angle relatif
        if (dist < cr + o.radius + 4.f) {
            if (dot > cosFront && dist < bestT) { bestT = dist; c.target = sorted[k]; }
            if (o.species == c.species && dist < bestM) { bestM = dist; c.mate = sorted[k]; }
        }
        if (dot < cosHalf) return;
        int s = dot >= cosThird ? 1 : (crs < 0.f ? 0 : 2);
        if (dist < best[s]) { best[s] = dist; bk[s] = k; }
    });
    c.kinNear = kinNear;
    c.allNear = allNear;
    c.sawPredator = sawPredator;
    for (int s = 0; s < 3; ++s) {
        if (bk[s] >= 0) {
            const Snap& o = snap[bk[s]];
            in[IN_PROX + s] = 1.f - best[s] / range;
            in[IN_SIZE + s] = clampf(o.size / c.g.size - 1.f, -1.f, 1.f);
            in[IN_KIN + s] = (o.species == c.species) ? 1.f : -1.f;
            in[IN_SIG + s] = o.signal;
        } else {
            in[IN_PROX + s] = in[IN_SIZE + s] = in[IN_KIN + s] = in[IN_SIG + s] = 0.f;
        }
    }

    // Proprioception
    in[IN_ENERGY] = c.energy / c.maxEnergy();
    in[IN_HEALTH] = c.health;
    in[IN_FOOD_HERE] = std::tanh(foodValue(c.pos, c.g.diet) * norm);
    in[IN_CLOCK] = std::sin((float)c.age * 0.08f);
    in[IN_SPEED] = c.vel / c.g.speed;

    c.brain.step(c.g.w.data());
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
    c.pos.x = wrapf(c.pos.x + std::cos(c.angle) * c.vel, cfg.worldW);
    c.pos.y = wrapf(c.pos.y + std::sin(c.angle) * c.vel, cfg.worldH);
    c.signal = o[OUT_SIGNAL];

    // Métabolisme : maintien du corps, déplacement, organes des sens, cerveau
    float cost = 0.018f * std::pow(c.g.size, 1.8f) + 0.004f * s2 * c.vel * c.vel +
                 0.00003f * c.g.sense * c.g.fov + 0.004f;
    c.eating = o[OUT_EAT] > 0;
    if (c.eating) cost += 0.003f * s2 * o[OUT_EAT];
    if (o[OUT_ATTACK] > 0 && c.target >= 0) cost += 0.01f * s2 * o[OUT_ATTACK];
    c.attacking = false;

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
        float effP = 1.f - c.g.diet, effM = c.g.diet;
        float tp = std::min(plant[k], bite * effP);
        float tm = std::min(meat[k], bite * effM);
        plant[k] -= tp;
        meat[k] -= tm;
        // Les généralistes digèrent moins bien chaque type de nourriture
        c.energy += tp * (0.6f + 0.4f * effP) + tm * (0.6f + 0.4f * effM) * cfg.meatEnergy;
    }

    // Attaque
    if (o[OUT_ATTACK] > 0 && c.target >= 0) {
        Creature& t = creatures[c.target];
        if (t.alive) {
            float dmg = o[OUT_ATTACK] * c.g.size * (0.1f + 0.9f * c.g.diet * c.g.diet) * 0.22f / t.g.size;
            t.health -= dmg;
            c.attacking = true;
            soc.attacks++;
            if (t.species == c.species) soc.intraAttacks++;
            // chasse à plusieurs : un autre chasseur a frappé cette proie très récemment
            bool coop = t.lastAttacker != 0 && t.lastAttacker != c.id && tick - t.lastAttackTick <= 30;
            t.lastAttacker = c.id;
            t.lastAttackTick = tick;
            if (t.health <= 0.f) {
                t.alive = false;
                t.consumed = true;
                c.kills++;
                totalKills++;
                soc.kills++;
                if (coop) soc.coopKills++;
                // Le prédateur dévore sa proie sur place ; le reste devient charogne.
                float carcass = 0.6f * std::max(0.f, t.energy) + cfg.corpseReturn * cfg.bodyCost * t.g.size * t.g.size;
                float taken = std::min(carcass * c.g.diet, (maxE - c.energy) / cfg.meatEnergy);
                taken = std::max(0.f, taken);
                c.energy += taken * (0.6f + 0.4f * c.g.diet) * cfg.meatEnergy;
                depositMeat(t.pos, carcass - taken);
            }
        }
    }

    // Décision de reproduction (le génome de l'enfant est construit ensuite, en parallèle)
    if (o[OUT_REPRO] > 0 && c.age > cfg.maturity && c.cooldown == 0 && c.energy > c.g.reproFrac * maxE &&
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
    c.energy = std::min(c.energy - c.pendingCost, c.maxEnergy());
    if (c.energy <= 0.f || c.age > cfg.maxAge) c.alive = false;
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
        if (b.g.distance(species[sp].rep) > cfg.speciesThreshold) sp = newSpecies(b.g, b.parentSpecies);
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
    auto corr = [&](auto ctx) {
        double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
        for (const auto& c : creatures) {
            double x = c.signal, y = ctx(c) ? 1.0 : 0.0;
            n++; sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
        }
        if (n < 10) return 0.0;
        double vx = sxx - sx * sx / n, vy = syy - sy * sy / n;
        if (vx < 1e-9 || vy < 1e-9) return 0.0;
        return std::fabs((sxy - sx * sy / n) / std::sqrt(vx * vy));
    };
    s.signalMeaning = (float)std::max({corr([](const Creature& c) { return c.sawPredator; }),
                                       corr([](const Creature& c) { return c.eating; }),
                                       corr([](const Creature& c) { return c.attacking; })});

    s.attacks = soc.attacks;
    s.kills = soc.kills;
    s.gifts = soc.gifts;
    s.intraAttack = soc.attacks ? (float)soc.intraAttacks / soc.attacks : 0.f;
    s.coopKill = soc.kills ? (float)soc.coopKills / soc.kills : 0.f;
    s.giftRate = s.pop ? 1000.f * soc.gifts / ((float)s.pop * cfg.statInterval) : 0.f;
    s.giftKin = soc.gifts ? (float)soc.kinGifts / soc.gifts : 0.f;
    s.giftReciprocal = soc.gifts ? (float)soc.reciprocalGifts / soc.gifts : 0.f;
    soc = SocialCounters{};

    history.push_back(s);
    if ((int)history.size() > cfg.historyCap) history.erase(history.begin(), history.begin() + cfg.historyCap / 4);
}

} // namespace gen
