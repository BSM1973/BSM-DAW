# Realtime engine — préparation et qualification physique

## Périmètre

Référence de comparaison : commit `3b8e758a87c241d8856b946afd34c6193800c74e` sur `main`. Le commit intermédiaire `c4b4728307fad99f649c339016eb1153ce58c9f1` optimise les calculs Warp et reste préservé.

Le callback série peut prouver qu'une piste audio ne contient aucune contribution de clip dans le bloc courant. Le chemin neutre stéréo sans insert évite alors de relire le PCM déjà effacé. La détente du détecteur reste calculée avec les mêmes arrondis, les échantillons silencieux restent dans les dénominateurs RMS/corrélation et les étapes de capture, d'insert, de PDC et de routage ne sont pas supprimées. Les autres cas conservent le chemin de traitement existant. Le moteur parallèle de référence hors ligne conserve sa mesure à partir des échantillons.

## Validation automatisée

Le test existant `LibertyCpuPerformanceSmoke` est exécuté par `Liberty Fast Diagnostic` sur les deux plateformes. Il contient désormais une scène clairsemée de 32 pistes, deux régions stéréo séparées par du silence, quatre fréquences (44,1, 48, 96, 192 kHz) et six tailles (32, 64, 127, 128, 512, 1024). Le test exige la parité PCM exacte, les niveaux attendus pondérés par les silences, la phase, les pistes vides, le comptage des callbacks et la capacité du scratch. Les lignes `sparse_audio` du fichier `liberty-cpu-benchmark-trace.txt` donnent les pourcentages CPU et dépassements observés en rendu hors ligne. Ces statistiques ne constituent pas une certification matérielle.

## Passage sur machines physiques — avant MASTER APPROVAL

- Utiliser des builds Release Mac ARM64 et Windows x64 du commit exact, puis de la référence, avec la même interface, le même pilote et la même configuration.
- Mac : Core Audio sur l'interface physique ; Windows : ASIO lorsque le périphérique le propose. Utiliser uniquement les fréquences et buffers effectivement acceptés par le pilote. Relever les paramètres négociés, pas uniquement ceux demandés.
- Comparer 32/64/128 échantillons à 44,1 et 48 kHz ; compléter à 96 et 192 kHz ainsi qu'à 256/512/1024 lorsque le matériel le permet. Ne pas déclarer validée une combinaison indisponible.
- Préparer deux projets reproductibles : 32 pistes majoritairement vides avec quelques régions audibles, puis 32/64/128 pistes actives selon la capacité réelle. Inclure lecture, boucle, saut, changement de mute/solo, départ/arrêt, silence entre régions puis réactivation. Tester aussi des pistes avec inserts générant des queues, un bus et une compensation de latence active lorsqu'elle est disponible.
- Pour chaque configuration, relever CPU moyenne/max, dépassements de budget callback, pertes de flux ou XRUN signalés par le pilote lorsque disponibles, interruptions audibles et durée. Exécuter un passage d'au moins 60 minutes aux configurations 32 et 64 échantillons retenues pour la cible commerciale ; arrêter et documenter toute perte de flux.
- Conserver les rapports bruts, la version du système, le matériel, pilote, fréquence/buffer, le commit et les résultats comparatifs. Si un compteur matériel est indisponible, l'indiquer explicitement plutôt que le remplacer par zéro.
- Critères de passage proposés : aucune régression PCM sur les fixtures CI, aucun dépassement de budget ni perte de flux sur les configurations physiques retenues, aucune régression auditive, inserts et PDC fonctionnels. Une CI verte ne remplace jamais ce passage.

Statut initial : qualification physique non réalisée. Aucun MASTER APPROVAL, aucune notarisation et aucune publication d'installateur dans ce bloc.

## Outil de qualification matérielle intégré

Le mode autonome ci-dessous ouvre un périphérique via le vrai gestionnaire audio de Liberty, sans ouvrir de projet utilisateur et sans entrées audio/MIDI. Il n'appelle pas le rendu hors ligne. Il laisse le message loop JUCE fonctionner avec un timer. Baisser le niveau d'écoute et fermer les autres DAW avant la mesure : la fixture émet une tonalité à 220 Hz, de crête numérique totale théorique au plus 0,05 (hors traitement hôte). Aucun réglage habituel ni pilote n'est choisi automatiquement.

### 1 — Lister les périphériques (aucun flux ouvert)

Dans le Terminal macOS, adapter le chemin au binaire réellement téléchargé (le nom du binaire est Liberty) :

```sh
APP="/Applications/Liberty.app/Contents/MacOS/Liberty"
"$APP" --physical-audio-devices "$HOME/Desktop/liberty-devices.txt"
```

Sous Windows, depuis l'Invite de commandes, remplacer le chemin par celui de l'EXE réellement extrait :

```bat
start "" /wait "C:\Liberty\Liberty.exe" --physical-audio-devices "%USERPROFILE%\Desktop\liberty-devices.txt"
```

