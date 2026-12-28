# Métiers — atelier local, première version

Dans le client Unreal, ouvrir Échap → Guide d’aventure → Métiers. Le guide ouvre la fenêtre d’entraînement au lieu de la liste de compétences de classe. L’ancien onglet de l’Atlas reste accessible séparément. F1 → Addons → Professions permet d’activer chaque fiche, de choisir la recette initiale (1 à 4) et d’afficher le stock (0 ou 1) au prochain lancement. Les huit fiches sont actives par défaut. Le réglage F1 se trouve dans le client autonome. Le client accepte les catalogues de 5, 9 ou 13 paquets. Les paramètres F1 ne donnent aucun droit sur le serveur.

## Bois et pêche · entraînement et West Field

Dans le client de développement autonome, ouvrez **F1 → Addons → Métiers → Entraînement** pour configurer séparément le bûcheronnage, la menuiserie, la pêche et la cuisine. Les changements prennent effet au prochain lancement. Dans **Échap → Guide d’aventure → Métiers**, choisissez **Bois et pêche** en bas de la fenêtre. La colonne de gauche regroupe les récoltes passives. Chaque atelier de droite ouvre sa propre fenêtre. Les icônes de hache, de canne et de plat sont provisoires.

La limite par défaut de deux spécialisations s’applique à l’ensemble des quatre ateliers. Pour essayer les deux nouveaux ateliers ensemble, commencez dans un monde d’entraînement neuf et utilisez-les avant la forge et l’alchimie. La récolte ne prend aucune place de spécialisation. Aucun poste dans le monde ni équipement préalable ne sont nécessaires.

| Récolte | Rang 1 | Rang 2 | Rang 4 | Rang 6 |
|---|---|---|---|---|
| Bûcheronnage, 4 s | 3 pins des brumes | 2 saules des rives | 2 frênes blancs | 1 if des cimes |
| Pêche, 5 s | 3 goujons | 2 perches argentées | 2 truites de brume | 1 saumon des cimes |

| Atelier | Rang | Production | Coût |
|---|---:|---|---|
| Menuiserie | 1 | Planche de pin | 2 pins |
| Menuiserie | 2 | Vivier en saule | 1 planche et 1 saule |
| Menuiserie | 3 | Canne en frêne | 1 saule et 1 frêne |
| Menuiserie | 5 | Arc des cimes | 1 planche, 2 frênes et 1 if |
| Cuisine | 1 | Fumet de goujon | 2 goujons |
| Cuisine | 2 | Perche pochée | 1 fumet et 1 perche |
| Cuisine | 3 | Soupe de truite | 1 fumet et 1 truite |
| Cuisine | 5 | Marmite des cimes | 1 fumet, 1 truite et 1 saumon |

**Premier essai.** Coupez du pin, puis du saule et de nouveau du pin dès sa repousse. Au rang 4, coupez du frêne. Façonnez une planche, puis un vivier et une canne. Garder la canne en stock réduit la pêche de **5 à 3 secondes**. Le vivier et l’arc sont des objets d’exercice sans effet en combat.

Pêchez un lot de goujons et un lot de perches. Cuisinez un fumet, puis une perche pochée. Sélectionnez **Manger une portion**. Une perche, une soupe ou une marmite ajoute une unité aux **1, 2 ou 3** prochaines récoltes réussies, tous métiers de récolte confondus. Les charges ne se cumulent pas. Une annulation, un échec ou une pile sans place pour le bonus conserve la charge.

Le catalogue [professions_practice.json](../game/Content/BrokenSky/Data/professions_practice.json) emploie des indices internes de 0 à 15. Le client et Zig ajoutent 16 aux indices des ingrédients de ce second livre. Aucun stock, rang, plat ou bonus local ne passe dans le sac réseau ou une sauvegarde. Changer de monde réinitialise l’exercice. Chaque paquet de réglages peut être désactivé seul. Sans la récolte associée, un atelier ne peut pas se réapprovisionner.

### Contrôles de l’extension

