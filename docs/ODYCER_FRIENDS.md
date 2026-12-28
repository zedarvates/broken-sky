# West Field · Amis du compte

## Retrouver un ami

Dans West Field, **O** ouvre la fenêtre des amis. Sélectionnez **Ajouter aux amis** en face du héros connecté. L’autre joueur reçoit un avis, ouvre **O** et choisit **Accepter** ou **Refuser**. Une amitié acceptée suit les deux comptes. Un changement de personnage actualise le nom affiché. Hors ligne, la liste conserve le nom connu lors de l’ajout. La fenêtre indique « West Field » pour les héros présents dans cette zone publique. Elle ne localise personne dans les instances.

**Rejoindre** envoie une demande de visite indépendante du groupe. Seul l’ami sollicité peut autoriser le déplacement. Une demande dure 60 secondes et ne survit ni au remplacement d’une session ni au redémarrage du serveur. O ou Échap ferme la fenêtre sans accepter une demande. L’avis de demande en attente se rafraîchit toutes les huit secondes quand les commandes sont libres.

Le voyageur arrive à un mètre de l’hôte si le terrain le permet. Les deux héros doivent être présents, vivants, hors combat et hors procédure de déconnexion sécurisée. Refus, expiration, destination bloquée ou échec de stockage ne consomment aucun délai. L’hôte ne paie rien.

## Administration

Dans **F1 → Multijoueur → Général ou Monde ouvert → Amis**, « Délai de visite (min) » vaut **30** par défaut. La règle `friend_visit_min` accepte 0 à 1 440 minutes. Zéro désactive le délai pour les prochaines visites. Une échéance déjà acquise reste celle enregistrée lors du voyage. Les autres variantes de politique sociale, guildes et commerce ne font pas partie de cette phase.

## Contrat et stockage

- La passerelle authentifiée relaie `/uo/friends` par TLS, opcode 512, version 1, sélecteur 4, nonce de présence, puis `peek`, `poll` ou un verbe et un identifiant opaque à usage unique. Les verbes sont `add`, `visit`, `accept` et `decline`. L’identifiant 64 bits est une chaîne au passage HTTP. Aucune coordonnée, identité de compte, heure, destination ou décision de combat n’est reçue du client.
- Zig réutilise la sélection authentifiée, la visibilité du monde, le combat et les présences de la soirée. Il associe chaque demande aux deux comptes, héros, acteurs, époques de sélection et nonces. Deux sélections simultanées d’un même compte sont écartées. Seule la grille West Field autorisée est admise. Deux pas contigus de 50 cm à partir de la position de l’hôte sont vérifiés par le même contrôle que la marche.
- La visite prépare une sauvegarde complète du personnage avec sa destination. Une seule transaction SQLite du royaume enregistre la sauvegarde dans `postgres_outbox`, la révision du personnage et le délai du compte dans `local_key_value`. Si le carnet d’amis ou la révision a changé entre-temps, la visite échoue sans débit. Le déplacement devient visible après validation de cette transaction.
- En cas de panne avant la validation, aucun délai ni déplacement ne subsiste. Après validation, la reprise utilise la même base SQLite durable et son journal WAL. La sauvegarde en attente contient déjà la destination, même si la réplication vers PostgreSQL ou la réponse au joueur a été interrompue. Cette garantie suppose de conserver la base de reprise du royaume.
- Les limites techniques de ce pilote sont 64 sessions du monde, 64 contacts par compte et 128 demandes simultanées. La recherche hors ligne, la suppression d’amis et la synchronisation entre royaumes ne sont pas incluses.

## Recette à deux

1. Sur deux comptes de test sans groupe, ouvrir O et contrôler les noms. Refuser une première demande. En laisser expirer une seconde. Vérifier qu’aucune amitié n’est créée.
2. Accepter une nouvelle demande. Changer de héros sur A et vérifier sur B le nouveau nom et la zone. Vérifier qu’une invitation de groupe en cours reste indépendante.
3. Demander une visite de A vers B, puis engager le combat côté B avant l’acceptation. Contrôler que la position et le délai de A sont inchangés. Répéter côté A.
4. Sortir du combat, obtenir un nouvel accord et vérifier les deux positions confirmées par le serveur. Vérifier le délai de A et l’absence de débit sur B. Reconnecter A avec son autre héros, puis redémarrer le banc privé et relire le délai et l’amitié.
5. Pour la revue visuelle, conserver les deux vues avant/après à caméra et résolution identiques. Inclure l’avis, la liste, la demande de visite, le refus et le délai. Aucune capture automatique ni validation visuelle n’est revendiquée ici.

Tests locaux du transport depuis la racine du jeu, avec `server` et `server/accounts` dans PYTHONPATH, via `python -B -m unittest discover -s server/accounts/tests -p test_odycer_friends.py`. Côté serveur privé, `zig test src/networking/handlers/broken_sky_friend_store.zig -j1 -fllvm` utilise des identités et des fichiers temporaires de test. Ces essais ne couvrent pas deux clients graphiques ou le transport TLS complet.

### Essai de panne du serveur

Le test Zig autonome `src/data/friend_visit_crash_test.zig` utilise une base jetable et des positions synthétiques. Il ferme brutalement un processus enfant après l’écriture de la sauvegarde, après celle du délai, puis dès la validation du journal WAL. À chaque réouverture, contrôler ensemble le délai, la sauvegarde en attente et la révision du voyageur. L’hôte doit conserver son solde de visites. La recette complète nécessite aussi une reconnexion à deux après rattrapage PostgreSQL.

## Proposition d’intégration ultérieure

> Examiner la gestion native des amis et du blocage d’Ultimate Odycer avant d’étendre West Field aux joueurs hors zone. Identifier la source d’autorité commune par compte, conserver la confidentialité des instances, réutiliser les règles de présence et tester à deux la révocation d’une demande encore ouverte. Ne pas ouvrir les anciens opcodes ni publier sans recette privée.
