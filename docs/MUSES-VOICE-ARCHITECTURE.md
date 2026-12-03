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
