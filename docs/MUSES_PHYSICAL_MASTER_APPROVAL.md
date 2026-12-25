# MUSES — PHYSICAL MASTER APPROVAL

Date d'ouverture : 25 décembre 2026.
Statut : **EN ATTENTE DE QUALIFICATION PHYSIQUE**. Aucun résultat matériel n'est présumé.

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

## Contrôles à renseigner (OK / KO / non testé)

| ID | Essai | Critère de réussite | Résultat |
|---|---|---|---|
| P01 | Ouvrir MUSES et sélectionner le microphone | Un seul bouton Démarrer la conversation permet le dialogue ; le statut indique l'écoute | Non testé |
| P02 | Dicter une demande en français, avec accents et termes MAO | Transcription compréhensible, réponse pertinente, voix française | Non testé |
| P03 | Régler 60 s puis 120 s et parler au-delà de 30 s, sans pause terminale | Le tour ne s'interrompt pas à 8 s ; durée maximale respectée | Non testé |
| P04 | Faire une pause courte puis terminer la phrase | Fin de parole détectée, transcription et réponse sans clic supplémentaire | Non testé |
| P05 | Enchaîner cinq tours sur le même sujet | Reprise automatique et contexte conservé, sans répétition indue | Non testé |
| P06 | Passer successivement par les cinq MUSES | Chaque voix répond en français, distincte, intelligible, sans mots avalés ; évaluer chacune séparément | Non testé |
| P07 | Interrompre la réflexion, interrompre la voix, puis annuler | Retour dans un état cohérent, aucune réponse annulée ne réapparaît | Non testé |
| P08 | Tester casque puis haut-parleurs | La réponse de MUSES ne déclenche pas une boucle acoustique de dialogue ; consigner les conditions | Non testé |
| P09 | Demander une analyse du projet ou du mix | Réponse cohérente avec l'état réel du projet, aucune mesure inventée ni modification sans demande | Non testé |
| P10 | Sélectionner le collectif (3 MUSES max.) | Réponses pertinentes, distinctes et ordonnées ; pas de mélange entre les historiques individuels | Non testé |
| P11 | Jouer/enregistrer de l'audio pendant plusieurs échanges à 32 puis 64 samples (si le périphérique le permet) | Comparer au même projet sans MUSES ; aucun décrochage, clip anormal, perte de synchronisation ou latence supplémentaire audible imputable à MUSES | Non testé |
| P12 | Sauvegarder, fermer, rouvrir le projet et relancer MUSES | Pas de perte de projet, configuration audio ou fonctions BASE ; aucun crash | Non testé |
| P13 | Refaire les contrôles critiques sur Windows x64 | Pas de régression de la voix, de la capture ni du DSP | Non testé |

Pour P06, renseigner séparément les cinq noms affichés, leur intelligibilité (bonne / moyenne / mauvaise) et les exemples de prononciations problématiques. Mesurer si possible le temps de fin de parole vers transcription, puis vers le premier son de réponse. Noter les clics audio et erreurs visibles. Ne pas enregistrer de conversation privée.

## Décision de publication

- Vert : tous les workflows requis du candidat sont verts **et** les essais physiques requis sont effectivement validés par l'opérateur sur les plateformes visées.
- Rouge : conserver le candidat non approuvé, relever l'ID de l'essai, les conditions, étapes de reproduction et, si disponibles, les journaux non sensibles ; corriger sur MAIN puis requalifier le nouveau candidat.
- Non testé n'est pas vert. Aucun marquage MASTER APPROVAL ni notarisation automatique avant décision documentée.
- Ce protocole ne modifie ni le DSP, ni les cinq voix, ni les binaires du candidat. Aucun Autopilot, aucune nouvelle branche.
