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