Le fichier doit être nouveau. Copier exactement les deux valeurs `backend` et `output` de la ligne qui correspond à l'interface physique (pour Studio 1824C, le nom exact varie selon le système/pilote). Ne pas utiliser une sortie virtuelle ou Bluetooth pour la qualification commerciale.

### 2 — Lancer une mesure unique

Ordre strict des arguments : **backend, output, rate, frames, lanes, seconds, mode, report, revision**. Chaque nom contenant des espaces est entre guillemets. La révision est une étiquette indiquée par l'opérateur, à confronter à la révision de l'artefact GitHub ; le programme ne l'atteste pas.

Exemple macOS, à adapter aux noms effectivement listés et au commit de l'artefact :

```sh
"$APP" --physical-audio-qualification "CoreAudio" "<nom exact du périphérique>" 48000 32 32 3600 sparse "$HOME/Desktop/liberty-48k-32-sparse.txt" "<commit de l'artefact>"
```

Exemple Windows (Invite de commandes) :

```bat
start "" /wait "C:\Liberty\Liberty.exe" --physical-audio-qualification "ASIO" "<nom exact du périphérique>" 48000 64 32 3600 dense "%USERPROFILE%\Desktop\liberty-48k-64-dense.txt" "<commit de l'artefact>"
```

- Fréquences : 44100 / 48000 / 96000 / 192000. Buffers : 32 / 64 / 128 / 256 / 512 / 1024. Pistes : 32 / 64 / 128. Durée : 10–3600 secondes.
- `sparse` : quatre pistes avec signal dont trois alternent 30 s de son et de silence ; les autres restent vides. `dense` : toutes les pistes jouent. `pdc` : scène dense avec insert de test JUCE à 37 échantillons de latence, bus et PDC matériel expérimental opt-in ; ce n'est pas une qualification AU/VST3 tiers ni une mesure de loopback.
- Commencer par 10 secondes de vérification ; retenir la configuration uniquement si réellement négociée, puis relancer avec 3600 s et un **nouveau fichier rapport**.
- Le compteur brut du pilote reste distinct des dépassements mesurés dans le callback. Le test exige à la fois la durée murale demandée et les trames réellement avancées par le moteur, sans extrapolation temporelle de l'UI. Un changement du périphérique, une perte de signal, un dépassement ou un XRUN connu arrête le test.
- `CALLBACK_PASS` (code 0) : critères automatiques réussis pour ce test, sur ce périphérique et ces paramètres seulement. `INCOMPLETE_DRIVER_XRUN` (code 18) : le compteur natif de XRUN est absent ou discontinu ; ne pas assimiler à zéro XRUN. `FAIL` ou `ABORTED` (code 17) : corriger ou refaire le test. Un rapport sans status terminal est incomplet.
- Le rapport contient les paramètres négociés, le temps de rendu, CPU callback moyen/max (ratio au budget, et non CPU OS), dépassements, XRUN natif, crêtes internes, latence PDC déclarée et replis. Il ne prouve ni le son réellement sorti des convertisseurs ni la latence aller-retour : écoute manuelle et vérification physique restent requises.

Le mode de qualification ne délivre jamais MASTER APPROVAL. Garder les rapports bruts Mac et Windows sur le même commit. Le test portable de classification est ajouté à la CI existante ; l'ouverture matérielle est explicite et manuelle.

## Optimisation des sessions longues — index de régions

Les listes de régions immuables sont désormais indexées à leur préparation, hors callback. Un arbre de bornes sur des sous-listes contiguës élimine les régions incompatibles avec la fenêtre audio courante. Il ne trie jamais les voix, ne change pas les deux arrondis indépendants (début, durée), et garde le chemin ordonné existant pour les fenêtres de 16 candidates ou moins. Les listes non ordonnées peuvent également utiliser l'arbre. En cas d'échec de construction ou de bornes non sûres, le chemin conservateur reste disponible.

La fixture portable de 2 001 régions (un clip de 1 200 s et 2 000 clips courts) visite exactement deux candidates au point de mesure à 998,52 s, contre 1 998 dans l'ancienne fenêtre ordonnée. Les fixtures couvrent les sauts avant/arrière, les clips chevauchants, non ordonnés et sous-échantillon, quatre fréquences et six buffers. La CI audio compare en plus le PCM stéréo exact d'une liste de 123 clips à trois voix de référence, en rendu série et multicœur, sur quatre fréquences et quatre tailles. Ces observations comptent des candidates et vérifient la parité ; elles ne mesurent pas la latence ni la charge sur matériel réel. La qualification physique reste requise.

## PDC dynamique — chemin stable optimisé

Le délai dynamique conserve l'historique stéréo préalloué lors du bypass ou d'une compensation stable de zéro échantillon. Ce chemin mémorise les échantillons par segments contigus, gère les retours du curseur et ne recopie que les dernières données encore accessibles lorsque le bloc dépasse l'anneau. Les sorties restent inchangées. Le chemin non nul stabilisé ne calcule plus les taps précédents inutilisés ; les transitions gardent exactement les deux taps, la formule de fondu et la gestion du dernier changement demandé. Les resets invalident toujours l'historique sans effacer l'anneau. Aucun changement de la politique PDC matérielle expérimentale ni de son activation par défaut.

