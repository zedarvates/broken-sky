# The Broken Sky · Ultimate Odycer

[English](README.md) · **Français** · [Branche de développement](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer) · [Jeu d’origine](https://github.com/witnesstodark/broken-sky) · [Comparer le code](https://github.com/zedarvates/broken-sky/compare/6d76844bbeaf478773c5150b855a810da20c7813...69fc9fd9f0c364a50a8dd354f5d7237d1db077a6)

Cette version du MMO de Stefan Vaskevich, développé avec Unreal Engine 5.9, permet de choisir son serveur, d’administrer une partie depuis le jeu et de tester des règles multijoueurs sur Ultimate Odycer. Le jeu en solo et les royaumes Unreal restent disponibles.

![Du micromenu au panneau d’administration, puis à la gestion des extensions](docs/media/odycer/admin.webp)

*Depuis la fenêtre du personnage, on accède au panneau d’administration et aux extensions de la version de développement. Les six animations de cette page assemblent des captures prises en jeu.*

## Quelle version choisir ?

| Version | Contenu |
|---|---|
| [Jeu d’origine](https://github.com/witnesstodark/broken-sky/tree/6d76844bbeaf478773c5150b855a810da20c7813) | Jeu solo, royaumes multijoueurs et six langues. La branche `main` conserve ce code. |
| [`ultimate-odycer`](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer) | Branche à compiler pour choisir un serveur, activer la connexion Odycer et essayer le micromenu, les outils d’administration, les actualités et le prototype Zig. La comparaison porte sur les 81 commits qui vont jusqu’à `69fc9fd`. |
| **Menus et 11 langues** | Également sur `ultimate-odycer`, la mise à jour des menus ajoute le sélecteur de langue, cinq traductions, les actualités modifiables et le renouvellement des conditions. [Guide illustré](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/MENU_INVENTORY.md) · [Édition côté serveur](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/server/accounts/README.md) |

## Ce qui change pour les joueurs et les administrateurs

- **Choisir son serveur.** Le sélecteur permet de saisir l’adresse et les ports. Avec la connexion Odycer, le service de comptes gère l’identification et Unreal continue d’héberger le royaume. [Configurer la connexion](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/server/odycer/README.md).
- **Administrer une partie.** Le micromenu regroupe les raccourcis du personnage. Dans la version de développement, le panneau d’administration affiche les informations du serveur et permet de consulter, d’activer ou de désactiver les extensions.
- **Tester les règles multijoueurs.** Le [prototype de monde privé](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/ODYCER_FULL_AUTHORITY.md) couvre certains combats de West Field, le niveau et l’expérience, les groupes et la réputation des factions. Il nécessite un serveur Zig Server V2 compatible. La vallée complète tourne toujours sous Unreal.

## Quels gains apportent les optimisations ?

| Modification | Effet et limites |
|---|---|
| [Arbres lointains](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | Le contrôle périodique passe à un intervalle de 0,2 s. À 60 images/s, cela représente environ 5 contrôles par seconde au lieu de 60, soit 92 % de moins. Une mise à jour des arbres peut attendre le contrôle suivant. |
| [Navigation](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | Le mode `DynamicModifiersOnly` réutilise la géométrie de navigation précalculée. Les modificateurs peuvent changer les chemins en jeu. Ajouter des surfaces praticables nécessite un nouveau calcul préalable. |
| [Inventaire en réseau](https://github.com/zedarvates/broken-sky/commit/12681e29cba911d073f8cbb9b66a02f72bed43cc) | Le système Fast Array d’Unreal suit les cases modifiées du sac. La liste d’équipement omet les emplacements vides. L’économie de bande passante dépend des mouvements d’objets. |

**Temps de simulation côté serveur.** Dans un [essai avec un seul client](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/evidence/prefetch_43b_proof.json), le préchargement sur le serveur Zig externe a fait passer de **4,9282 ms à 0,009 ms** le temps consacré à la réservation du personnage dans un cycle de simulation. Le gain sur cette étape atteint **4,9192 ms**. Le travail en arrière-plan a pris environ 11,085 ms. Cette mesure ne permet pas de déduire le temps de connexion total ni le nombre d’images par seconde. [Conditions de l’essai](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/ODYCER_AUTHORITY.md).

## Les menus en jeu · du lancement à la partie

### Jouer en solo

Sur l’ancien écran titre local, le choix de la langue occupait une ligne sous les actions principales. Les deux dernières captures montrent **Jouer en solo** à côté du sélecteur de serveur, une fois le service de comptes configuré. Les fonctions indisponibles, comme la vidéo d’introduction, apparaissent en grisé.

![Écran titre avant et après la modification, puis bouton de jeu en solo en anglais et en français](docs/media/odycer/title.webp)

### Changer de langue

Depuis le titre, ouvrez **Paramètres → Général → Langue**. En jeu, appuyez sur **Échap** et suivez le même chemin. Si le jeu démarre en anglais, choisissez **Settings → General → Language**.

![Onglet Général, liste des langues en français puis paramètres affichés en anglais](docs/media/odycer/languages.webp)

Le **français, l’italien, l’allemand, le coréen et l’arabe** rejoignent l’anglais, le russe, l’espagnol d’Espagne, le portugais du Brésil, le chinois simplifié et le japonais. Les contrôles automatiques portent sur 4 710 textes par langue traduite, les paramètres de formatage et la couverture des polices. Une relecture par des locuteurs natifs reste nécessaire.

### Modifier les textes depuis le serveur sans recompiler le jeu

| Actualités | Conditions d’utilisation |
|---|---|
| ![Annonces successives en français puis en japonais reçues du service de test](docs/media/odycer/bulletins.webp) | ![Première acceptation, nouvelle révision des conditions puis choix du royaume](docs/media/odycer/terms.webp) |
| Le service de comptes fournit les annonces dans les 11 langues. Rouvrez **Nouvelles** pour obtenir les changements. Si le service est indisponible, le jeu peut réafficher la dernière réponse valide pour la langue choisie ou le texte intégré. | Le service publie une révision. Pour jouer en ligne, il faut atteindre la dernière page avant d’accepter. Une nouvelle révision demande un nouvel accord. Le refus laisse le mode solo accessible. |

Les annonces couvrent les 11 langues. Le fichier d’exemple des conditions contient une édition de test en anglais et en français. Remplacez-la par vos textes avant toute ouverture au public.

### Retrouver les fenêtres en jeu

Depuis le menu de pause, ouvrez le guide d’aventure pour accéder à la fiche du personnage. Les raccourcis grisés signalent les fonctions encore en développement.

![Menu de pause, guide d’aventure et fiche du personnage sur la carte de test Unreal](docs/media/odycer/guide.webp)

## Compiler la branche publique de développement

Prévoyez Windows, Unreal Engine 5.9, Visual Studio 2022 avec les outils de jeu C++, PowerShell 7, Python 3.11, Git LFS et environ 15 Go libres. Le téléchargement des ressources représente environ 4,3 Go et peut reprendre après une interruption.

```powershell
git lfs install
git clone --branch ultimate-odycer https://github.com/zedarvates/broken-sky.git broken-sky
Set-Location broken-sky
python game/Tools/get_assets.py
$env:BROKEN_SKY_ENGINE = "C:\Program Files\Epic Games\UE_5.9"
python game/Tools/setup.py
pwsh -File game/Tools/build.ps1
```

[Compilation et lancement](docs/BUILDING.md) · [Wiki · ouvrir `wiki/index.html` en local](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer/wiki) · [Contribuer](CONTRIBUTING.md) · [Migration du serveur](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/ULTIMATE_ODYCER_MIGRATION.md) · [Hébergement](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/README.md#hostinger-game-server-prompt)

## Crédits et licences

Jeu d’origine de [Stefan Vaskevich](https://www.youtube.com/@stefan_ai_3d). La [version itch.io](https://witnesstodark.itch.io/the-broken-sky), la [bande-annonce](https://youtu.be/q_KPwp2OXBM) et [l’historique](docs/HISTORY.md) concernent le projet d’origine.

[Code sous licence MIT](LICENSE) · [Créations visuelles, textes et sons de l’auteur d’origine sous CC BY 4.0](LICENSE-ART.md). Pour les réutilisations, créditez **Stefan Vaskevich, World of Oldcraft: The Broken Sky**. [Crédits et licences des tiers](CREDITS.md).
