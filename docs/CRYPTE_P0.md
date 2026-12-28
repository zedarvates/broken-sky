# Crypte de l’aube · Une soirée sur Broken Sky

## Jouer à quatre

Ce parcours de développement demande quatre héros de comptes distincts dans le même West Field. Utiliser le serveur privé Zig avec le profil Broken Sky, la grille West Field, le stockage durable local, les modèles de métiers et les donjons privés activés. La passerelle et le client doivent être à la même révision. Pour le français, ajouter `-BSOdycerDawn -BSLanguage=fr` à la commande de développement avec `-BSOdycerWestField -BSOdycerWelcome`. L’ancienne démonstration `-BSOdycerCrypt` conserve son protocole séparé.

1. Ouvrir le groupe avec **P**, inviter avec **U** et accepter avec **Y**. À quatre, chacun appuie sur **K**. La fenêtre de rassemblement dure une minute. Les quinze minutes commencent à la quatrième entrée.
2. **Flèches** pour se placer, **Espace** pour frapper. Les deux sentinelles du vestibule gardent la porte. Après leur mort, **E** fait passer le groupe au sanctuaire.
3. À 70 % de vie, le Gardien invoque deux renforts et devient invulnérable. Deux joueurs se placent de part et d’autre de la salle près des braseros. Ils maintiennent **E** ensemble cinq secondes. Les autres éliminent les renforts. Les dégâts interrompent la canalisation. Le Gardien accélère ses attaques à 30 % de vie.
4. Maintenir **R** quatre secondes à moins de deux mètres d’un allié à terre. Un déplacement, un coup reçu ou le relâchement de la touche interrompt l’action. L’allié revient avec 30 % de vie et trois secondes de protection. Attaquer met fin à cette protection.
5. Après une défaite collective dans le sanctuaire, le groupe revient à la porte ouverte. Les tentatives restent illimitées jusqu’à la fin du temps initial. À expiration, retour au monde.
6. La victoire ouvre cinq minutes distinctes. **E** récupère le coffre personnel. **K** demande l’attribution et la sortie. Un joueur ayant contribué au combat final par une frappe, une réanimation ou un brasero reçoit une lame ou des gantelets du catalogue des métiers, cinq unités monétaires et vingt XP hors plafond ou verrouillage. Une mort individuelle n’annule pas sa participation. Si le sac est plein à la sortie, libérer une place puis ouvrir le groupe avec **P** et appuyer sur **J**, même en solo.

## Frontière d’autorité

La passerelle relaie `/uo/crypt` au GameServer par TLS, opcode 40, variante D7, réponse 44. L’ancien transport E6 reste disponible pour les anciennes requêtes sans champ `copy`. D7 attend une séquence croissante liée à l’admission et un identifiant opaque de partie, zéro à l’entrée et lors d’une récupération hors instance. Le client ne transmet ni dégâts, ni temps, ni montants. La position extérieure reste celle du portail. L’instance tactique utilise les portails privés natifs et les modèles existants dans Unreal. Elle ne modifie pas le niveau extérieur.

Le serveur conserve les quatre identités compte/personnage. Le suivi du combat utilise l’identité authentifiée même pendant une sauvegarde automatique. Seul un versement validé par la sauvegarde peut créditer le sac. Une nouvelle connexion juste après une attaque peut rester bloquée par la présence en combat du royaume (60 secondes par défaut). Un retour par **K** dans le même groupe cherche l’instance active. Le journal de victoire enregistre les droits des participants dans une seule transaction locale. Chaque versement associe le même identifiant d’opération au reçu d’inventaire et à la sauvegarde du sac, du solde et de la progression. Après interruption, les droits en attente sont relus à une nouvelle entrée sur le même royaume. Un sac plein doit être libéré pour recevoir l’objet.

Le P0 utilise le partage personnel. Les jets collectifs, les variantes administratives, les titres de la démonstration E6, la reprise du combat après redémarrage du processus et les fonctions P1 à P3 ne sont pas inclus. Le serveur ne charge pas les étages arbitraires du catalogue. Les fenêtres d’action sont évaluées à la réception des intentions.

## Contrôles privés

- `zig test src/networking/handlers/sky_dawn_run.zig` depuis le serveur privé. Pour le contrôle croisé, compiler `server/odycer/test_dawn_wire.zig` en lui donnant le module `dawn` pointant sur `sky_dawn_run.zig`. Définir `DAWN_PROBE` sur cet exécutable et lancer `python -B -m unittest server.odycer.test_dawn server.odycer.test_crypt` depuis le projet. Le banc utilise une horloge et des reçus de test.
- `server/accounts/tests/dawn_four.py` attend quatre admissions jetables du banc HTTP et TLS. Il vérifie les inventaires, soldes et XP après les demandes répétées. Ne jamais utiliser de héros réels.
- Pour la sonde Unreal, ajouter `-BSOdycerCryptProbe -BSOdycerHonorProbe=N -unattended`, avec N de 0 à 3. Examiner les captures du groupe, du vestibule, du Gardien, du coffre et du retour. Exiger quatre lignes finales `SkyDawn complete`.

## Consigne d’intégration réutilisable

> Lire AGENTS.md, docs/ODYCER_FULL_AUTHORITY.md et docs/CRYPTE_P0.md. Vérifier la révision du serveur Zig et des modèles d’équipement. Sur un royaume jetable, réunir quatre comptes distincts, provoquer une défaite au bouclier, relever un allié, interrompre une réponse du coffre puis de la sortie et vérifier les quatre soldes après reconnexion. Comparer les captures Unreal à la référence de la Crypte. Documenter séparément les résultats de simulation, TLS, Unreal et LAN. Ne rien publier.
