# Genèse — vie artificielle

Un écosystème numérique où des créatures dotées d'un génome et d'un cerveau
(réseau de neurones récurrent) se nourrissent, chassent, se reproduisent, mutent
et forment des espèces. Rien n'est scripté : les comportements émergent de la sélection naturelle.

![capture](docs/capture.png)

## Lancer

```bash
make            # compile (clang++, C++20) ; télécharge raylib 5.5 dans third_party/ au premier build
./genese        # fenêtre temps réel
./genese --seed 7
./genese --headless 100000 --report 5000   # sans fenêtre, statistiques dans le terminal
./genese --scale 2                         # monde 4x plus grand (~6 000 créatures)
./genese --scale 3 --threads 4             # 9x plus grand, 4 threads
./genese --scale 3 --warmup 8000           # ouvre sur un monde déjà évolué (~13 000 créatures)
```

## Calcul parallèle

Chaque tick est découpé en phases. Les phases lourdes tournent sur tous les cœurs, et le résultat reste **identique au tick près quel que soit le nombre de threads** : un monde est entièrement reproductible à partir de sa graine.

| Phase | Mode | Pourquoi c'est sûr |
|---|---|---|
| végétation | parallèle (par lignes) | chaque cellule est indépendante |
| perception + cerveaux | parallèle, dans l'ordre de la grille | chaque créature lit un instantané compact du voisinage et n'écrit que dans son propre cerveau |
| mouvement, coûts, guérison | parallèle | chaque créature ne touche qu'elle-même |
| repas, combats, décisions de naissance | séquentiel, ordre fixe | état partagé (cellules de nourriture, proies) ; c'est une phase légère |
| génome des enfants (croisement + mutation) | parallèle | chaque naissance a **sa propre graine**, tirée dans la phase séquentielle |
| bilan énergétique, mort | parallèle | individuel |

Autres optimisations de la perception : instantané compact des voisins (24 octets au lieu de structures de 2 Ko), angles relatifs calculés par produits scalaire et vectoriel (sans `atan2`), et `tanh` rapide (approximant de Padé) dans les neurones.

Mesures sur Apple M3 (8 cœurs) :

| Monde | 1 thread | 8 threads |
|---|---|---|
| standard (~1 500 créatures) | — | 2 079 ticks/s |
| `--scale 3` (~13 000) | 119 ticks/s | 427 ticks/s |
| `--scale 4` (~21 000) | 52 ticks/s | 167 ticks/s |

Évolution sur `--scale 4` avec 8 threads : 103 → 167 ticks/s (perception 7,3 → 4,7 ms ; actions 2,1 → 1,1 ms).
Profil détaillé : `./genese --scale 4 --warmup 6000 --headless 1000 --profile`.

## Rendu des grandes populations

