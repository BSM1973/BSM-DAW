# MASTER LOCK — qualification du candidat BASE

## Périmètre et état

Le moteur à qualifier est celui de la révision `2b9b3da2541bfbc8d1b6bf441bebd71335836546`.
Le contrôle des rapports de `dba9e18f7eb5e0617b5a10043d0c8f4d352f8bb3` ne change
ni le DSP ni les sources de l'application. L'opérateur a déclaré la qualification
physique terminée le 19 décembre 2026 ; les rapports bruts ne sont pas annexés à ce
dépôt et ne sont donc pas vérifiés indépendamment. Cette déclaration permet
d'entamer la préparation du candidat, pas de transformer une preuve manquante
en mesure réussie. Le contrôle automatique des rapports reste disponible.

Les artefacts de Fast Diagnostic sur MAIN sont explicitement nommés
**Liberty Native FreeSpirit Preview**. Ils ne constituent pas une édition
commerciale BASE, STANDARD ou ULTIMATE. CMake refuse toujours STANDARD et
ULTIMATE tant que leurs moteurs natifs ne sont pas disponibles. Le présent bloc
ne retire aucun de ces garde-fous.

## Qualification indépendante

Le workflow `Liberty BASE Candidate Qualification` construit explicitement :

- macOS ARM64, Release, `LIBERTY_DAW_EDITION=BASE` ;
- Windows x64, Release, `LIBERTY_DAW_EDITION=BASE` ;
- `LIBERTY_NATIVE_PREVIEW=OFF` et `LIBERTY_MUSES_HOSTED_QA=OFF` sur les deux plateformes ;
- les régressions CTest natives de cette configuration, dont lecture audio,
  CPU callback, plan temps réel, PDC, édition, MIDI et MUSES.

Après réussite, il produit un ZIP de diagnostic BASE, son SHA-256, un statut
explicite de candidat interne et `BASE-PROVENANCE.json`. Le Mac porte uniquement
une signature ad hoc locale. Aucun appel de notarisation, certificat de
distribution, publication GitHub ou Release Center n'est effectué. Le workflow
ne crée ni branche ni tag.

Le contrôleur de provenance exige le vrai commit de la CI, les paramètres CMake,
l'architecture du binaire, les révisions Git résolues des dépendances (_deps),
l'absence de changement de fichiers suivis et de dépendances exclusives à la
preview. Il enregistre également l'empreinte de l'exécutable effectivement
empaqueté. Ses fixtures Git et en-têtes synthétiques sont des tests du
contrôleur, pas des tests matériels ou des builds natifs.

Le verrouillage du moteur n'est pas le verrouillage de toute la chaîne de
construction : Signalsmith Stretch est encore configuré sur une référence
`main` mobile. Les révisions réellement résolues doivent être rapprochées
entre plateformes puis épinglées avant une reconstruction de livraison.
Aucune version de dépendance n'a été choisie arbitrairement dans ce bloc.

## Conditions restantes avant MASTER APPROVAL

- Réussite de tous les workflows nécessaires, notamment l'endurance GROUP du
  contrôle précédent et les deux nouveaux jobs BASE.
- Examen de la provenance BASE sur les deux plateformes ; en cas de divergence
  des dépendances, ne pas considérer les exécutables comme équivalents.
