#pragma once
#include <cstdint>

namespace gen {

// Tous les paramètres physiques et biologiques du monde.
// Les unités : distances en "unités monde", temps en ticks, énergie en unités arbitraires.
struct Config {
    uint64_t seed = 42;

    // Monde (torique : ce qui sort d'un côté réapparaît de l'autre)
    float worldW = 3200.f;
    float worldH = 2000.f;
    float cellSize = 20.f;   // résolution du champ de nourriture
    float gridCell = 50.f;   // résolution de la grille spatiale (voisinage)

    // Végétation
    float plantMax = 10.f;       // énergie végétale max par cellule (x fertilité)
    float plantGrowth = 0.008f;  // taux de croissance logistique
    float plantSeed = 0.0015f;   // ensemencement spontané

    // Viande (cadavres)
    float meatDecay = 0.996f;    // décomposition par tick
    float meatEnergy = 1.0f;     // rendement max de la digestion de la viande
    float bodyCost = 12.f;       // énergie pour construire un corps (x taille²), payée à la naissance
    float corpseReturn = 0.8f;   // part de ce corps rendue sous forme de viande à la mort

    // Physique sociale : ce que le monde PERMET (rien n'impose de s'en servir)
    float giftFraction = 0.02f;    // énergie max transférable par tick (x énergie max du donneur)
    float giftEfficiency = 0.9f;   // 10 % perdus dans le transfert
    float giftReserve = 0.25f;     // on ne peut pas donner en dessous de 25 % de ses réserves
    float memoryDecay = 0.998f;    // l'oubli
    float markDecay = 0.995f;      // évaporation des marques au sol
    float markMax = 5.f;
    float markCost = 0.002f;

    // Monde imprévisible : deux sortes de plantes (A et B), visibles. Dans chaque région,
    // l'une nourrit et l'autre est toxique, et cela s'inverse au hasard : impossible à
    // prévoir génétiquement, il faut goûter, se souvenir, s'adapter.
    float regionSize = 400.f;     // taille d'une région (en unités monde)
    float flipPeriod = 2500.f;    // durée moyenne avant inversion dans une région (ticks)
    float toxicity = 0.006f;       // santé perdue par unité de plante toxique avalée
    int toxicityRamp = 50000;      // monde jeune : les plantes développent leurs défenses peu à peu

    // Géographie : chaînes de montagnes qui séparent des régions (franchissables, mais à grand-peine)
    float mountainDrag = 0.85f;   // ralentissement max sur une crête
    float mountainCost = 0.03f;   // énergie supplémentaire (x taille²) pour l'escalader

    // Maladies : des parasites qui évoluent et visent les types immunitaires les plus courants
    float infectRate = 0.3f;       // probabilité de contagion par tick de contact (souche parfaitement adaptée)
    float infectWidth = 0.2f;      // spécificité : écart de type au-delà duquel la souche n'infecte plus
    float recoveryRate = 1.f / 600.f;  // guérison (et immunité) par tick
    float diseaseDrain = 0.012f;   // énergie perdue par tick (x virulence x taille²)
    float diseaseHarm = 0.0008f;   // santé perdue par tick (x virulence)
    float spillover = 2e-6f;       // apparition spontanée d'une souche (réservoir sauvage), par créature et par tick

    // Eau : lacs aux rivages fertiles ; il faut boire
    float thirstRate = 0.0012f;   // hydratation perdue par tick (x (0,5 + 0,5 taille²), plus en été)
    float drinkRate = 0.05f;      // hydratation regagnée par tick au bord de l'eau
    float dehydrationHarm = 0.002f;  // santé perdue par tick quand on n'a plus d'eau
    float swimDrag = 0.6f;        // ralentissement dans l'eau

    // Petite faune autonome (sans cerveau évolutif) : la base de la chaîne alimentaire
    float faunaDensity = 1.f;     // multiplicateur des effectifs

    // Fourrés : refuges où les grands corps avancent mal et où l'on se cache
    float coverDrag = 0.7f;   // ralentissement max (grands corps, fourré dense)
    float coverHide = 0.6f;   // réduction max de la distance à laquelle on est vu

    // Intelligence : un cerveau coûte de l'énergie, apprendre aussi
    float neuronCost = 0.0004f;      // par neurone actif et par tick
    float plasticityCost = 0.002f;   // par unité de plasticité (somme des |η|)

    // Saisons (déphasées entre le nord et le sud du monde)
    int seasonLength = 8000;
    float seasonAmplitude = 0.5f;

    // Population
    int initialPopulation = 400;
    int minPopulation = 60;      // en dessous : ensemencement d'organismes primordiaux
    int maxPopulation = 5000;

    // Cycle de vie (la durée de l'enfance est un gène)
    int reproCooldown = 80;
    int maxAge = 9000;

    // Évolution
    float mutationScale = 1.f;
    float speciesThreshold = 0.28f;  // distance génétique qui fonde une nouvelle espèce
    int establishedCount = 15;       // effectif à partir duquel une espèce est "établie"
    int milestoneMinTick = 20000;    // les jalons sociaux ne comptent qu'une fois les cerveaux évolués

    // Calcul
    int threads = 0;  // 0 = tous les cœurs disponibles

    // Statistiques
    int statInterval = 25;
    int historyCap = 4000;
};

} // namespace gen
