# LIBERTY MUSES — architecture vocale (spécification, non implémentée)

Exigence : cinq partenaires parlants, voix françaises distinctes (LUMA, PULSE, ARIA, ATLAS, NEXUS), reconnaissance vocale, conversation contextualisée, dialogue entre partenaires, interruption, synchronisation labiale et expressions réelles. Fonctionnement local privilégié, pas d'abonnement IA obligatoire.

## Contrats à qualifier avant intégration

- Interface de synthèse vocale indépendante du fournisseur ; audio généré hors du callback temps réel, avec annulation et fin de lecture effectivement observées.
- Reconnaissance vocale sur action explicite du musicien, permissions microphone et indicateur visible ; pas d'écoute permanente par défaut.
- File de conversation sérialisée, identités distinctes, contexte du projet limité aux données nécessaires ; aucune transmission externe sans choix explicite.
- Animation de la bouche à partir de la parole réellement produite, pas de fausse animation de conversation.
- Les intentions musicales utilisent des opérations natives vérifiées. Toute insertion ou mutation musicale requiert confirmation et historique Undo/Redo.
- Aucun bouton de voix avant raccordement effectif. Validation macOS ARM64, Windows x64, français et accents, interruptions, latence, CPU/RAM, protection contre les rétroactions audio.

Étapes : v0.2.0 synthèse locale ; v0.2.1 reconnaissance ; v0.2.2 conversation ; v0.2.3 lip sync ; v0.2.4 dialogue multi-MUSES. Les fournisseurs, voix et licences doivent être évalués avant choix technique. Cette spécification n'implémente pas encore la voix.

## Contrat graphique v0.1.2.6

Le moteur d'expression reçoit sur le thread graphique une télémétrie de lecture vocale (identité du locuteur, lecture active, enveloppe normalisée 0–1). Les trames de plus de 250 ms, invalides, arrêtées ou appartenant à un autre personnage sont rejetées. La bouche ne simule plus la parole par oscillation. Le mode animations réduites désactive les mouvements tout en conservant les expressions statiques. L'enveloppe d'amplitude constitue une première interface préparatoire, pas une synchronisation phonétique/visème complète. Aucun fournisseur de synthèse vocale ni capture micro n'est encore raccordé.

## v0.2.0 — première synthèse locale

Le moteur utilise /usr/bin/say sur macOS et Windows PowerShell avec System.Speech sur Windows. Il sélectionne exclusivement les voix françaises effectivement exposées par le système, en ordre de nom, cinq profils et débits individuels. Si moins de cinq voix sont installées, les profils partagent les voix disponibles et le nombre réel est indiqué ; aucun remplacement anglais. Les textes de présentation sont fixes (pas encore de conversation). La synthèse est exécutée sur un worker avec fichier temporaire privé et délai borné. Aucun service cloud ajouté. La lecture PCM emprunte le périphérique existant ; l'enveloppe réelle calculée sur le buffer audio pilote la bouche. Arrêt lors du changement de MUSE, de la lecture du projet ou de la fermeture. Le réglage de débit concerne la prochaine intervention. La qualification physique, les cinq timbres réellement distincts et les visèmes restent à vérifier. Les tests CI signalent explicitement l'absence de voix françaises si le système n'en expose aucune.

## v0.2.1 — reconnaissance locale (première intégration)

Installer séparément whisper.cpp et un modèle GGML multilingue (par exemple ggml-base.bin). Choisir l'exécutable whisper-cli/whisper-cli.exe et le modèle dans la fenêtre Microphone. Aucun téléchargement automatique ni service distant ajouté. Seules les entrées audio activées dans les réglages de Liberty sont proposées ; le module ne reconfigure pas le périphérique. Écoute volontaire, 8 s maximum, permission OS, sortie de capture silencieuse, arrêt si transport/Step Sequencer/monitoring ou périphérique change. Les données vocales sont temporaires. Transcription française hors thread audio avec délai de 60 s ; annulation possible. L'utilisateur doit valider séparément une commande reconnue. Vocabulaire initial : sélectionner une MUSE, générer un groove, arrêter la préécoute MUSES. Aucun changement de projet automatique. Les modèles et binaires ne sont pas distribués avec cette version ; les tests CI couvrent la passerelle, pas l'inférence Whisper réelle ni les microphones physiques. Dépendances et licences de distribution à qualifier avant intégration commerciale.

## v0.2.2 — conversation locale

Démarrer séparément un llama-server avec un modèle conversationnel GGUF compatible français, par exemple : `llama-server -m /chemin/modele.gguf --host 127.0.0.1 --port 8080 -c 4096`. Le serveur reste local, sans outils ni services distants. La fenêtre Dialoguer accepte une question écrite ou une transcription Whisper confirmée. L'envoi explicite interroge uniquement l'API /v1/chat/completions sur 127.0.0.1:8080, via curl système sans proxy/redirection. Réponses courtes, huit échanges par MUSE conservés en RAM jusqu'à fermeture de Liberty, effaçables ; pas de sauvegarde sur disque de l'historique (les requêtes/réponses temporaires sont supprimées après traitement). Contexte en lecture seule : tempo, transport, présence de kit sur la piste sélectionnée, nombre de notes PULSE, style. Aucune action du modèle exécutée. Le texte réel de réponse est envoyé au moteur vocal existant ; lecture automatique si transport/monitoring/Step Sequencer arrêtés, sinon lecture manuelle. L'indicateur d'enveloppe PCM reste dans la fenêtre de conversation ; l'avatar principal n'est pas affiché pendant le dialogue. Modèle GGUF, serveur et curl système requis, pas de téléchargement automatique. Tests CI : historique, protocole JSON, garde-fous et géométrie native ; inférence et restitution vocale physique à qualifier.
