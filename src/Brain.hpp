#pragma once

namespace gen {

// Cerveau : réseau de neurones récurrent (une couche cachée avec mémoire).
// - Sa TAILLE (nombre de neurones actifs) est un gène, et chaque neurone coûte de l'énergie.
// - Il est PLASTIQUE : les connexions entrée->cachée et cachée->sortie changent pendant la vie
//   selon une règle d'apprentissage elle-même génétique (Hebb généralisée, neuromodulée par
//   le plaisir et la douleur). Si les gènes de plasticité sont nuls, le cerveau est figé.

enum Input : int {
    IN_FOOD = 0,       // 3 secteurs (gauche, centre, droite) : nourriture perçue
    IN_PROX = 3,       // 3 secteurs : proximité de la créature la plus proche
    IN_SIZE = 6,       // 3 secteurs : taille relative de cette créature
    IN_KIN = 9,        // 3 secteurs : +1 même espèce, -1 étrangère
    IN_SIG = 12,       // 3 secteurs : signal visuel (canal A) émis par cette créature
    IN_ENERGY = 15,
    IN_HEALTH = 16,
    IN_FOOD_HERE = 17,
    IN_CLOCK = 18,     // oscillateur interne
    IN_SPEED = 19,
    IN_MEM = 20,       // 3 secteurs : souvenir de CET individu (+ bienfaiteur, - agresseur)
    IN_HEAR = 23,      // 3 canaux : chants entendus alentour (toutes directions)
    IN_SCENT_AHEAD = 26,  // marquage au sol devant
    IN_SCENT_HERE = 27,   // marquage au sol ici
    IN_PLEASURE = 28,     // énergie gagnée au tick précédent
    IN_PAIN = 29,         // blessures subies au tick précédent
    IN_SEE_EAT = 30,      // ce que fait la créature la plus proche en vue : elle mange
    IN_SEE_ATTACK = 31,   //   … elle attaque
    IN_SEE_GIVE = 32,     //   … elle donne
    IN_KIND = 33,         // 3 rayons : sorte de plante vue (+1 sorte A, -1 sorte B)
    IN_KIND_HERE = 36,    // sorte de plante sous soi
    IN_SICK_SELF = 37,    // je suis malade (je le ressens)
    IN_SICK_NEAR = 38,    // la créature la plus proche en vue a l'air malade
    IN_GAME = 39,         // 3 secteurs : petit animal le plus proche (insecte, gibier, poisson)
    IN_WATER = 42,        // 3 rayons : eau devant
    IN_THIRST = 45,       // soif
    NIN = 46
};

enum Output : int {
    OUT_TURN = 0,
    OUT_THRUST,
    OUT_EAT,
    OUT_ATTACK,
    OUT_REPRO,
    OUT_SIGNAL,   // canal A : visible (halo) et audible
    OUT_GIVE,     // donner de l'énergie à la créature au contact devant soi
    OUT_SONG_B,   // canal B : audible
    OUT_SONG_C,   // canal C : audible
    OUT_MARK,     // déposer une marque durable au sol
    NOUT
};

constexpr int NCHAN = 3;      // canaux de communication
constexpr int NHID_MAX = 24;  // taille maximale du cerveau (la taille réelle est un gène)
constexpr int NHID_MIN = 4;

// Disposition des poids dans le génome (dimensionnée pour le cerveau maximal)
constexpr int OFF_WI = 0;                                // entrée -> cachée  [NHID_MAX][NIN]
constexpr int OFF_WR = OFF_WI + NHID_MAX * NIN;          // cachée -> cachée  [NHID_MAX][NHID_MAX]
constexpr int OFF_BH = OFF_WR + NHID_MAX * NHID_MAX;     // biais cachés      [NHID_MAX]
constexpr int OFF_WO = OFF_BH + NHID_MAX;                // cachée -> sortie  [NOUT][NHID_MAX]
constexpr int OFF_BO = OFF_WO + NOUT * NHID_MAX;         // biais sorties     [NOUT]
constexpr int NWEIGHTS = OFF_BO + NOUT;
constexpr int NETA = NHID_MAX + NOUT;                    // un taux d'apprentissage par neurone récepteur
constexpr float PLASTIC_LIMIT = 4.f;

struct Brain {
    float in[NIN] = {};
    float hid[NHID_MAX] = {};
    float out[NOUT] = {};
    // Copies plastiques des connexions (initialisées depuis le génome à la naissance)
    float wi[NHID_MAX * NIN];
    float wo[NOUT * NHID_MAX];

    void init(const float* genomeWeights);
    void step(const float* genomeWeights, int nh);
    // m : neuromodulation (dérivée du plaisir et de la douleur) ; rule : A, B, C, D
    void learn(const float* eta, const float* rule, float m, int nh);
};

extern const char* const INPUT_NAMES[NIN];
extern const char* const OUTPUT_NAMES[NOUT];

} // namespace gen