Avec un profil de test vide et sans surcharge d’environnement, exécuter `python -B -m unittest discover -s server/plugins`, puis le scénario `Tools/Tests/addons_professions.txt` sur L_Dev en 1280 × 720, échelle Windows 100 %, interface anglaise. Comparer les deux pages F1, le répertoire, les barres de coupe et de pêche, la canne et le dernier plat. Vérifier après relance du profil isolé que la cuisine sélectionne la deuxième recette, que la menuiserie masque le stock et que la première recette du bûcheronnage est restée sélectionnée après annulation. Ne jamais utiliser un profil réel.

### West Field · bois et pêche en ligne

Dans **K → Bois et pêche**, le bûcheronnage et la pêche sont des passifs. Leurs sites se trouvent à l’ouest de Hegga. Les souches signalent les coupes, les seaux les postes de pêche. Approchez à 3 m et utilisez **F** ou **Maj + J**. Les deux ateliers sont distincts et utilisent le sac du personnage. Sélectionnez un plat en cuisine pour le manger. Le vivier et l’arc sont des produits de menuiserie sans statistiques d’équipement.

| Rang | Coupe | X / Z (m) | Pêche | X / Z (m) |
|---|---|---|---|---|
| 1 | Pin | −3 / −3 | Goujon | −3 / 3 |
| 2 | Saule | −6 / −6 | Perche | −6 / 6 |
| 4 | Frêne | −10 / −6 | Truite | −10 / 6 |
| 6 | If | −14 / −10 | Saumon | −14 / 10 |

La passerelle accepte `edition=2` sur `/uo/professions`. Sans édition explicite, les 16 recettes historiques restent les seules acceptées. L’édition 2 présente 8 rangs, 32 quantités et le nombre de charges du repas. Le serveur traite chaque mutation une seule fois. La passerelle lit l’autre page sous le verrou de session et rejette deux révisions différentes. Les trames TLS gardent les tailles de 14 et 39 octets et le même numéro de séquence.

| Octet de recette | Intention |
|---|---|
| 0–15, 16–31, 32–47 | Livre initial, action, début ou annulation |
| 64–79, 80–95, 96–111 | Second livre, mêmes trois opérations sur l’indice interne |
| 112–114 | Manger une perche, une soupe ou une marmite |
| 254, 255 | Lire le second livre ou le premier |

Seules les récoltes acceptent les phases de début et d’annulation. Le bit de poids fort de chacun des deux premiers rangs de la seconde page code les bits 0 et 1 des charges. La durée est fixée au départ par le serveur d’après le sac. La consommation débite une portion dans la transaction du sac sans gain de rang. Seule une récolte réussie avec une place pour le bonus débite une charge. Le journal natif version 2 accepte la version 1, y compris les transactions en attente. Conserver une sauvegarde avant migration.

> Pour reproduire le contrôle, compiler les trois composants ensemble. Dans un royaume West Field isolé, charger les 32 modèles bs_job_*.json et les deux catalogues Zig. Activer BS_PROFESSIONS_DIR sur un dossier vierge. Vérifier la concurrence sur le pin puis lancer deux clients Unreal avec des profils neufs. Comparer les stocks, les charges et les rangs après redémarrage du serveur privé. Préserver les données de production. Les systèmes génériques de postes de fabrication et de récolte multizone restent indépendants.

### Essai multijoueur du 28 décembre 2026

Deux clients Unreal 5.9 hors écran ont joué simultanément sur un serveur Zig privé avec deux personnages neufs. Chaque client voyait l’autre. Une sonde C++ privée a piloté les déplacements et les boutons Slate. Les ateliers ont utilisé la passerelle du jeu et les deux connexions au monde ont utilisé TLS. Les données de départ provenaient des sacs natifs.

| Personnage | Rangs obtenus | Résultat observé |
|---|---|---|
| A | Bûcheronnage 8, menuiserie 7, pêche 2 | Vivier, canne et arc en sac. La pêche prend 3 s avec la canne. |
| B | Pêche 9, cuisine 7 | Pêche en 5 s. Marmite consommée, quatre goujons obtenus à la prise suivante, deux charges restantes. |

