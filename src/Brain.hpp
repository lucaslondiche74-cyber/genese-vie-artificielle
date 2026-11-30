#pragma once

namespace gen {

// Cerveau : réseau de neurones récurrent (une couche cachée avec mémoire).
// La topologie est fixe, les poids sont entièrement codés dans le génome.

enum Input : int {
    IN_FOOD = 0,       // 3 secteurs (gauche, centre, droite) : nourriture perçue
    IN_PROX = 3,       // 3 secteurs : proximité de la créature la plus proche
    IN_SIZE = 6,       // 3 secteurs : taille relative de cette créature
    IN_KIN = 9,        // 3 secteurs : +1 même espèce, -1 étrangère
    IN_SIG = 12,       // 3 secteurs : signal émis par cette créature
    IN_ENERGY = 15,
    IN_HEALTH = 16,
    IN_FOOD_HERE = 17,
    IN_CLOCK = 18,     // oscillateur interne
    IN_SPEED = 19,
    NIN = 20
};

enum Output : int {
    OUT_TURN = 0,
    OUT_THRUST,
    OUT_EAT,
    OUT_ATTACK,
    OUT_REPRO,
    OUT_SIGNAL,
    NOUT
};

constexpr int NHID = 12;

// Disposition des poids dans le génome
constexpr int OFF_WI = 0;                        // entrée -> cachée  [NHID][NIN]
constexpr int OFF_WR = OFF_WI + NHID * NIN;      // cachée -> cachée  [NHID][NHID] (mémoire)
constexpr int OFF_BH = OFF_WR + NHID * NHID;     // biais cachés      [NHID]
constexpr int OFF_WO = OFF_BH + NHID;            // cachée -> sortie  [NOUT][NHID]
constexpr int OFF_BO = OFF_WO + NOUT * NHID;     // biais sorties     [NOUT]
constexpr int NWEIGHTS = OFF_BO + NOUT;

struct Brain {
    float in[NIN] = {};
    float hid[NHID] = {};
    float out[NOUT] = {};

    void step(const float* w);
};

extern const char* const INPUT_NAMES[NIN];
extern const char* const OUTPUT_NAMES[NOUT];

} // namespace gen
