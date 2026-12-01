#include "Brain.hpp"
#include "Math.hpp"
#include <algorithm>

namespace gen {

const char* const INPUT_NAMES[NIN] = {
    "Nourr. G", "Nourr. C", "Nourr. D",
    "Proche G", "Proche C", "Proche D",
    "Taille G", "Taille C", "Taille D",
    "Parent G", "Parent C", "Parent D",
    "Signal G", "Signal C", "Signal D",
    "Énergie", "Santé", "Nourr. ici", "Horloge", "Vitesse",
    "Mémoire G", "Mémoire C", "Mémoire D",
    "Ouïe A", "Ouïe B", "Ouïe C",
    "Odeur dev.", "Odeur ici",
    "Plaisir", "Douleur", "Voit manger", "Voit attaquer", "Voit donner",
    "Sorte G", "Sorte C", "Sorte D", "Sorte ici",
    "Malade (moi)", "Malade en vue",
    "Gibier G", "Gibier C", "Gibier D", "Eau G", "Eau C", "Eau D", "Soif"};

const char* const OUTPUT_NAMES[NOUT] = {
    "Tourner", "Avancer", "Manger", "Attaquer", "Reproduire",
    "Signal A", "Donner", "Chant B", "Chant C", "Marquer"};

void Brain::init(const float* w) {
    std::copy(w + OFF_WI, w + OFF_WI + NHID_MAX * NIN, wi);
    std::copy(w + OFF_WO, w + OFF_WO + NOUT * NHID_MAX, wo);
}

void Brain::step(const float* w, int nh) {
    const float* wr = w + OFF_WR;
    const float* bh = w + OFF_BH;
    const float* bo = w + OFF_BO;

    float nhv[NHID_MAX];
    for (int h = 0; h < nh; ++h) {
        float s = bh[h];
        const float* rowI = wi + h * NIN;
        for (int i = 0; i < NIN; ++i) s += rowI[i] * in[i];
        const float* rowR = wr + h * NHID_MAX;
        for (int j = 0; j < nh; ++j) s += rowR[j] * hid[j];
        nhv[h] = fastTanh(s);
    }
    for (int h = 0; h < nh; ++h) hid[h] = nhv[h];

    for (int o = 0; o < NOUT; ++o) {
        float s = bo[o];
        const float* row = wo + o * NHID_MAX;
        for (int h = 0; h < nh; ++h) s += row[h] * hid[h];
        out[o] = fastTanh(s);
    }
}

void Brain::learn(const float* eta, const float* rule, float m, int nh) {
    const float A = rule[0], B = rule[1], C = rule[2], D = rule[3];
    auto clampW = [](float v) { return v > PLASTIC_LIMIT ? PLASTIC_LIMIT : (v < -PLASTIC_LIMIT ? -PLASTIC_LIMIT : v); };
    // Δw = m · η_post · (A·pré·post + B·pré + C·post + D)
    for (int h = 0; h < nh; ++h) {
        float e = eta[h] * m;
        if (std::fabs(e) < 1e-6f) continue;
        float post = hid[h], k1 = A * post + B, k0 = C * post + D;
        float* row = wi + h * NIN;
        for (int i = 0; i < NIN; ++i) row[i] = clampW(row[i] + e * (in[i] * k1 + k0));
    }
    for (int o = 0; o < NOUT; ++o) {
        float e = eta[NHID_MAX + o] * m;
        if (std::fabs(e) < 1e-6f) continue;
        float post = out[o], k1 = A * post + B, k0 = C * post + D;
        float* row = wo + o * NHID_MAX;
        for (int h = 0; h < nh; ++h) row[h] = clampW(row[h] + e * (hid[h] * k1 + k0));
    }
}

} // namespace gen