Les 29 actions validées comprennent 16 récoltes, 12 fabrications et un repas. Le second joueur a trouvé le poste de pêche épuisé après le passage du premier, puis a pu pêcher après la repousse. La concurrence sur le pin a été testée séparément via la passerelle. Le serveur a refusé la fin anticipée et l’annulation par un tiers, puis accepté la reprise après annulation par le propriétaire.

Les deux sacs, positions, stocks, rangs et charges ont été relevés avant la sortie des clients puis retrouvés après redémarrage du serveur de jeu et reconnexion par la passerelle. La réouverture immédiate du même personnage sur le même processus reste à vérifier. Le banc redémarre le monde privé entre le test du pin et le parcours Unreal. Les deux clients ont signalé un délai HTTP de 20 s sur la liste des héros pendant le chargement, malgré leur entrée réussie. Les souches et seaux servent de repères provisoires. Le HUD du profil de test est partiellement en anglais. La saisie physique et le déploiement ne sont pas couverts.

## Sac du serveur et HUD provisoire

Dans West Field, **I** ouvre le sac et **C** la fiche du personnage. Le clic droit permet d’utiliser un objet ou de retirer une pièce portée. Le serveur confirme chaque modification de l’inventaire. Voir la [fiche d’équipement](ODYCER_GEAR.md).

## Récolte chronométrée

Avec **Maj + J**, choisissez Miner (4 s) ou Cueillir (3 s). La barre indique le temps restant après confirmation du serveur. Interrompre, Échap ou la fermeture de la fiche annule l’action en cours. Une tentative terminée peut échouer (10 %), rapporter la récolte normale (75 %) ou offrir aussi un bonus (15 %). En cas d’échec, aucun butin ni progression, le site reste disponible. Le bonus ajoute une unité du palier suivant, ou de la même ressource pour l’argent et la rose des cimes. Si le bonus ne tient pas dans le sac, la récolte de base reste acquise. Le réglage de rendement exceptionnel du royaume reste indépendant.

Le serveur réserve un seul site par personnage. La réservation expire cinq secondes après l’échéance. Le client envoie start, finish ou cancel sur /uo/professions avec la même séquence et la même révision. Pour une ressource d’identifiant i, le codec transmet i + 16, i ou i + 32 dans la trame 0xe6. Le serveur vérifie la portée et la visibilité au début et à la fin. Un paquet de fin isolé ne produit rien. Les fabrications et la lecture 255 restent inchangées. Mettre à jour ensemble client, passerelle et serveur.

## Parcours d’essai

En mode Odycer West Field, les minerais et les plantes sont disposés en deux rangées près du départ. Le HUD indique le nom et la distance. Approchez à 3 m et appuyez sur **Maj + J** pour sélectionner la ressource la plus proche. Cliquez sur Miner ou Cueillir. K ouvre Compétences et métiers. Le minage et l’herboristerie y figurent parmi les passifs et progressent en récoltant. La forge et l’alchimie ouvrent chacune un atelier distinct. Sélectionnez une recette à gauche, puis vérifiez les quantités du sac à droite avant de forger ou de préparer. Les huit métiers utilisent le sac du personnage, visible avec I. Le serveur vérifie la position et la ligne de vue, puis bloque le site 20 secondes pour tous les joueurs. Le décor reste visible pendant ce délai. Les rangs 1, 2, 4 et 6 débloquent les ressources successives. Forge et Alchimie restent disponibles dans la fenêtre sans poste physique.

Le rang de chaque métier commence à 1. Une action réussie rapporte un rang, jusqu’à 75. Chaque produit est limité à 99 unités. L’outil est fourni. Le délai par métier est de quatre secondes à la récolte et deux à la fabrication. La liste montre les composants possédés et nécessaires. Les onglets de récolte restent nécessaires pour approvisionner un atelier vide.

| Métier | Rang 1 | Rang 2 | Rang 4 | Rang 6 |
|---|---|---|---|---|
| Minage | 3 cuivres | 2 étains | 2 fers | 1 argent |
| Herboristerie | 3 feuilles de brume | 2 sauges bleues | 2 orties de lune | 1 rose des cimes |

