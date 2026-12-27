# F1 · Administration · Game rules

Le [catalogue](F1_RULES_CATALOG.md) détaille les 203 paramètres, avec leur moteur d’exécution. L’interface conserve la langue anglaise du panneau existant.

## Serveur Unreal et partie locale

Dans F1, ouvrir **Game rules** puis choisir une des treize catégories. Les commandes grisées indiquent les fonctions sans effet disponible. **Star** ajoute un réglage aux favoris du panneau pour la session. **Search** accepte un libellé ou une clé JSON. Les points de la courbe utilisent les boutons ±1, ±10 et ±100.

**Review** montre les changements. **Apply** envoie toute la proposition. **Cancel** l’abandonne. **Restore** restaure la catégorie et **Profiles → Reset all** réinitialise tout le brouillon. Une modification concurrente impose de repartir des valeurs courantes. Les profils ajustent les taux d’XP, de butin et de dégâts ennemis. Le profil PvP rates ne déclenche aucun combat entre joueurs.

Le serveur valide l’autorisation, les bornes, la version du catalogue et les valeurs non modifiables. La configuration se trouve sous `Saved/Config/rules-<identifiant>.json` sur l’hôte. Le jeu local automatisé ignore cette persistance. Le journal Unreal contient les changements RuleChange et l’audit d’administration du royaume. Les favoris sont temporaires. Import et export utilisent `Saved/Config/realm_rules.exchange.json` sur le poste de l’administrateur. Une exportation remplace la précédente. Importer ouvre un brouillon à vérifier.

- Le plafond empêche de progresser au-delà du niveau choisi, sans rétrograder les héros existants. Le verrou bloque les nouveaux gains. Le coût du prochain niveau est évalué au prochain gain. Les 24 paliers couvrent les niveaux 1 à 25. Le partage d’XP concerne les combats en groupe.
- Le repos fonctionne sur le serveur Unreal dédié avec des personnages identifiés. Activer le repos et l’accumulation hors connexion. Le départ normal enregistre le solde sur l’hôte. La prochaine connexion le consomme une seule fois. La réserve est calculée selon le coût du prochain niveau au premier gain admissible. À 5 % par heure et 200 % de taux, deux heures sur un palier de 1 000 XP donnent jusqu’à 100 XP supplémentaires. Une interruption brutale peut perdre le solde. **Towns and inns** ajoute le temps passé vivant dans les 12 m d’un point sûr répertorié. **Show reserve on HUD** affiche la réserve dans l’infobulle d’XP du propriétaire. Pour la guilde qui contrôle Grounded Rock, rest_house double le temps de repos à l’auberge The Sixth Chair si le repos en ville est actif. Il n’existe pas de maison individuelle.
- Les taxes portent sur chaque unité achetée ou vendue. Les frais sont arrondis au supérieur et une vente sans produit net est refusée. Le multiplicateur de butin conserve les objets garantis.
- **World bosses** propose de promouvoir Cragback à Grounded Rock lors de son apparition. Le seuil compte les personnages à 100 m. En dessous du minimum, le monstre ordinaire reste accessible. La mise à l’échelle ajoute 10 % de vie par joueur supplémentaire, au maximum 400 % supplémentaires. Le délai aléatoire varie de ±10 %. Le calendrier aligne le retour sur un multiple UTC du délai et prime sur le tirage aléatoire. Les phases à 66 % et 33 % de vie multiplient les dégâts par 1,25 puis 1,5. La rage double les dégâts au terme du délai (0 désactive). Le classement annonce les trois meilleures contributions. Les soins et les dégâts encaissés sont optionnels. Le butin personnel tient compte de la contribution minimale au sein du groupe admissible.
- **Loot** propose la rotation (0), le propriétaire présent (1) ou un tirage individuel (2). La protection contre la malchance garantit le vingtième tirage admissible après 19 échecs. L’anti-farming limite les tirages à dix éliminations consécutives de la même espèce en 60 secondes. Les deux compteurs sont temporaires. Le plafond quotidien compte les tirages par personnage et revient à zéro à minuit UTC. Le verrou de boss utilise des heures. Ces deux plafonds sont désactivés à zéro et conservés sur l’hôte pour les personnages identifiés. Ils limitent les pièces et les objets aléatoires, préservent les objets garantis et ne retirent aucune XP.
- Les variantes exigent une probabilité de promotion positive. Les réglages de rang sont appliqués aux créatures correspondantes. Les groupes peuvent calculer le partage d’XP selon le plus haut niveau présent et favoriser les retardataires.
- **Economy** applique la taxe des échanges à chaque montant reçu. Un changement de taux impose une nouvelle confirmation. Les frais de dépôt sont perçus à la création de l’annonce et le taux de vente est fixé à ce moment. Le rachat à 50 % conserve les prix personnalisés. Le plafond du portefeuille ne confisque pas un solde existant. Les limites de groupe et de guilde s’appliquent aux admissions. Zéro joueur maximum signifie aucune limite ajoutée.
- Les options de la section JSON `modifiers` sont inactives par défaut. **Scheduled level cap** limite la progression au niveau 20 entre 18 h et 22 h UTC. **Zone level limits** limite la progression au niveau 10 dans un rayon de 300 m autour de la place de Dawnglade. Le minimum des plafonds actifs prévaut. **Regional overrides** y applique 125 % d’XP. **Temporary rewards** multiplie l’XP et les chances de butin aléatoire par 1,5. **Timed overrides** restreint ce bonus à la plage UTC. Le serveur réévalue la plage toutes les cinq secondes. Les valeurs sont modifiables dans le modèle avant le démarrage.
- La météo nécessite le cycle actif. Une durée de zéro fige l’heure. Les rayons de détection et de poursuite prennent effet aux prochaines apparitions. L’endurance illimitée concerne le galop.

