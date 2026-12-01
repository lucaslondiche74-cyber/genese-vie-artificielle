#pragma once
#include "Brain.hpp"
#include "Math.hpp"
#include <array>

namespace gen {

// Le génome code à la fois le corps (traits) et l'esprit (poids du cerveau).
struct Genome {
    // Corps
    float size = 1.f;        // 0.5 .. 3   : capacité énergétique, force, coût
    float speed = 1.f;       // 0.3 .. 4   : vitesse maximale
    float sense = 100.f;     // 25 .. 280  : portée de la vision
    float fov = 1.5f;        // 0.3 .. 3.1 : champ visuel (radians)
    float diet = 0.f;        // 0 herbivore .. 1 carnivore
    float hue = 0.f;         // 0 .. 360   : couleur (marqueur de lignée neutre)
    float marker = 0.f;      // 0 .. 1     : type immunitaire (cible des parasites qui lui ressemblent)

    // Stratégie de vie
    float reproFrac = 0.6f;  // part de l'énergie max requise pour se reproduire
    float investFrac = 0.4f; // part de l'énergie donnée à l'enfant
    float sexual = 0.1f;     // probabilité de chercher un partenaire

    // Méta-évolution : le taux de mutation évolue lui-même
    float mutRate = 0.05f;   // 0.003 .. 0.3

    // Intelligence
    int neurons = 12;         // taille du cerveau (NHID_MIN .. NHID_MAX), chaque neurone coûte
    float maturity = 150.f;   // durée de l'enfance (ticks avant de pouvoir se reproduire)
    float rule[4] = {0, 0, 0, 0};   // règle d'apprentissage A, B, C, D
    float mod[3] = {0, 0, 0};       // neuromodulation : poids du plaisir, de la douleur, biais
    std::array<float, NETA> eta{};  // taux d'apprentissage par neurone (0 = connexion figée)

    std::array<float, NWEIGHTS> w{};

    static Genome random(Rng& r);
    Genome mutated(Rng& r, float scale) const;
    static Genome crossover(const Genome& a, const Genome& b, Rng& r);
    float distance(const Genome& o) const;  // 0 (identiques) .. ~1
    float plasticity() const;               // somme des |η| des neurones actifs
};

} // namespace gen