| Atelier | Rang | Production | Coût |
|---|---:|---|---|
| Forge | 1 | Lingot de cuivre | 2 cuivres |
| Forge | 2 | 2 bronzes | 1 lingot + 1 étain |
| Forge | 3 | Lame de bronze | 2 bronzes + 1 fer |
| Forge | 5 | Gantelets argentés | 2 bronzes + 2 fers + 1 argent |
| Alchimie | 1 | Distillat | 2 feuilles |
| Alchimie | 2 | Baume de sauge | 1 distillat + 1 sauge |
| Alchimie | 3 | Élixir lunaire | 1 distillat + 1 sauge + 1 ortie |
| Alchimie | 5 | Fiole des cimes | 2 distillats + 1 ortie + 1 rose |

La recette est indexée par sa position dans game/Content/BrokenSky/Data/professions.json. Le serveur lit sa propre version embarquée de professions.json à côté de broken_sky_professions.zig. Conserver les deux catalogues identiques. Les numéros 0 à 15 désignent les produits du tableau par métier, dans l’ordre Minage, Forge, Herboristerie, Alchimie.

## État de l’intégration

Le stock local est attaché au monde Unreal et disparaît au changement de monde. Par défaut, Zig conserve le stock de 4096 personnages au maximum en mémoire. Pour activer la persistance, définir BS_PROFESSIONS_DIR au démarrage du serveur sur un dossier absolu existant, privé et réservé à un seul processus et un seul monde. Chaque personnage a son fichier JSON. Le serveur lit l’état sous verrou et remplace le fichier atomiquement avant la réponse. Un dossier incorrect ou une sauvegarde illisible bloque l’opération. Les tests emploient uniquement des dossiers jetables. Aucun transfert depuis le mode entraînement. Le gestionnaire en ligne appelle live, qui recompte les piles non équipées du sac par identifiant stable. Le journal native-<personnage>.json conserve la progression et le reçu en cours. Les quantités sont relues dans le sac à chaque demande. Les fichiers workshop-*.json du prototype restent indépendants. Les sauvegardes Unreal restent indépendantes. Les matières premières et le distillat restent des matériaux. La lame et les gantelets sont des pièces individuelles. Les trois préparations terminées sont consommables. Les anciens objets créés comme matériaux ne sont pas convertis automatiquement. Les outils sont fournis. Le mode local du Guide conserve ses actions d’entraînement et son stock temporaire. La fenêtre est en français.

Maj + J cible la ressource la plus proche ou ouvre le répertoire en l’absence de ressource. K ouvre le répertoire. Échap, K ou Maj + J ferme la fenêtre. La route est enregistrée par la passerelle du service de comptes dans server/accounts/accounts/odycer_market.py, avec son verrou par session et son contrôle d’expiration. Le serveur traite le paquet dans broken_sky.zig via broken_sky_professions.serve. La passerelle utilise la session existante. POST /uo/professions envoie sequence, recipe (255 pour consultation) et revision. Le paquet 50 de 14 octets contient e6, nonce u32, séquence u32, recette u8, révision u32 en ordre réseau. La réponse 51 de chaque page renvoie la requête, le résultat u8, la révision u32, quatre rangs et seize quantités u8. La révision évite la double dépense dans un même processus. Le serveur vérifie la sélection du personnage, le monde, le nonce et la vie avant appel du module. Le serveur calcule les coûts, le délai et la production. Le client ne réessaie pas automatiquement une mutation.

## Équiper et consommer en West Field

Ouvrir I, sélectionner la ligne avec les flèches et appuyer sur Entrée. Retirer d’abord la pièce portée si son emplacement est occupé. La lame de bronze va en main principale (dégâts maximum 8) et les gantelets argentés aux mains (armure 5). Niveau minimum 1. Chaque fabrication conserve un identifiant distinct. Les statistiques sont lues par le calcul d’équipement UO. Le client réutilise le modèle d’épée du chevalier pour la lame. Les gantelets ont leur emplacement dans le sac sans nouveau modèle sur le personnage.