### Règles supplémentaires

- Le vol se pilote au planeur ouvert. Reculer fait monter jusqu’à 40 m au-dessus du point d’ouverture. Avancer permet de redescendre. Le repère de boss indique le site de Grounded Rock, même en l’absence du boss.
- Le coût de voyage à 100 % est de dix pièces. Le placement raté est remboursé. Les taux de vendeur du modèle se cumulent avec les majorations régionales et de faction dans la limite de 100 %. À 100 % d’usure, l’entretien est dû après dix morts. Une réparation à 100 % coûte une pièce par objet équipé. Le paiement peut être reporté.
- Le ramassage automatique prend le premier choix de récompense de quête. La liaison au ramassage ou à l’équipement est contrôlée par personnage et modèle d’objet durant la session. Deux objets du même modèle ne sont pas distingués.
- Le mage en ligne dispose de 100 points de mana. Un sort accepté au-delà du premier emplacement coûte 20 points. À 100 %, la récupération vaut dix points par seconde. Le verrou personnel se commande avec `BSLockXP 1`. Au plafond, le mode 0 abandonne le surplus, 1 conserve au plus un palier moins un point et 2 échange 100 XP contre une pièce.
- Pour le JcJ volontaire, les deux joueurs utilisent `BSPvP 1` puis le premier emplacement d’attaque. Avec perte de butin, chacun doit accepter avec `BSPvP 2`. Le transfert concerne un objet commun vendable et reste désactivé sur les royaumes à comptes persistants. La création payante de guilde ne dispose pas de transaction atomique en cas de déconnexion pendant la demande.
- Une guilde seule dans les 35 m autour de Grounded Rock peut capturer le site en 60 secondes. Le siège utilise la plage UTC configurée. Dans `guild_relations`, une entrée `{"first":"A","second":"B","war":true}` déclare une guerre et false déclare une alliance. La liste initiale est vide. La taxe de guilde porte sur les pièces gagnées au combat, celle du territoire sur le reste. Le fonds territorial, le contrôle du site et l’usure sont temporaires.

## Ultimate Odycer

Le client UO de développement utilise sa propre fenêtre **F1** dans West Field, après confirmation du serveur. L’inspecteur par défaut passe sur **F2**. La fenêtre présente les 74 réglages reconnus par le profil Zig. Entrée ou les boutons + et − soumettent immédiatement une valeur. Une modification concurrente nécessite une réouverture. Ce chemin ne dispose pas des profils, des favoris ni de l’édition par lot de la fenêtre Unreal.

L’opération /uo/rules passe par la session existante. Le serveur dédié vérifie le rôle admin, le compte du personnage, le monde, le nonce et les valeurs précédentes. Les autres paramètres doivent rester inchangés. Le serveur charge `templates/broken_sky/rules.json` à partir de la racine du gestionnaire de templates puis enregistre `broken_sky_rules.override.json` dans cette racine. Utiliser une racine distincte par royaume.

