# LIBERTY DAW — FINAL GLOBAL INTEGRATION & RELEASE QUALIFICATION

26 décembre 2026 — MAIN.

**Statut : intégration automatisée verte ; GOLD MASTER macOS ARM64 confirmé ; Windows x64 en attente de qualification physique ; publication globale non autorisée.**

## Référence figée

- Candidat v0.2.9 : `7be9b9e2ecd8402949b080871ead4b1bbaaab5f0`.
- Verrou Mac : `11fc455d77f26bc84b0b409088f83ba40733d34e`.
- Comparaison GitHub entre ces références : seul `docs/MUSES_PHYSICAL_MASTER_APPROVAL.md` a été ajouté ; aucune modification du code, du DSP, des voix, de Whisper ni de Qwen.
- Validation physique Mac confirmée par Didier le 25 décembre, consignée dans [MUSES_PHYSICAL_MASTER_APPROVAL.md](MUSES_PHYSICAL_MASTER_APPROVAL.md). Les mesures matérielles détaillées n'ont pas été transmises.

## Preuves CI contrôlées

| Contrôle | Workflow / job | Résultat |
|---|---|---|
| Structure finale MUSES | [51776051711](https://github.com/BSM1973/BSM-DAW/actions/runs/51776051711) | 8/8 jobs réussis |
| Création, orchestration, insertion, collaboration MUSES | [51776051726](https://github.com/BSM1973/BSM-DAW/actions/runs/51776051726) | 20/20 jobs réussis |
| Qualification native Mac/Windows ; transcription indépendante des 20 WAV | [51776051675](https://github.com/BSM1973/BSM-DAW/actions/runs/51776051675) | 3/3 jobs réussis |
| Diagnostic global Mac, Mixer, Mastering, Browser Windows, MUSES portable, stabilité | [51776051707](https://github.com/BSM1973/BSM-DAW/actions/runs/51776051707) | 6/6 jobs réussis |
| Candidat BASE Mac/Windows et gate vocal indépendant | [51645854034](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034) | 3/3 jobs réussis |
| Qualification créative Clang/GCC | [51645853920](https://github.com/BSM1973/BSM-DAW/actions/runs/51645853920) | 2/2 jobs réussis |

Le dernier verrou comporte **37/37 jobs réussis sur 4 workflows**. Les six workflows du candidat initial sont également verts. Les jobs BASE et créatifs ci-dessus sont des preuves complémentaires sur le candidat initial, pas des jobs du dernier verrou.

Le [diagnostic natif Mac](https://github.com/BSM1973/BSM-DAW/actions/runs/51776051707/job/160064323310) a réussi les étapes de validation de l'interface et de son encodage français, PERFORMANCE/MIDI, mixeur et CANAL A/B, lecture et fades, Warp (export et contrôle indépendant WAV), benchmark callback audio, sauvegarde projet XML, édition et Undo/Redo, Drum Sampler, Step Sequencer, mesures spectrales et RICHE, vérification de bundle et DMG + SHA-256. Le [test headless Mac de stabilité callback de 60 minutes](https://github.com/BSM1973/BSM-DAW/actions/runs/51776051707/job/160067874321) est réussi. Ces tests ne constituent pas une mesure sur la machine Windows de l'opérateur. Aucune valeur de performance chiffrée non vérifiée n'est revendiquée.

## Archives exactes du candidat

| Plateforme | Artefact GitHub | SHA-256 archive Actions |
|---|---|---|
| macOS ARM64 — Gold Master physique confirmé | [17793297045](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034/artifacts/17793297045) | e103d562c02e40cf186d4d8e1997b06d9351c33d69701b15a26ca52b7f4b801d |
| Windows x64 — candidat automatisé validé, physique en attente | [17793791338](https://github.com/BSM1973/BSM-DAW/actions/runs/51645854034/artifacts/17793791338) | df9bdaae9a7c5bd236c432ba90e96b8c23cac67ec25f4913054335600b1d31d8 |

Les archives sont non expirées au 26 décembre, expiration le 7 janvier 2027. Conserver les ZIP exacts avant expiration. Ne pas substituer un nouveau build à celui validé sans requalification. Les empreintes sont celles déclarées par GitHub pour les archives, pas une mesure locale des fichiers extraits.

## Verrou final de sortie

- [x] Candidat Mac/Windows issu du même commit, qualification automatisée verte.
- [x] Régressions globales observées vertes, dont la stabilité et les voix natives.
- [x] Confirmation physique Mac reçue.
- [ ] Qualification physique Windows : lancement, sélection du périphérique audio, lecture/enregistrement, import/export, sauvegarde/réouverture, dialogue continu en français, cinq voix, annulation et DSP simultané à 32/64 samples si supportés, comparaison du projet témoin avec/sans MUSES. Noter les défauts et les conditions réelles.
- [ ] Contrôle des éventuels workflows du présent commit documentaire.
- [ ] Approbation globale après validation des points précédents ; aucun lancement de notarisation ni publication avant autorisation.

Vert : passer à l'étape suivante. Rouge : analyser le job/essai concerné, corriger sur MAIN, requalifier le candidat. Non testé n'est pas vert. Aucun Autopilot, aucune nouvelle branche. Ce rapport ne change ni les sources ni les binaires.