| Préparation | Soin sur 10 secondes |
|---|---:|
| Baume de sauge | 25 % des PV maximum |
| Élixir lunaire | 50 % |
| Fiole des cimes | 75 % |

Les préparations partagent le mécanisme de récupération des repas. Le serveur refuse la consommation à pleine vie, en combat ou pendant une récupération en cours. Un combat interrompt le soin. La vie ne dépasse jamais son maximum et une seule unité est retirée par consommation acceptée.

## Installation et contrôles

Le répertoire de lancement du serveur privé doit contenir les 32 fichiers templates/item/bs_job_*.json du dépôt Zig. Inclure ces fichiers lors de la préparation du catalogue West Field. Le serveur refuse une sortie dont le modèle est absent. Le registre F1 règle l’affichage du client. L’état partagé de repousse est local au processus serveur. Une instance de monde par dossier de progression. Le sac est préparé par merchant_plan.copyInventory et publié après enqueueInventoryUse. Un journal en attente est résolu via inventoryUseCommitted au prochain accès. La base réelle et la reprise après coupure restent à vérifier.

| Filon | X / Z en mètres | Plante | X / Z en mètres |
|---|---|---|---|
| Cuivre | 3 / −3 | Feuille de brume | 3 / 3 |
| Étain | 6 / −6 | Sauge bleue | 6 / 6 |
| Fer | 10 / −6 | Ortie de lune | 10 / 6 |
| Argent | 14 / −10 | Rose des cimes | 14 / 10 |

Le banc Windows docs/professions/verify_world.py utilise les deux dépôts locaux et la grille privée J7. Définir `BS_ZIG_ROOT` vers la racine du serveur Zig et `BS_GRID_DIR` vers le dossier de la grille. Exécuter avec `map` puis `bag` en argument, depuis un espace de test isolé. Deux clients TCP locaux passent par AccountGateway et Link. src/sky_professions_duo.zig appelle la transaction live sur deux InventoryComponent et charge les 32 documents UO. Le déplacement, les identités, le temps, la création des instances et la base sont simulés. Les 36 requêtes couvrent notamment les deux filières, l’épuisement partagé, la repousse, un sac plein, un refus de persistance et la relecture. Le banc ne lance ni Unreal ni le serveur TLS complet.

## Consigne de reprise copiable

> Réserver un créneau lourd sur Odin. Régénérer les en-têtes Unreal avec UHT et compiler le client et le serveur. Inclure templates/item/bs_job_*.json dans le catalogue privé, utiliser une base et un dossier BS_PROFESSIONS_DIR jetables. Tester deux clients Unreal West Field sur le même filon, consulter I après fabrication, reconnecter et vérifier les stocks et les rangs après reprise. Comparer les captures du HUD et de Maj + J. Vérifier les statistiques après reconnexion avec les cinq modèles mis à jour. Ne pas importer les anciens matériaux d’essai comme équipements. Les systèmes génériques harvesting_resource_node_system, crafting_station et crafting_coordinator restent disponibles pour une gestion multizone. Ne rien publier.
## Vérification West Field du 27 décembre 2026

Deux chevaliers de niveau 1, métiers initialisés au rang 7, sacs de départ natifs. Le banc effectue six récoltes et six fabrications par HTTP sur le vrai serveur Zig puis remplace arme et gants du premier joueur. Après arrêt avec zéro joueur et redémarrage du GameServer, les sessions neuves conservent les deux sacs, positions, rangs et révision 12. Deux processus Unreal 5.9 automatisés hors écran se reconnectent, inspectent le sac et frappent chacun un Driftstone. Les sacs sont contrôlés de nouveau après leur sortie. PostgreSQL 18 et LoginServer sont restés actifs pendant le redémarrage du GameServer. Le banc final a fermé les trois services privés.

Le calcul testé ajoute 8 à Hew et retranche 5 au coup physique avant défense native, minimum 1. Les tirages de base varient. Le fichier partagé broken_sky_creatures.zig étant réservé, le branchement est livré dans src/networking/handlers/sky_products_combat.patch du serveur Zig. Le binaire testé intègre ce patch. La copie de travail partagée contient les helpers et la synchronisation de sauvegarde. Aucun déploiement.