L’or concerne la quête d’accueil. Les prix concernent le marchand Alder. Le déplacement respecte le plafond de vitesse du serveur. Les paramètres élites concernent les futures apparitions natives de Cragback, Foreman Brugga et du démon. West Field n’a pas encore d’élite active. Le plafond de portefeuille Zig concerne la revente chez Alder.

- **Rested XP** exige les deux interrupteurs de repos et de déconnexion. La réserve est liée au compte et au personnage. Le serveur la consomme à l’admission et la débite pour chaque bénéficiaire du combat et pour la quête d’accueil validée. Un refus de sauvegarde de quête préserve la réserve. Le temps en ville et l’infobulle Unreal ne sont pas disponibles sur ce profil.
- **World bosses** promeut le troisième Driftstone visible de West Field, à pleine vie, hors instance privée et au quorum. Les points de vie et l’XP sont ajustés sur la créature existante. Le coefficient de dégâts règle son attaque supplémentaire toutes les six secondes en combat, avec une cible visible à 12 m au plus. Le délai limite la prochaine promotion. Les phases et classements Unreal restent propres au serveur Unreal.
- **Professions** ajuste la récolte, la repousse des sites, le rendement, les gains de rang et le plafond de 75. Une récolte exceptionnelle double la quantité si elle tient dans la pile. La limite de spécialisations vise les deux métiers de transformation. Un échec conserve les matériaux et consomme le délai de l’outil. Le client le signale comme une recharge. Le repos des métiers consomme la réserve partagée lors des récoltes et fabrications validées. À 100 %, l’outil impose 30 secondes d’entretien après 100 réussites. Le panneau local utilise les règles Unreal.
- **Caldeira** contrôle le niveau, l’équipement, le groupe de deux à cinq, la difficulté, les entrées et leur remise à zéro UTC. Le mode raid exige un groupe complet. Si la limite de défaites est active, chaque défaite tactique ajoute cinq secondes de pénalité et le dépassement met fin à la tentative. Après trois secondes, la reprise a lieu sur place ou à l’entrée selon `combat_revive`. Le personnage extérieur ne meurt pas.
- `active` autorise l’édition Unreal et `uo_active` autorise la proposition Odycer sous réserve du contrôle Zig. Les anciennes sauvegardes de règles sont migrées lors de la lecture des valeurs marquées `legacy_default`. Aucune réécriture préalable des sauvegardes n’est nécessaire.

Pour produire un nouveau dossier de test, utiliser `python game/Tools/export_realm.py --output <nouveau-dossier>`. Cet outil appelle le catalogue Odycer existant et ajoute le modèle de règles. Le modèle d’origine du jeu est `game/Content/BrokenSky/Data/realm_rules.json`. Les fichiers d’une installation en service restent inchangés.

## Vérification

Exécuter les contrôles avec BS_UO_ROOT pointant vers zig-server-v2.

    python game/Tools/test_realm_rules.py -v
    pwsh -File game/Tools/build.ps1
    pwsh -File game/Tools/Online/run_online.ps1 -Test rules_duo -Headless -NoCrowd -Map /Game/BrokenSky/Maps/L_Dev
    pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt
    pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/admin_navigation.txt
    pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/admin_rules.txt

Dans rules_duo, attendre la même révision sur les trois processus, le refus de la révision périmée, le voyage à 50 %, les deux commandes de mouvement désactivées, le sprint actif et le palier à 137 XP. La sonde de test utilise le catalogue sans écrire les règles sur disque.

Dans admin_rules, vérifier huit assertions avant le total, les six captures et la fin du scénario. Comparer les captures avec la référence du panneau. Tester sur deux clients privés le refus sans rôle, les changements concurrents, la courbe, le repos, les prix, la reconnexion, le redémarrage et la conservation des niveaux. Exécuter également un test TLS réel du profil Zig.

## Demande d’intégration complémentaire à copier

Lire AGENTS.md, docs/ODYCER_FULL_AUTHORITY.md et docs/F1_RULES_CATALOG.md. Étudier les fonctions propres à chaque moteur avant de les porter, notamment les phases de boss côté Zig et la persistance du territoire côté Unreal. Vérifier la reconnexion avec réserve et la promotion de Driftstone sur le binaire Zig final. Tester sur deux clients privés les refus, les prix, le redémarrage et les gains simultanés. Conserver les fonctions sans effet désactivées. Ne rien publier.
