#include "Genome.hpp"
#include <algorithm>

namespace gen {

Genome Genome::random(Rng& r) {
    Genome g;
    g.size = r.range(0.8f, 1.4f);
    g.speed = r.range(0.8f, 2.0f);
    g.sense = r.range(60.f, 140.f);
    g.fov = r.range(1.0f, 2.2f);
    // La soupe primordiale est surtout herbivore, avec quelques charognards/chasseurs potentiels
    g.diet = r.chance(0.85f) ? r.range(0.f, 0.2f) : r.range(0.6f, 1.f);
    g.hue = r.range(0.f, 360.f);
    g.marker = r.uniform();
    g.reproFrac = r.range(0.5f, 0.8f);
    g.investFrac = r.range(0.3f, 0.5f);
    g.sexual = r.range(0.f, 0.3f);
    g.mutRate = r.range(0.02f, 0.08f);
    for (auto& x : g.w) x = r.normal() * 0.6f;
    g.neurons = 8 + r.randint(9);  // 8 .. 16
    g.maturity = r.range(120.f, 300.f);
    for (auto& x : g.rule) x = r.normal() * 0.5f;
    for (auto& x : g.mod) x = r.normal() * 0.5f;
    for (auto& x : g.eta) x = r.normal() * 0.005f;  // presque aucune plasticité au départ
    return g;
}

float Genome::plasticity() const {
    float s = 0.f;
    for (int h = 0; h < neurons; ++h) s += std::fabs(eta[h]);
    for (int o = 0; o < NOUT; ++o) s += std::fabs(eta[NHID_MAX + o]);
    return s;
}

Genome Genome::mutated(Rng& r, float scale) const {
    Genome g = *this;
    const float pTrait = std::min(1.f, mutRate * 5.f);
    auto mut = [&](float& v, float lo, float hi, float sigma) {
        if (r.chance(pTrait)) v = clampf(v + r.normal() * sigma * scale, lo, hi);
    };
    mut(g.size, 0.5f, 3.f, 0.08f);
    mut(g.speed, 0.3f, 4.f, 0.1f);
    mut(g.sense, 25.f, 280.f, 8.f);
    mut(g.fov, 0.3f, 3.1f, 0.08f);
    mut(g.diet, 0.f, 1.f, 0.07f);
    mut(g.reproFrac, 0.3f, 0.95f, 0.04f);
    mut(g.investFrac, 0.1f, 0.7f, 0.03f);
    mut(g.sexual, 0.f, 1.f, 0.05f);
    g.hue = wrapf(g.hue + r.normal() * 4.f * scale, 360.f);  // dérive neutre continue
    if (r.chance(pTrait)) g.marker = wrapf(g.marker + r.normal() * 0.03f * scale, 1.f);
    if (r.chance(0.3f)) g.mutRate = clampf(g.mutRate * std::exp(r.normal() * 0.2f), 0.003f, 0.3f);

    for (auto& x : g.w) {
        if (r.chance(mutRate)) {
            if (r.chance(0.05f)) x = r.normal() * 0.6f;   // mutation radicale
            else x += r.normal() * 0.35f * scale;         // mutation ponctuelle
        }
    }

    // Intelligence
    if (r.chance(std::min(1.f, mutRate * 3.f)))  // gagner ou perdre un neurone
        g.neurons = std::clamp(g.neurons + (r.chance(0.5f) ? 1 : -1), NHID_MIN, NHID_MAX);
    mut(g.maturity, 50.f, 2000.f, 20.f);
    for (auto& x : g.rule) mut(x, -2.f, 2.f, 0.1f);
    for (auto& x : g.mod) mut(x, -3.f, 3.f, 0.1f);
    for (auto& x : g.eta)
        if (r.chance(mutRate)) x = clampf(x + r.normal() * 0.01f * scale, -0.2f, 0.2f);
    return g;
}

Genome Genome::crossover(const Genome& a, const Genome& b, Rng& r) {
    Genome g = a;
    auto pick = [&](float& dst, float vb) { if (r.chance(0.5f)) dst = vb; };
    pick(g.size, b.size);
    pick(g.speed, b.speed);
    pick(g.sense, b.sense);
    pick(g.fov, b.fov);
    pick(g.diet, b.diet);
    pick(g.hue, b.hue);
    pick(g.marker, b.marker);
    pick(g.reproFrac, b.reproFrac);
    pick(g.investFrac, b.investFrac);
    pick(g.sexual, b.sexual);
    pick(g.mutRate, b.mutRate);
    if (r.chance(0.5f)) g.neurons = b.neurons;
    pick(g.maturity, b.maturity);
    if (r.chance(0.5f)) std::copy(b.rule, b.rule + 4, g.rule);
    if (r.chance(0.5f)) std::copy(b.mod, b.mod + 3, g.mod);

    // Recombinaison par neurone entier : on préserve les "unités fonctionnelles".
    for (int h = 0; h < NHID_MAX; ++h) {
        if (!r.chance(0.5f)) continue;
        for (int i = 0; i < NIN; ++i) g.w[OFF_WI + h * NIN + i] = b.w[OFF_WI + h * NIN + i];
        for (int j = 0; j < NHID_MAX; ++j) g.w[OFF_WR + h * NHID_MAX + j] = b.w[OFF_WR + h * NHID_MAX + j];
        g.w[OFF_BH + h] = b.w[OFF_BH + h];
        for (int o = 0; o < NOUT; ++o) g.w[OFF_WO + o * NHID_MAX + h] = b.w[OFF_WO + o * NHID_MAX + h];
        g.eta[h] = b.eta[h];
    }
    for (int o = 0; o < NOUT; ++o)
        if (r.chance(0.5f)) {
            g.w[OFF_BO + o] = b.w[OFF_BO + o];
            g.eta[NHID_MAX + o] = b.eta[NHID_MAX + o];
        }
    return g;
}

float Genome::distance(const Genome& o) const {
    float hd = std::fabs(hue - o.hue);
    if (hd > 180.f) hd = 360.f - hd;
    float t = std::fabs(size - o.size) / 2.5f
            + std::fabs(speed - o.speed) / 3.7f
            + std::fabs(sense - o.sense) / 255.f
            + std::fabs(fov - o.fov) / 2.8f
            + 2.f * std::fabs(diet - o.diet)
            + hd / 180.f
            + std::fabs(reproFrac - o.reproFrac) / 0.65f
            + std::fabs(investFrac - o.investFrac) / 0.6f
            + std::fabs(sexual - o.sexual)
            + std::fabs((float)(neurons - o.neurons)) / (NHID_MAX - NHID_MIN)
            + std::fabs(maturity - o.maturity) / 1950.f;
    t /= 12.f;

    float wd = 0.f;
    for (int i = 0; i < NWEIGHTS; ++i) wd += std::fabs(w[i] - o.w[i]);
    wd /= (float)NWEIGHTS;

    return 0.5f * t + 0.5f * std::min(1.f, wd / 0.7f);
}

} // namespace gen
