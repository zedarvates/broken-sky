# The Broken Sky · Ultimate Odycer

[English](README.md) · **Français** · [Documentation](docs/README.md) · [Installation](docs/BUILDING.md) · [Guide des menus](docs/MENU_INVENTORY.md) · [Jeu d’origine](https://github.com/witnesstodark/broken-sky)

[Parcourir nos modifications sur la branche `ultimate-odycer`](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer)

Explorez la vallée à pied ou à cheval, acceptez les premières quêtes à Valley Gate et échangez vos trouvailles avec d’autres joueurs. Cette version du jeu de Stefan Vaskevich réunit le mode solo, les royaumes multijoueurs Unreal et une intégration expérimentale d’Ultimate Odycer.

[**▶ Voir la démo · 5:30 · @ProUltimateServeur**](https://youtu.be/GE9-__WU5bk) · Voix anglaise · Sous-titres FR/EN

[![Voir les quatre héros face au Gardien de l’aube dans Broken Sky sur YouTube](docs/media/odycer/demo/dawn-keeper.webp)](https://youtu.be/GE9-__WU5bk)

## Choisir une partie

| Mode | Pour commencer | Ce qu’il faut |
|---|---|---|
| Solo | Choisissez **Jouer en solo**. À Valley Gate, parlez à Hegga avec **F** puis acceptez sa quête avec **Y**. | Le jeu compilé et les ressources de la vallée. |
| Royaume Unreal | Sélectionnez un serveur pour jouer en groupe, rejoindre une guilde ou échanger des objets. | Un [royaume et son service de comptes](server/README.md). |
| West Field | Essayez la [fiche de personnage](docs/ODYCER_GEAR.md), le sac et les titres confirmés par le serveur. | Une [passerelle vers le monde privé](docs/ODYCER_AUTHORITY.md#private-protocol-test), la [grille de West Field](docs/ODYCER_ZONE.md#include-west-field) et un serveur Zig V2 compatible, fourni séparément. |

### Premiers pas dans West Field

Suivez le [guide du client de développement](docs/ODYCER_CLIENT.md#select-the-west-field-grid). Le lanceur attend `--zone --west-field` pour charger cette partie de la vallée. Ajoutez `--welcome` pour la quête d’accueil.

| Objectif | Commandes |
|---|---|
| Récolter et fabriquer | **Maj + J** sélectionne une ressource à proximité. Fermez la fenêtre de groupe et appuyez sur **K** pour ouvrir les [métiers](docs/PROFESSIONS.md). Vérifiez le contenu du sac avec **I**. |
| Vendre ou acheter | Près d’Alder, **H** ouvre l’[hôtel des ventes](docs/HDV_ODYCER.md). Avec **M**, récupérez vos objets ou votre paiement par courrier. Sur un royaume Unreal, utilisez [`/auction` ou `/hdv`](docs/AUCTIONS.md). |
| Suivre sa progression | **J** affiche les hauts faits. **C** ouvre la fiche du personnage, son équipement et ses titres. |

Lors de l’[essai de récolte du 27 décembre](docs/PROFESSIONS.md#validation-de-la-récolte-chronométrée-sur-west-field), deux clients Unreal automatisés ont réussi 13 récoltes sur 15 et effectué 13 fabrications. Après le redémarrage du serveur privé, les deux héros ont retrouvé leurs sacs, positions, stocks et rangs. Les commandes étaient simulées.

## Nouveautés de cette version

- **Interface** — Déplacez les fenêtres, consultez vos [hauts faits et trophées](docs/ACHIEVEMENTS.md) et cherchez un objectif dans l’Atlas. Le jeu propose onze langues.
- **Économie** — Découvrez les [métiers](docs/PROFESSIONS.md), le [marché des royaumes](docs/AUCTIONS.md) et le [fonctionnement des enchères dans West Field](docs/HDV_ODYCER.md).
- **Administration** — En développement, ouvrez **F1** pour explorer les [203 réglages](docs/F1_RULES_CATALOG.md) ou gérer les [extensions](docs/F1_ADDONS.md). Le [catalogue GitHub](https://github.com/zedarvates/broken-sky-addons) distribue des configurations. Les droits et les fonctions disponibles dépendent du serveur.

## La démo en images

Dans les deux essais, Vaenor appuie deux fois sur la touche de saut. Lorsque l’administrateur désactive le double saut dans le panneau **F1**, la hauteur maximale passe de **2,02 m à 1,02 m**.

| [1:00 · Deux clients Unreal](https://youtu.be/GE9-__WU5bk?t=60) | [1:25 · Réglages de déplacement dans F1](https://youtu.be/GE9-__WU5bk?t=85) |
|---|---|
| ![Saelis et Vaenor sur la même place du marché, vus depuis les deux clients](docs/media/odycer/demo/two-clients.webp) | ![Comparaison au ralenti avec et sans double saut](docs/media/odycer/demo/double-jump.webp) |

| [2:55 · Échange entre joueurs](https://youtu.be/GE9-__WU5bk?t=175) | [3:50 · F1 → Extensions](https://youtu.be/GE9-__WU5bk?t=230) |
|---|---|
| ![Saelis et Vaenor confirment chacun l’échange de biscuits et de pièces d’argent](docs/media/odycer/demo/trade.webp) | [![Fenêtre des extensions dans F1, avec les cinq configurations et les trois quêtes suivies](docs/media/odycer/demo/addons.webp)](https://youtu.be/GE9-__WU5bk?t=230) |

### [Extension Compact Tracker](https://youtu.be/GE9-__WU5bk?t=215)

Dans le client autonome de développement, **F1 → Extensions** permet de limiter le suivi à deux quêtes. [Après la relance du client à 4:01](https://youtu.be/GE9-__WU5bk?t=241), le journal contient toujours les trois quêtes.

[![Deux quêtes affichées sur les trois du journal](docs/media/odycer/demo/tracker.webp)](https://youtu.be/GE9-__WU5bk?t=245)

## Gérer les extensions du royaume en direct

Sur un serveur dédié Unreal en version de développement, ouvrez **F1 → Addons**. Le propriétaire (grade 6) peut déléguer séparément le suivi des quêtes et les échanges entre joueurs à **tous les administrateurs du royaume** (grade 5). Par défaut, les deux réglages lui sont réservés. **F10** permet de les consulter sans les modifier.

| Saelis délègue le suivi des quêtes | Vaenor prépare son réglage |
|---|---|
| [![Le propriétaire peut retirer la délégation du suivi ou déléguer les échanges](docs/media/odycer/realm-addons/owner.webp)](docs/media/odycer/realm-addons/owner.webp) | [![L’administrateur prépare l’affichage d’une seule quête et peut restaurer le réglage précédent](docs/media/odycer/realm-addons/admin.webp)](docs/media/odycer/realm-addons/admin.webp) |

Lors de notre essai avec deux clients Unreal 5.9, les deux joueurs ont vu le nombre de quêtes affichées passer de **3 à 2, puis à 1 et de nouveau à 2**. Chacun a conservé ses trois quêtes dans son journal.

| Après reconnexion de Vaenor | Après redémarrage du serveur |
|---|---|
| [![Seuls les échanges sont modifiables par l’administrateur après la révocation du droit sur les quêtes](docs/media/odycer/realm-addons/reconnect.webp)](docs/media/odycer/realm-addons/reconnect.webp) | [![Le propriétaire retrouve la révision 9, deux quêtes affichées et les échanges réglés à 7 m et 80 s](docs/media/odycer/realm-addons/restart.webp)](docs/media/odycer/realm-addons/restart.webp) |

Saelis a ensuite retiré le droit de modifier le suivi et délégué les échanges. Après reconnexion, Vaenor a pu porter le délai de **70 à 80 s**. Le serveur a conservé ces droits et réglages au redémarrage.

[Configurer les droits et reproduire le test](server/plugins/ADMIN.md) · [Discussion sur les extensions](https://github.com/witnesstodark/broken-sky/issues/1)

## Crypte de l’aube · quatre joueurs ou trois avec Hegga

La [crypte à deux salles](docs/CRYPTE_P0.md) nécessite la passerelle à jour et le [serveur Zig privé correspondant](server/odycer/dawn.zig.sha256). Ajoutez `--zone --west-field --dawn` au [lanceur](server/odycer/client.py) de chaque joueur pour activer la quête d’accueil et l’option `-BSOdycerDawn`.

1. Ouvrez le groupe avec **P** et invitez l’aventurier le plus proche avec **U**, ou faites un clic droit sur un joueur et confirmez **Inviter** dans le dialogue. L’autre joueur accepte avec **Y** dans le panneau de groupe. À trois joueurs, le chef peut faire un clic droit sur **Hegga** à moins de 3 m et l’inviter comme quatrième combattante.
2. Une fois les quatre places occupées, chaque joueur appuie sur **K** dans le panneau. Déplacez-vous avec les **flèches**. Appuyez sur **1** à chaque utilisation de votre compétence de classe. Pour briser le bouclier, maintenez **E** à deux sur des braseros opposés. Maintenez **R** près d’un allié à terre pour le relever.
3. Après la victoire, ouvrez votre coffre avec **E**. Approchez du portail lumineux et confirmez le **retour dans la vallée** avec **Y**, ou appuyez sur **N** pour rester. Près du portail, **E** rouvre le dialogue.

**Trois joueurs et Hegga** · Ces captures proviennent du même essai Unreal. Cliquez sur une image pour l’agrandir.

| Inviter un joueur | Recruter Hegga |
|---|---|
| [![Invitation par clic droit sur un autre aventurier](docs/media/odycer/dawn/invite.webp)](docs/media/odycer/dawn/invite.webp) | [![Dialogue pour inviter Hegga en quatrième place](docs/media/odycer/dawn/hegga.webp)](docs/media/odycer/dawn/hegga.webp) |

| Affronter le Gardien | Ouvrir son coffre |
|---|---|
| [![Tir rapide contre le Gardien dans le sanctuaire](docs/media/odycer/dawn/keeper.webp)](docs/media/odycer/dawn/keeper.webp) | [![Récompense personnelle de cinq pièces d’or et vingt XP](docs/media/odycer/dawn/chest.webp)](docs/media/odycer/dawn/chest.webp) |

| Choisir de partir | Retrouver la vallée |
|---|---|
| [![Le portail propose de rentrer ou de rester dans la crypte](docs/media/odycer/dawn/portal.webp)](docs/media/odycer/dawn/portal.webp) | [![Retour dans la Clairière de l’Aube](docs/media/odycer/dawn/valley.webp)](docs/media/odycer/dawn/valley.webp) |

La [vidéo à quatre joueurs](https://youtu.be/GE9-__WU5bk?t=255) montre une partie antérieure avec quatre classes et quatre clients Unreal automatisés sur un seul PC.

## Compiler sur Windows

Les branches `main` et `ultimate-odycer` partagent cette version. Utilisez Unreal Engine 5.9, Visual Studio 2022 avec les outils de jeu C++, PowerShell 7, Python 3.11 et Git LFS. Prévoyez 15 Go libres pour le projet. Le téléchargement des ressources séparées représente environ 4,3 Go.

```powershell
git lfs install
git clone https://github.com/zedarvates/broken-sky.git broken-sky
Set-Location broken-sky
python game/Tools/get_assets.py
$env:BROKEN_SKY_ENGINE = "C:\Program Files\Epic Games\UE_5.9"
python game/Tools/setup.py
pwsh -File game/Tools/build.ps1
```

Ouvrez `game/BrokenSky.uproject` et chargez `Content/BrokenSky/Maps/L_Zone` pour explorer la vallée. L’éditeur démarre sur la petite carte de test. Pour consulter le guide hors ligne, ouvrez `wiki/index.html`.

[Scénarios de test](game/Tools/Tests/README.md) · [Contribuer](CONTRIBUTING.md) · [État de l’intégration Zig](docs/ODYCER_FULL_AUTHORITY.md) · [Hébergement](README.md#hostinger-game-server-prompt)

## Les menus en jeu · du lancement à la partie

### Jouer en solo

![Écran titre en français](docs/media/odycer/ui/fr/title.webp)

L’écran d’accueil permet de lancer une partie solo ou de choisir un royaume lorsque le service de comptes est configuré. Les commandes indisponibles sont grisées.

### Changer de langue

Depuis le titre, ouvrez **Paramètres → Général → Langue**. En jeu, appuyez sur **Échap** et suivez le même chemin. Si le jeu démarre en anglais, choisissez **Settings → General → Language**.

![Onglet Général, liste des langues en français puis paramètres affichés en anglais](docs/media/odycer/languages.webp)

Le **français, l’italien, l’allemand, le coréen et l’arabe** rejoignent l’anglais, le russe, l’espagnol d’Espagne, le portugais du Brésil, le chinois simplifié et le japonais. Les contrôles automatiques portent sur 4 870 textes par langue traduite, les paramètres de formatage et la couverture des polices. Une relecture par des locuteurs natifs reste nécessaire.

### Modifier les textes depuis le serveur sans recompiler le jeu

| Actualités | Conditions d’utilisation |
|---|---|
| ![Annonces successives en français puis en japonais reçues du service de test](docs/media/odycer/bulletins.webp) | ![Première acceptation, nouvelle révision des conditions puis choix du royaume](docs/media/odycer/terms.webp) |
| Le service de comptes fournit les annonces dans les 11 langues. Rouvrez **Nouvelles** pour obtenir les changements. Si le service est indisponible, le jeu peut réafficher la dernière réponse valide pour la langue choisie ou le texte intégré. | Le service publie une révision. Pour jouer en ligne, il faut atteindre la dernière page avant d’accepter. Une nouvelle révision demande un nouvel accord. Le refus laisse le mode solo accessible. |

Les actualités et les conditions d’utilisation d’exemple couvrent les onze langues. Remplacez ces conditions par vos propres textes avant d’ouvrir un royaume public.

### Retrouver les fenêtres en jeu

Depuis le menu de pause, ouvrez le guide d’aventure pour consulter vos hauts faits. En développement, **F1** ouvre le tableau de bord et le gestionnaire d’extensions. Ces captures proviennent de la carte de test Unreal.

| Hauts faits | Extensions · F1 |
|---|---|
| ![Vue d’ensemble des hauts faits](docs/media/odycer/ui/fr/achievements.webp) | ![Gestion des extensions](docs/media/odycer/ui/fr/addons.webp) |

![Tableau de bord de développement](docs/media/odycer/ui/fr/admin.webp)

## Quels gains apportent les optimisations ?

| Modification | Effet et limites |
|---|---|
| [Arbres lointains](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | Le contrôle périodique passe à un intervalle de 0,2 s. À 60 images/s, cela représente environ 5 contrôles par seconde au lieu de 60, soit 92 % de moins. Une mise à jour des arbres peut attendre le contrôle suivant. |
| [Navigation](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | Le mode `DynamicModifiersOnly` réutilise la géométrie de navigation précalculée. Les modificateurs peuvent changer les chemins en jeu. Ajouter des surfaces praticables nécessite un nouveau calcul préalable. |
| [Inventaire en réseau](https://github.com/zedarvates/broken-sky/commit/12681e29cba911d073f8cbb9b66a02f72bed43cc) | Le système Fast Array d’Unreal suit les cases modifiées du sac. La liste d’équipement omet les emplacements vides. L’économie de bande passante dépend des mouvements d’objets. |

**Temps de simulation côté serveur.** Dans un [essai avec un seul client](docs/evidence/prefetch_43b_proof.json), le préchargement sur le serveur Zig externe a fait passer de **4,9282 ms à 0,009 ms** le temps consacré à la réservation du personnage dans un cycle de simulation. Le gain sur cette étape atteint **4,9192 ms**. Le travail en arrière-plan a pris environ 11,085 ms. Cette mesure ne permet pas de déduire le temps de connexion total ni le nombre d’images par seconde. [Conditions de l’essai](docs/ODYCER_AUTHORITY.md).

## Crédits et licences

Jeu d’origine de [Stefan Vaskevich](https://www.youtube.com/@stefan_ai_3d). La [version itch.io](https://witnesstodark.itch.io/the-broken-sky), la [bande-annonce](https://youtu.be/q_KPwp2OXBM) et [l’historique](docs/HISTORY.md) concernent le projet d’origine.

[Code sous licence MIT](LICENSE) · [Créations visuelles, textes et sons de l’auteur d’origine sous CC BY 4.0](LICENSE-ART.md). Pour les réutilisations, créditez **Stefan Vaskevich, World of Oldcraft: The Broken Sky**. [Crédits et licences des tiers](CREDITS.md).