> Une fois le fichier disponible, réserver broken_sky_creatures.zig, vérifier puis appliquer sky_products_combat.patch à la racine Zig. Recompiler le serveur et rejouer le scénario. Vérifier également l’apparence de la créature, le chargement du champ au premier affichage et le démarrage du sanctuaire optionnel, absent du catalogue de test.

## West Field du 27 décembre 2026 — sauvegarde et sanctuaire

Deux clients Unreal 5.9 automatisés hors écran avec HUD de test provisoire ont exécuté 26 actions depuis le rang 1. Minage et forge atteignent 7, herboristerie et alchimie 8. Les 23 lots périodiques totalisent 28 écritures durables sans échec. Les deux sacs, positions, stocks et rangs sont restaurés après redémarrage du GameServer et réauthentification par la passerelle. Les deux démarrages lisent le manifeste officiel désactivé. Le lanceur fixes/run.py le copie depuis config/divine_sanctuary_bootstrap.json et vérifie les octets. Aucune activation du sanctuaire.

Le cas sans sélection est couvert par le test de comptage Zig. Aucun saut observé sur ce parcours. Une erreur TlsReadFailed à la déconnexion reste à examiner. Les deux barrières de sortie valident zéro joueur. Aucun déploiement. La sonde pilote les requêtes des fenêtres, sans test de saisie physique. Les produits restent dans les sacs.

> Pour intégrer le correctif testé, réserver src/networking/server.zig dès sa libération dans Zig Server V2. Vérifier git apply --check src/networking/sky_autosave_selection.patch puis appliquer ce patch avec incremental_autosave.zig déjà modifié. Recompiler et rejouer les deux parcours avec le manifeste officiel. Contrôler les sauvegardes, les journaux TLS et la reprise après redémarrage.

## Essai à deux clients du 27 décembre 2026 — ateliers et transport

Deux processus Unreal 5.9 hors écran simultanés sur West Field. La sonde C++ privée ouvre les fenêtres et appelle le gestionnaire Slate du bouton avec un événement de souris synthétique. Le premier personnage termine douze actions et atteint les rangs 7 en minage et forge. Le second en termine quatorze et atteint les rangs 8 en herboristerie et alchimie. Les deux sacs, positions, stocks et rangs sont retrouvés par la passerelle après redémarrage du GameServer. Les produits restent dans les sacs. La manipulation physique, le déplacement de la fenêtre et les raccourcis du sac restent à tester manuellement.

La grille du mode Odycer utilise win.bag, les pièces, les icônes et les indicateurs natifs avec une vue Slate spécifique aux piles distantes. Plusieurs plantes partagent une icône provisoire. J ouvre les hauts faits. K ouvre le répertoire, sauf dans la fenêtre de groupe à quatre avec la crypte activée, où K demande l’entrée. Les compétences du personnage hors ligne restent séparées.

Le transport du service de comptes signale la fin de session TLS au serveur avant de fermer la socket du monde. Sept tests unitaires et dix fermetures TLS conformes sur dix en boucle locale. Aucun TlsReadFailed dans les deux essais complets. La sauvegarde reste testée dans la compilation isolée en attendant le fichier partagé.

## Validation de la récolte chronométrée sur West Field

Le 27 décembre 2026, trois tests Zig, sept tests de passerelle, puis essai local sur deux clients Unreal 5.9 hors écran avec HUD provisoire. Deux personnages ont tenté le même filon via la passerelle. Vérification du refus de la fin anticipée et de l’annulation par un tiers, puis de la reprise du filon après annulation. Les deux clients Unreal ont ensuite joué depuis le rang 1 avec événements Slate synthétiques. Quinze tentatives terminées, dont deux échecs sur l’ortie de lune et un bonus d’argent en minant le fer. Treize récoltes réussies et treize fabrications. Sacs, positions, stocks et rangs restaurés après redémarrage du GameServer, avec reconnexion par la passerelle. Pas de déploiement.