- Vérification des rapports matériels déjà exécutés, puis confirmation sur le
  candidat BASE (la preview n'est pas un binaire BASE identique).
- Tests des projets réels, plugins tiers, périphériques et reprise de session
  prévus dans le plan physique. Aucun succès de matériel réel n'est déduit
  des tests CI.
- Revue du candidat de livraison, approbation explicite et, uniquement dans
  une étape ultérieure autorisée, procédure Release Center.

`MASTER_APPROVAL=NOT_GRANTED` reste la seule valeur émise par ce workflow.


## FINAL REGRESSION & DEPENDENCY LOCK

Premier candidat BASE, commit `375455c8c4dd571b9fb2f45571f4dde4a44c65f8` :
Mac ARM64 vert, Windows x64 26/27 tests réussis, échec de
`ArrangementToolsSmoke` sur la lecture de pixels de la grille MIDI.
Le CPU callback est vert sur Windows. Le code JUCE 8.0.10 de Direct2D
(`juce_Direct2DImage_windows.cpp`) interdit l'accès `BitmapData` pendant
la vie d'un contexte `Graphics`. Trois tests de peinture de l'Arrangement
sont corrigés : fin explicite du contexte avant lecture, lecture groupée
de l'overlay transparent, répertoire temporaire portable. Les assertions,
les gestes et les fonctions de rendu restent inchangés.

Le ZIP de provenance Mac (artefact 17309739169) a été récupéré et vérifié
contre son SHA-256 GitHub, le SHA-256 du ZIP interne et celui du binaire.
`cmake/LibertyDependencyLock.json` reprend exactement les quatre révisions
résolues dans ce candidat Mac ainsi que le gitlink `cmd/util` de Stretch.
CMake lit ce fichier et utilise les commits complets, y compris pour
la dépendance transitive Linear, déclarée avant Stretch. Les dépôts sont
récupérés sans shallow clone pour permettre l'utilisation de SHA complets.
Le contrôleur BASE exige que le jeu complet de dépendances, les SHA et les
sous-modules correspondent au verrou, puis enregistre le SHA-256 du verrou.
Un écart empêche l'emballage du candidat.

Le manifeste Windows précédent est absent, puisque son test de grille a
échoué. Les valeurs sont donc tirées du candidat Mac vérifié, et le nouveau
build Windows doit démontrer qu'il résout exactement les mêmes révisions.
Cette étape ne déclare ni la régression Windows corrigée en CI ni la
qualification physique BASE réussie avant l'obtention des résultats.
Les tests locaux de provenance et du verrou sont reproductibles sans
matériel ; ils ne sont pas un build natif.

## 21 décembre 2026 — entrée en MASTER APPROVAL / MUSES

- L'opérateur Didier a confirmé : les cinq voix MUSES fonctionnent, après réception de l'archive macOS ARM64 `17422993031` (run `50763180972`, révision `34b92eb5377ca74ccfb3ac34a93ecdf514ff9e63`). Cette confirmation concerne l'écoute de cette application native Preview ; elle ne constitue pas un rapport d'endurance ou une attestation de l'édition BASE sur les deux plateformes.
- Ce run a réussi les 20 contrôles indépendants (rapport `17422933000`) et les jobs natifs macOS et Windows. PULSE a réussi cette exécution après des échecs antérieurs ; ne pas masquer une nouvelle régression. Le modèle alternatif reste un essai non intégré.
- Le run BASE `50755793751` (révision `cde28608ecab29503d6a6b391f0f0bfa48cdfa88`) est vert sur les deux plateformes, mais il n'a pas exécuté cette transcription indépendante de l'édition BASE.
- Pour MASTER APPROVAL, le workflow BASE exporte maintenant les 20 WAV natifs et les soumet au même contrôle indépendant hors réseau que la Preview, sans assouplir les seuils. Les deux candidats BASE, leurs empreintes et leurs provenances ne sont promus sous le nom Master-Candidate-MUSES-QA qu'après succès des deux suites CTest et du contrôle vocal. Ce nom signifie candidat à examiner, pas approbation finale.
- La revue physique du binaire BASE livré et la revue des licences et notices des dépendances/modèles vocaux redistribués restent nécessaires avant toute publication commerciale. Les résultats matériels antérieurs déclarés ne sont pas transformés en rapports vérifiés.

Aucun changement DSP, moteur de voix ou édition commerciale, aucun tag, aucune notarisation, aucune publication. Le statut de provenance `MASTER_APPROVAL=NOT_GRANTED` est conservé jusqu'à la validation explicite du candidat BASE exact.

## 22 décembre 2026 — candidat BASE avec PULSE ONNX

Le run BASE `50837500489` (commit `68b129d9e2ec643c45006839e6da7eaf46a9baab`) est vert : régressions et provenance sur les deux plateformes, 20/20 WAV au contrôle indépendant. PULSE ONNX a obtenu zéro erreur sur ses quatre transcriptions. Candidat macOS ARM64 pour écoute physique : artefact `17455245968` ; rapport `17453897808`. PULSE est désormais le locuteur FR_M1 de Tiny-Voca ONNX, NEXUS utilise le profil TOM stabilisé. La validation physique antérieure ne couvre pas ce changement.

Le run Preview `50837500381` reste rouge (19/20 WAV) : ATLAS Windows, énoncé MAO, erreur de transcription automatique 26,67 % ; le seuil reste inchangé. Le nouvel audit UPMC mesure la répétabilité des deux locuteurs (ARIA et ATLAS), deux passages sur trois phrases, avant tout changement de leurs paramètres. Il ne modifie pas le DSP ni le candidat livré. GOLD MASTER définitif toujours bloqué par le contrôle Preview, la validation physique du BASE et la revue de redistribution.
