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

## Vers des animaux sociaux ? (`O`)

Objectif à long terme : voir si des comportements **sociaux, voire politiques**, peuvent émerger par la seule évolution.
La règle : **on ne programme aucun comportement**. On donne seulement au monde une physique qui les *rend possibles*.

**Ce que le monde permet** (rien n'oblige à s'en servir) :

| Possibilité | Ce que l'évolution doit découvrir |
|---|---|
| **Donner** de l'énergie à la créature au contact (10 % perdus) | altruisme, réciprocité, corruption… ou rien |
| **Mémoire individuelle** (4 souvenirs : qui m'a aidé, qui m'a attaqué), perçue quand on revoit l'individu | confiance, rancune, alliances |
| **Trois canaux de chant** entendus tout autour (le canal A est aussi visible) | alarmes, ralliement, vocabulaire |
| **Marquage durable du sol**, que les autres sentent | pistes, territoires |
| **Curée partagée** : une proie est dévorée par tous ceux qui la frappaient quand elle est tombée | chasse en meute |

Le cerveau compte maintenant **16 neurones** récurrents, **28 sens** et **10 actions**, soit 890 poids.

**L'observatoire** mesure sans intervenir, et compare toujours au hasard :
vie en groupe (voisins de même espèce par rapport à une répartition aléatoire), chasses à plusieurs, attaques sur les siens (par rapport à la part de contacts avec la parenté), dons (à qui, et s'ils sont réciproques), sens des signaux (corrélation entre ce qu'on émet et ce qu'on vit), marquage.
Huit **jalons** sont annoncés dans la chronique quand un comportement évolué (après le tick 20 000) tient au moins 1 000 ticks.
Ce sont des indicateurs, pas des preuves : un signal corrélé à la situation n'est pas forcément *compris* par ceux qui le reçoivent.

**Premier essai, 300 000 ticks** (graine 42) : vers le tick 100 000, une phase de **solidarité** apparaît. Les créatures épargnent leur parenté (36 % des attaques, alors qu'elle représente 94 % des contacts) et leurs signaux sont liés à la situation (0,54).
Puis la population s'effondre, et **les prédateurs s'éteignent** vers le tick 175 000. Sans menace, l'évolution aboutit à de petits herbivores rapides et presque aveugles, et les comportements sociaux retombent au niveau du hasard.
Leçon : la vie sociale a besoin d'un **écosystème durablement tendu**, où les prédateurs ne disparaissent pas.

## Vers une intelligence supérieure

Le plafond précédent : un cerveau **figé à la naissance**, où seule l'espèce apprenait, par sélection. Désormais, le monde offre des *capacités* et des *pressions*, jamais des comportements.

| Capacité | Détail | Ce qu'elle coûte |
|---|---|---|
| **Cerveau de taille évolutive** | 4 à 24 neurones (un gène, ±1 par mutation) | énergie par neurone et par tick |
| **Plasticité neuromodulée** | les connexions entrée→cachée et cachée→sortie changent pendant la vie : Δw = m·η·(A·pré·post + B·pré + C·post + D). La règle (A, B, C, D), les taux η de chaque neurone et la modulation m sont **génétiques** | énergie proportionnelle à la plasticité |
| **Plaisir et douleur** | énergie gagnée et blessures subies au tick précédent, à la fois comme sens et comme modulateurs possibles de l'apprentissage | — |
| **Voir ce que font les autres** | la créature la plus proche en vue mange, attaque ou donne : base possible de l'imitation | — |
| **Enfance évolutive** | durée avant de pouvoir se reproduire (50 à 2 000 ticks) | moins de descendants, plus tard |

Au départ, la plasticité est presque nulle : c'est à l'évolution de l'augmenter si apprendre rapporte.

**Stabilité : les fourrés.** Ces refuges, sur les terres fertiles, freinent les grands corps et cachent ceux qui s'y trouvent (on n'y est vu que de près). Sur 300 000 ticks, les prédateurs survivent dans 2 mondes sur 3 (graines 42 et 2024), alors qu'ils s'éteignaient avant. Dans le troisième (graine 7), la prédation ne s'est jamais installée.

L'observatoire suit la taille des cerveaux, la plasticité, la durée de l'enfance et un **indice d'apprentissage** : l'efficacité à se nourrir des individus âgés, rapportée à la leur à l'âge de 400 ticks (> 1 = ils progressent au cours de leur vie).

**Premiers résultats, 300 000 ticks** (graines 42 et 2024, environ 400 générations) :

| | début | fin |
|---|---|---|
| neurones | 12 | **8 à 9** : le cerveau **rétrécit**, car il coûte plus qu'il ne rapporte |
| plasticité | 0,09 | **0,22 à 0,25** : elle augmente, mais ça peut être de la simple dérive génétique (un test témoin est à faire) |
| indice d'apprentissage | — | **0,7 à 0,9** : aucun progrès mesurable au cours d'une vie |
| enfance | 212 ticks | 200 à 300 ticks |

Conclusion honnête : **pas encore d'intelligence**. Le monde ne pose pas de problème qu'un individu gagnerait à résoudre *pendant sa vie* ; tout ce qui est utile peut s'inscrire directement dans les gènes. En biologie, l'apprentissage évolue quand l'environnement change **de façon imprévisible à l'échelle d'une vie**.

## Un monde imprévisible (`V`)

En biologie, l'apprentissage évolue quand le monde change de façon **imprévisible à l'échelle d'une vie**. Genèse en a désormais un :

- **Deux sortes de plantes**, visibles : vertes (A) et dorées (B), en petites taches.
- Dans chaque **région** (400 × 400), l'une nourrit et l'autre est **toxique** : elle ne donne pas d'énergie et blesse, ce que la créature ressent comme de la **douleur**. Cela **s'inverse au hasard**, en moyenne tous les 2 500 ticks. Les gènes ne peuvent pas connaître la réponse.
- Les créatures voient la **sorte** des plantes (devant elles et sous elles), jamais leur **valeur**.
- La touche `V` montre à l'observateur la vérité du moment : les plantes toxiques apparaissent en pourpre.

L'observatoire mesure la part de **bonnes bouchées** par rapport au hasard (la part de la végétation qui est nourrissante), et surtout **les mêmes individus jeunes (avant 600 ticks), puis adultes (après 1 500 ticks)**. S'ils choisissent mieux en vieillissant, seul l'apprentissage pendant la vie peut l'expliquer.

**Résultats sur 300 000 ticks** (graines 42 et 2024) :

| | graine 42 | graine 2024 |
|---|---|---|
| bonnes bouchées (hasard) | 44–58 % (28–46 %) | 46–56 % (32–46 %) |
| mêmes individus : jeunes → adultes | 60–65 % → 50–59 % | 60–68 % → 54–60 % |
| neurones | 12 → 6,5 | 12 → 5,8 |
| plasticité | 0,09 → 0,37 | 0,09 → 0,17 |

- ✅ Ils **discriminent** les plantes : de 10 à 17 points au-dessus du hasard, en permanence. C'est une adaptation *dans l'instant* : goûter, avoir mal, s'arrêter.
- ❌ Ils ne **progressent pas** au cours de leur vie. Les adultes choisissent même un peu *moins bien* que lorsqu'ils étaient jeunes, peut-être parce qu'ils gardent des habitudes devenues fausses après une inversion.
- ❌ Les cerveaux continuent de **rétrécir**, et les prédateurs s'éteignent tôt dans ce monde plus dur.

Conclusion : l'environnement réclame maintenant de l'adaptation, mais l'évolution y répond par des **réflexes** bon marché plutôt que par l'**apprentissage**. 300 000 ticks ne représentent qu'environ 400 générations, peut-être trop peu pour inventer une règle d'apprentissage efficace.

## Évolutions longues : sauvegarde et reprise

Inventer l'apprentissage demande des milliers de générations. Une évolution peut maintenant durer des heures, puis s'arrêter et reprendre **exactement** là où elle en était : tout est sauvegardé, y compris l'état du générateur aléatoire, et une reprise donne la même suite qu'une course continue (c'est vérifié).

```bash
# évolution de 20 millions de ticks, sauvegardée tous les 250 000 ticks
caffeinate -i ./genese --seed 42 --headless 20000000 --report 100000 \
    --save runs/longue-42.sav --checkpoint 250000 | tee runs/longue-42.log

# reprendre après une interruption (Ctrl-C sauvegarde avant de quitter)
./genese --load runs/longue-42.sav --headless 20000000 --save runs/longue-42.sav

# regarder le monde évolué dans la fenêtre (F5 y sauvegarde)
./genese --load runs/longue-42.sav
```

`caffeinate -i` (macOS) empêche la mise en veille pendant le calcul. Pour économiser la mémoire sur de très longues durées, les génomes complets des espèces éteintes sont libérés ; seuls leurs traits sont conservés pour l'arbre.

### Résultat : 20 millions de ticks (graine 42, 7 527 générations, 2 h 48)

| période (millions de ticks) | 0–1 | 1–3 | 3–6 | 6–10 | 10–15 | 15–20 |
|---|---|---|---|---|---|---|
| carnivores | 5 | 0 | 0 | 0 | 0 | 0 |
| taille / vision | 0,57 / 39 | 0,50 / 26 | 0,50 / 26 | 0,50 / 25 | 0,50 / 26 | 0,50 / 26 |
| neurones | 7,1 | 6,0 | 6,0 | 6,0 | 5,4 | 5,0 |
| plasticité | 0,33 | 0,38 | 0,33 | 0,34 | 0,28 | 0,28 |
| enfance (ticks) | 205 | 179 | 202 | 179 | 140 | 98 |
| bonnes bouchées (hasard) | 48 (33) | 45 (30) | 43 (30) | 46 (21) | 45 (18) | 44 (17) |
| mêmes individus jeunes → adultes | 54 → 48 | 62 → 48 | 61 → 46 | 60 → 47 | 61 → 47 | 60 → 47 |
| sens des signaux | 0,11 | 0,12 | 0,38 | 0,41 | 0,32 | 0,28 |
| dons (‰) / marquage (%) | 1,2 / 40 | 0,5 / 39 | 0,5 / 20 | 0,5 / 2 | 0,2 / 2 | 0,2 / 1 |

Ce qu'a « choisi » l'évolution : **la simplicité**. Les prédateurs disparaissent avant le premier million de ticks. Restent de minuscules herbivores presque aveugles (vision au minimum permis), à 5 neurones, à l'enfance de plus en plus courte. Les comportements coûteux (dons, marquage) sont abandonnés.
Deux acquis cependant : ils choisissent leur nourriture **2,6 fois mieux que le hasard** à la fin, et leurs signaux portent du sens (jalon atteint au tick 3 969 700).
Une énigme : les **adultes choisissent systématiquement moins bien que lorsqu'ils étaient jeunes** (60 % → 47 %). Une hypothèse à tester : la plasticité, mal réglée, dégraderait les réflexes innés avec l'âge, comme un « vieillissement » du cerveau.

**Leçon** : tant que la nourriture est partout et qu'on peut brouter sans regarder, percevoir et penser coûtent plus qu'ils ne rapportent. L'intelligence a besoin d'un monde où **chercher, prévoir et se coordonner** paient : ressources rares, dispersées et mobiles, prédateurs durables.

## Moteurs anti-déclin : montagnes, maladies, digestion généraliste

- **Montagnes** : des crêtes découpent le monde en régions. On peut les franchir, mais lentement, en dépensant de l'énergie, et rien n'y pousse.
- **Maladies évolutives** : des souches se transmettent par contact, mutent à chaque passage et infectent surtout les types immunitaires qui leur ressemblent. Être comme tout le monde devient dangereux (la reine Rouge). La guérison laisse une immunité contre la souche.
- **Digestion généraliste** : l'efficacité vaut 1 − régime² pour les plantes et 1 − (1 − régime)² pour la viande. Être à moitié carnivore n'est plus une impasse, donc la prédation peut se réinventer.
- **Monde jeune** : la toxicité des plantes, puis la soif, s'installent sur les 50 000 premiers ticks.

**10 millions de ticks (graine 42)** : la prédation **se réinvente à plusieurs reprises** (jusqu'à 188 carnivores au tick 2 000 000, puis 138 au tick 4 500 000), les épidémies touchent de 17 à 60 % de la population, et la vie en groupe atteint 2 à 5 fois le hasard. En revanche, le cerveau reste bloqué à 6 neurones et les dialectes ne dépassent pas le hasard.

## Biome riche, étape 1 : l'eau et la petite faune

- **Des lacs**, aux rivages plus fertiles. **Il faut boire** : on perd de l'eau à chaque tick (davantage en été et quand on est gros), on boit au bord de l'eau, et la déshydratation blesse.
- **Une petite faune autonome**, sans cerveau évolutif, qui broute, fuit et se reproduit. Les **insectes** se cueillent (action « manger »), le **gibier** et les **poissons** se chassent (action « attaquer ») et s'échappent souvent. Seuls ceux qui digèrent la viande en profitent. Quand une espèce de petite faune s'éteint, elle finit par revenir de l'extérieur.
- **Nouveaux sens** : petit animal le plus proche par secteur, eau devant soi, soif.

Premiers 100 000 ticks : la chaîne alimentaire se complexifie, avec **482 omnivores et 341 carnivores sur 909 créatures** (graine 42). Sur la graine 7, pour la première fois, **les cerveaux et les yeux grandissent** : 13,5 neurones et une vision de 130 à 180.

## Commandes

Espace pause · `+`/`-` vitesse · `T` turbo · molette/clic droit caméra · clic inspecter · `Tab` plus longue lignée ·
`F` suivre (on passe automatiquement à la descendance quand l'individu meurt) · `P` arbre phylogénétique · `O` observatoire social · `V` vérité (plantes toxiques) · `F5` sauvegarder · `C` couleurs · `M` météorite · `N` +50 organismes · `R` nouveau monde · `G`/`H` graphiques/aide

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
5 bis. **Stabilité de l'écosystème** sur de très longues durées, pour que les prédateurs ne s'éteignent pas (mondes plus grands, refuges, migrations) : c'est la condition pour que la vie sociale persiste.
6. **Multicellularité** : des cellules qui s'agrègent et se spécialisent.
7. **Mesures d'évolution ouverte** (activité évolutive de Bedau-Packard), pour savoir si la complexité continue de croître.