Le test portable compare bit à bit l'ancien traitement scalaire et le nouveau sur sept capacités d'historique, six tailles de bloc, les changements rapides, le wrap, les resets, le retour au délai nul en cours de bloc, les canaux absents et aliasés ainsi que les zéros signés. Les tests existants du banc à 128 pistes restent exécutés. Le microbenchmark local isolé du délai nul à 128 pistes (240 000 échantillons par piste, médiane de cinq passages, capacité de 12 000 échantillons) a montré des ratios d'accélération d'environ 5,53 à 8,40 sur les buffers de 32, 64 et 128. Ce sont des observations de calcul isolé sur l'environnement de développement, pas une mesure du CPU du DAW, ni de la latence ou des décrochages sur une interface audio physique.

## Low latency 32/64 — planification MIDI du callback

Les chemins arrangement et Step preview (Step Sequencer) ne calculent la conversion fréquence/hauteur et les clés de probabilité que si une note-on, note-off ou reprise est effectivement candidate dans la fenêtre du bloc. Les probabilités 0 et 100 évitent le mélange de clé. Le tirage des probabilités intermédiaires conserve bit à bit les mêmes clés et opérations, y compris le numéro de cycle propre à la préécoute. Les limites de bloc semi-ouvertes, l'ordre de parcours des notes, l'offset des événements, les reprises de transport et les queues des instruments restent inchangés. Le parcours des notes subsiste ; il ne s'agit pas d'une indexation MIDI ni d'un nouveau scheduler multicœur.

La régression portable compare les résultats à l'oracle des anciens calculs sur 10 000 notes, quatre fréquences, quatre buffers, les limites de bloc et reprises ainsi que les clés de boucles de préécoute. Dans une fenêtre à 5 s à 48 kHz, seulement 2 et 4 notes candidates déclenchent les calculs de hauteur/probabilité à respectivement 32 et 64 échantillons, au lieu de les calculer sur toutes les 10 000 notes. Il s'agit d'un comptage de candidates de la fixture, pas d'une mesure globale de CPU, de timing matériel ou de qualification physique. Les tests de non-régression du moteur et les essais physiques restent requis.


## Contrôle des preuves — FINAL PHYSICAL ENDURANCE & MASTER LOCK

Le contrôleur en lecture seule `Scripts/physical_qualification_gate.py` accepte les ZIP
créés par les kits Mac ARM64 et Windows x64 du commit moteur `2b9b3da2541bfbc8d1b6bf441bebd71335836546`
(artefacts GitHub 17306315956 et 17306257583). Ce commit reste la référence de mesure :
le nouveau bloc ajoute seulement un contrôleur, ses tests et la documentation ; aucun changement DSP.
Les empreintes attendues des artefacts et des exécutables sont épinglées au contrôleur.
Une nouvelle version du moteur nécessite de revoir ces références à partir de la CI.

```sh
python3 Scripts/physical_qualification_gate.py rapport1.zip rapport2.zip
```

Sans argument, le contrôleur indique les cases encore manquantes. Il ne lance aucun
périphérique et ne produit aucun rapport physique. Il lit les archives sans les extraire,
rejette les chemins inattendus et vérifie le contexte, les deux mesures (10 s et 3600 s),
la configuration négociée, l'identité de la révision indiquée, l'absence de dépassement
et de XRUN connus, la cohérence du budget, la progression, les crêtes internes ainsi
que la PDC de la fixture à 37 échantillons. Le compteur XRUN indisponible, une observation
d'écoute incertaine, un rapport tronqué ou contradictoire ne permettent pas de passer.
Les tests synthétiques du contrôleur ne constituent pas une mesure physique.

Matrice minimale **proposée** de revue callback : CoreAudio sur Mac puis ASIO sur Windows,
48 kHz, 32 et 64 échantillons, 32 pistes, modes sparse/dense/pdc (12 cases).
Les résultats de densité plus élevée et des autres fréquences sont acceptés comme
preuves complémentaires mais ne remplacent pas automatiquement ces cases.
Les cases de chaque plateforme doivent avoir le même périphérique, système et CPU déclarés ; une incohérence entre machines bloque la revue.\nUne configuration indisponible est une limite documentée, pas un succès ;
toute adaptation de cette matrice relève de la décision humaine.
La première priorité est une mesure Mac 48 kHz / 32 échantillons / sparse,
puis 64 échantillons ; il n'est pas nécessaire de terminer toutes les cases pour soumettre un rapport.

Codes : 17 = au moins un rapport rejeté, 18 = matrice incomplète,
0 = `REVIEW_READY` (matrice proposée complète et cohérente, **non** MASTER APPROVAL).
Aucun rapport ne peut produire MASTER APPROVAL. Une empreinte renseignée dans un rapport
est un élément de provenance déclaré par l'opérateur, pas une preuve cryptographique
de l'exécution matérielle. Les essais de projets réels, la mesure de latence physique,
les plugins tiers, les sessions haute densité, les fréquences alternatives, la comparaison
avec la référence et la revue matérielle/manuelle restent requis avant décision finale.
