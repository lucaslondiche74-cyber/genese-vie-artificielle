#include "Brain.hpp"
#include "Math.hpp"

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
    "Odeur dev.", "Odeur ici"};

const char* const OUTPUT_NAMES[NOUT] = {
    "Tourner", "Avancer", "Manger", "Attaquer", "Reproduire",
    "Signal A", "Donner", "Chant B", "Chant C", "Marquer"};

void Brain::step(const float* w) {
    const float* wi = w + OFF_WI;
    const float* wr = w + OFF_WR;
    const float* bh = w + OFF_BH;
    const float* wo = w + OFF_WO;
    const float* bo = w + OFF_BO;

    float nh[NHID];
    for (int h = 0; h < NHID; ++h) {
        float s = bh[h];
        const float* rowI = wi + h * NIN;
        for (int i = 0; i < NIN; ++i) s += rowI[i] * in[i];
        const float* rowR = wr + h * NHID;
        for (int j = 0; j < NHID; ++j) s += rowR[j] * hid[j];
        nh[h] = fastTanh(s);
    }
    for (int h = 0; h < NHID; ++h) hid[h] = nh[h];

    for (int o = 0; o < NOUT; ++o) {
        float s = bo[o];
        const float* row = wo + o * NHID;
        for (int h = 0; h < NHID; ++h) s += row[h] * hid[h];
        out[o] = fastTanh(s);
    }
}

} // namespace gen
