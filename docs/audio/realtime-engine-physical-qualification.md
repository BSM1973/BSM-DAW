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