- **Atlas de sprites** : toutes les créatures (corps, nez, crocs, halo, anneau d'attaque) sont dessinées avec une seule texture anticrénelée et rendue sous forme de quadrilatères. Le GPU reçoit donc quelques gros lots au lieu de dizaines de milliers de triangles calculés au CPU.
- **Niveau de détail** : en vue éloignée, chaque créature n'est qu'un disque.
- **Végétation** : la texture n'est envoyée que si le monde a avancé (30 fois par seconde au plus). Elle est en double tampon pour ne jamais attendre le GPU.
- **Panneau des espèces** : le classement est mis en cache et recalculé 4 fois par seconde.

Dessin du monde, Apple M3 :

| créatures | avant | après |
|---|---|---|
| 4 700 | 14,6 ms (55 ips) | 0,5 ms (210 ips, limite GPU) |
| 12 800 | — | 1,3 ms (120 ips) |
| 17 700 | — | ~5 ms avec la préparation des lots (60 ips, limité par la simulation) |

Le HUD affiche le temps de chaque phase (sim · monde · interface · présentation).
Pour mesurer : `./genese --scale 4 --warmup 6000 --bench 300`.

## Le monde

- **Tore** de 3200 × 2000 : ce qui sort d'un côté réapparaît de l'autre.
- **Géographie** : bruit fractal → continents fertiles, steppes et déserts.
- **Saisons** déphasées entre le nord et le sud → la végétation pousse et dépérit, ce qui pousse aux migrations.
- **Énergie conservée** : les plantes sont la seule source d'énergie. Construire un corps coûte de l'énergie au parent, et un cadavre rend sa chair au monde (viande qui se décompose).

## Les créatures

| Gène | Effet |
|---|---|
| taille | capacité énergétique, force et résistance, mais coût métabolique |
| vitesse, vision, champ visuel | perception et mobilité (chacune a un coût) |
| régime 0→1 | herbivore ↔ carnivore (les généralistes digèrent moins bien) |
| seuil / investissement | stratégie de reproduction (r/K) |
| sexualité | probabilité de recombinaison avec un partenaire de la même espèce |
| taux de mutation | il évolue lui-même (méta-évolution) |
| 474 poids | le cerveau : 20 entrées → 12 neurones récurrents → 6 actions |

**Entrées** : nourriture perçue sur 3 rayons ; plus proche voisin par secteur (distance, taille relative, parenté, signal) ; énergie, santé, horloge interne, vitesse.
**Actions** : tourner, avancer, manger, attaquer, se reproduire, émettre un signal (une communication peut émerger).

**Spéciation** : quand la distance génétique d'un nouveau-né à la souche fondatrice de son espèce dépasse un seuil, une nouvelle espèce naît. Elle reçoit un nom et sa filiation est enregistrée.

## Arbre phylogénétique (`P`)

![arbre](docs/arbre.png)

Chaque espèce est une ligne qui va de son apparition à son extinction (ou à aujourd'hui). Son épaisseur dépend de son effectif record.
Un trait vertical la relie à l'espèce mère au moment de la séparation. La lignée de la créature sélectionnée est surlignée en orange.

- `L` bascule entre les **lignées vivantes** (les espèces actuelles et tous leurs ancêtres) et **toutes les espèces établies**, éteintes comprises.
- `C` colore par lignée ou par régime alimentaire, ce qui permet de voir où la prédation est apparue.
- Survoler une espèce affiche sa fiche, et un clic suit un de ses individus vivants dans le monde.
- `./genese --tree` ouvre directement sur l'arbre.

## Commandes

Espace pause · `+`/`-` vitesse · `T` turbo · molette/clic droit caméra · clic inspecter · `Tab` plus longue lignée ·
`F` suivre (on passe automatiquement à la descendance quand l'individu meurt) · `P` arbre phylogénétique · `C` couleurs · `M` météorite · `N` +50 organismes · `R` nouveau monde · `G`/`H` graphiques/aide

## Architecture

```
src/Config.hpp     tous les paramètres physiques et biologiques
src/Math.hpp       vecteurs, tore, RNG déterministe (SplitMix64)
src/Genome.*       traits, mutation, croisement, distance génétique
src/Brain.*        réseau récurrent
src/World.*        moteur : plantes, grille spatiale, perception, actions, morts, naissances, espèces, stats
src/ThreadPool.hpp pool de threads persistant (parallelFor)
src/Renderer.*     visualisation raylib (indépendante du moteur)
src/main.cpp       options, mode headless
```

## Feuille de route

1. ~~Multithreading~~ ✓ · ~~Rendu des grandes populations~~ ✓ · ~~Actions parallèles~~ ✓. Au-delà de ~20 000 créatures, la perception est limitée par la mémoire : prochaine étape, des cerveaux évalués par lots (SIMD).
2. **Sauvegarde et chargement** des mondes, et export des génomes.
3. ~~Arbre phylogénétique~~ ✓. Reste à ajouter un zoom temporel et l'effectif de chaque espèce au fil du temps (diagramme en fuseaux).
4. **Cerveaux à topologie évolutive** (type NEAT) et organes sensoriels plus riches (odorat, son).
5. **Plantes vivantes** qui évoluent elles aussi (coévolution).
6. **Multicellularité** : des cellules qui s'agrègent et se spécialisent.
7. **Mesures d'évolution ouverte** (activité évolutive de Bedau-Packard), pour savoir si la complexité continue de croître.
