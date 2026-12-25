# MUSES — PHYSICAL MASTER APPROVAL

Date d'ouverture : 25 décembre 2026.
Statut : **MAC ARM64 — QUALIFICATION PHYSIQUE CONFIRMÉE PAR L’OPÉRATEUR ; GOLD MASTER FINAL LOCK MAC**. Windows x64 : qualification automatique verte, qualification physique en attente. Approbation globale multiplateforme non acquise.

## Candidat figé

- Version : MUSES v0.2.9 — INTELLIGENCE ENGINE FINAL LOCK.
- Source : `7be9b9e2ecd8402949b080871ead4b1bbaaab5f0` (MAIN).
- [Qualification BASE](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034) : succès.
- [Mac ARM64 BASE](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034/artifacts/17793297045).
- [Windows x64 BASE](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034/artifacts/17793791338).
- [Écoutes natives Mac](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034/artifacts/17793516597).
- [Rapport automatique d'intelligibilité](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034/artifacts/17794625518).
- Les six workflows du commit candidat sont terminés avec succès : Native Final Qualification (51645854010), BASE Candidate (51645854034), Fast Diagnostic (51645854027), Final Structure QA (51645854135), Song Creator QA (51645854024), Creative Qualification (51645853920).
- La qualification indépendante des vingt WAV natifs français est verte. Elle ne remplace pas l'évaluation acoustique et conversationnelle humaine.

## Conditions d'essai

Installer le candidat exact dans un emplacement local ; conserver les réglages et projets existants. Sur Mac Apple Silicon, tester d'abord avec la PreSonus Studio 1824C et un casque filaire si disponible, puis les haut-parleurs à niveau modéré. Autoriser la capture microphone dans macOS si nécessaire. Décrire le modèle du Mac, la version de macOS, le périphérique, la fréquence d'échantillonnage et la taille de tampon. Utiliser un projet de test séparé, uniquement avec des éléments appartenant à l'opérateur ou des signaux de test. Ne pas installer Piper, Whisper ou Qwen séparément.

## Contrôles physiques

Le 25 décembre 2026, Didier a confirmé : « Les essais physiques sont validés sur Mac. » Cette confirmation globale est consignée pour P01–P12 côté Mac. Les résultats détaillés, mesures de latence, versions du système et paramètres matériels n'ont pas été transmis ; ils ne sont pas inventés. Le contrôle P13 Windows reste non testé.

| ID | Essai | Critère de réussite | Résultat |
|---|---|---|---|
| P01 | Ouvrir MUSES et sélectionner le microphone | Un seul bouton Démarrer la conversation permet le dialogue ; le statut indique l'écoute | Confirmé globalement par l’opérateur (Mac) |
| P02 | Dicter une demande en français, avec accents et termes MAO | Transcription compréhensible, réponse pertinente, voix française | Confirmé globalement par l’opérateur (Mac) |
| P03 | Régler 60 s puis 120 s et parler au-delà de 30 s, sans pause terminale | Le tour ne s'interrompt pas à 8 s ; durée maximale respectée | Confirmé globalement par l’opérateur (Mac) |
| P04 | Faire une pause courte puis terminer la phrase | Fin de parole détectée, transcription et réponse sans clic supplémentaire | Confirmé globalement par l’opérateur (Mac) |
| P05 | Enchaîner cinq tours sur le même sujet | Reprise automatique et contexte conservé, sans répétition indue | Confirmé globalement par l’opérateur (Mac) |
| P06 | Passer successivement par les cinq MUSES | Chaque voix répond en français, distincte, intelligible, sans mots avalés ; évaluer chacune séparément | Confirmé globalement par l’opérateur (Mac) |
| P07 | Interrompre la réflexion, interrompre la voix, puis annuler | Retour dans un état cohérent, aucune réponse annulée ne réapparaît | Confirmé globalement par l’opérateur (Mac) |
| P08 | Tester casque puis haut-parleurs | La réponse de MUSES ne déclenche pas une boucle acoustique de dialogue ; consigner les conditions | Confirmé globalement par l’opérateur (Mac) |
| P09 | Demander une analyse du projet ou du mix | Réponse cohérente avec l'état réel du projet, aucune mesure inventée ni modification sans demande | Confirmé globalement par l’opérateur (Mac) |
| P10 | Sélectionner le collectif (3 MUSES max.) | Réponses pertinentes, distinctes et ordonnées ; pas de mélange entre les historiques individuels | Confirmé globalement par l’opérateur (Mac) |
| P11 | Jouer/enregistrer de l'audio pendant plusieurs échanges à 32 puis 64 samples (si le périphérique le permet) | Comparer au même projet sans MUSES ; aucun décrochage, clip anormal, perte de synchronisation ou latence supplémentaire audible imputable à MUSES | Confirmé globalement par l’opérateur (Mac) |
| P12 | Sauvegarder, fermer, rouvrir le projet et relancer MUSES | Pas de perte de projet, configuration audio ou fonctions BASE ; aucun crash | Confirmé globalement par l’opérateur (Mac) |
| P13 | Refaire les contrôles critiques sur Windows x64 | Pas de régression de la voix, de la capture ni du DSP | Non testé |

Pour P06, renseigner séparément les cinq noms affichés, leur intelligibilité (bonne / moyenne / mauvaise) et les exemples de prononciations problématiques. Mesurer si possible le temps de fin de parole vers transcription, puis vers le premier son de réponse. Noter les clics audio et erreurs visibles. Ne pas enregistrer de conversation privée.

## Décision de publication

- Vert : tous les workflows requis du candidat sont verts **et** les essais physiques requis sont effectivement validés par l'opérateur sur les plateformes visées.
- Rouge : conserver le candidat non approuvé, relever l'ID de l'essai, les conditions, étapes de reproduction et, si disponibles, les journaux non sensibles ; corriger sur MAIN puis requalifier le nouveau candidat.
- Non testé n'est pas vert. Aucun marquage MASTER APPROVAL ni notarisation automatique avant décision documentée.
- Ce protocole ne modifie ni le DSP, ni les cinq voix, ni les binaires du candidat. Aucun Autopilot, aucune nouvelle branche.

## GOLD MASTER FINAL LOCK — 25 décembre 2026

- Périmètre du verrou : candidat **macOS ARM64 v0.2.9**, validé physiquement par l’opérateur. Windows x64 reste candidat, pas Gold Master physique.
- Source exécutable figée : `7be9b9e2ecd8402949b080871ead4b1bbaaab5f0`. Aucun changement de code depuis cette source ; le commit de protocole `1491a90c535cce4e7623afd98c7ff221765a58f0` n'ajoute qu'un document.
- Les six workflows du candidat et les quatre workflows du commit de protocole (51747787889, 51747787875, 51747787896, 51747787874) sont tous terminés avec succès.
- Archive Mac exacte : artifact 17793297045, empreinte GitHub `sha256:e103d562c02e40cf186d4d8e1997b06d9351c33d69701b15a26ca52b7f4b801d`, expiration 2027-01-07T18:59:18Z.
- Archive Windows candidate : artifact 17793791338, empreinte GitHub `sha256:df9bdaae9a7c5bd236c432ba90e96b8c23cac67ec25f4913054335600b1d31d8`, expiration 2027-01-07T19:02:01Z.
- Les empreintes identifient les archives Actions, pas les binaires désarchivés ; conserver une copie locale du candidat avant expiration. Aucun artefact reconstruit n'est présumé identique à l'archive testée.
- DSP, cinq voix MUSES, Whisper et Qwen : sources et ressources du candidat inchangées. Aucun Autopilot, aucune branche supplémentaire, aucune notarisation ni publication.
- Cette décision ne valide pas les essais Windows non réalisés. La publication globale reste bloquée jusqu'à qualification physique Windows et vérification des contrôles requis. Toute modification du candidat logiciel exige une requalification. Les éventuels workflows du présent commit documentaire restent à contrôler.
