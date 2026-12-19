# MUSES — synthèse neuronale locale et qualification UTF-8

## Utilisation
Dans **MUSES > Dialoguer > Réglages**, activer la synthèse neuronale locale, choisir l'exécutable Piper (CLI moderne, testée en CI avec la version 1.4.2), puis renseigner un modèle français pour chacun des cinq assistants. Le modèle et son fichier de configuration doivent rester ensemble : `voix.onnx` et `voix.onnx.json`. Les fichiers et le programme sont installés séparément ; aucune installation ni connexion réseau n'est déclenchée par le DAW. Seuls les programmes et modèles de confiance doivent être sélectionnés.

Une voix système reste disponible lorsque le mode neuronal est désactivé explicitement. En mode neuronal, une erreur de modèle ou de processus est affichée et ne déclenche jamais une voix système de remplacement.

Piper : https://github.com/OHF-Voice/piper1-gpl
Modèles : https://huggingface.co/rhasspy/piper-voices

Chaque modèle a ses propres conditions d'utilisation : vérifier ses licences avant de préparer un futur pack de diffusion commerciale. Ce changement ne distribue ni le moteur tiers ni les poids de modèles.

## Qualification
Le workflow MUSES Native Final Qualification installe un environnement Python de test isolé, prépare un modèle français SIWIS de test épinglé à une révision et vérifie ses fichiers. Il lance le test natif sur macOS ARM64 et Windows x64, y compris cinq rendus neuronaux des textes de présentation. Le modèle de test unique sert à valider l'inférence et l'intégration PCM, pas cinq timbres différents ni la qualité perceptive. Aucun de ces fichiers externes n'est inclus dans les installateurs BASE.

Les tests vérifient également le stockage des préférences, la validation de la langue, les chemins accentués, l'annulation, l'absence de repli silencieux, les caractères français dans les widgets JUCE et la réparation de séquences héritées. L'intégrité des sources est contrôlée par FrenchTextRegression.py.

Pour une qualification physique, choisir cinq modèles français appropriés, écouter les cinq voix sur l'interface audio réelle à différents débits et vérifier les caractères à l'écran sur les fenêtres principales et secondaires. Ne pas considérer le MASTER APPROVAL comme acquis à partir de ces seuls tests automatisés.
