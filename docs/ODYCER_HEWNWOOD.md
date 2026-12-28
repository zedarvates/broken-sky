# Bois-Taillé à deux · Royaume privé

Ce profil relie Hegga à la place du hameau. Il quitte la route de la Faille
avant la bifurcation orientale, traverse la prairie et rejoint le sentier des
bûcherons. La bifurcation initiale dépassait la limite de 1 000 m du serveur.
Le chargeur et l’audit imposent une marge de 5 m sur chaque bord de la zone.
Le point visé est la dernière coordonnée
de `hamlet_hewnwood_path` dans `zone_plan.json`. Le convoi est hors périmètre.

## Terrain

Reprendre la [procédure d’export](ODYCER_ZONE.md#generate-and-verify) avec
`BS_ZONE_REGION=hewnwood`, une sortie privée neuve et l’éditeur UE 5.9.
Contrôler `ZONE_BAKED`, puis répéter l’export dans un second fichier.
Comparer les empreintes des fichiers avant installation. Depuis la racine
du dépôt, contrôler le trajet avec les commandes suivantes.

```powershell
python -B -m server.odycer.hewnwood $env:BS_ZONE_OUT --directions "$env:BS_ZONE_OUT.txt"
python -B -m unittest server.odycer.test_zone server.odycer.test_hewnwood server.odycer.test_client server.odycer.test_world server.odycer.test_gateway
```

Le format 2 conserve l’origine de Hegga, les cellules de 50 cm, les hauteurs
et les arêtes mesurées par balayage de la capsule. Chaque cellule hors de la
bande mesurée est interdite. Les profils d’accueil et West Field restent en
format 1. Les coordonnées réseau sont exprimées en mètres relativement à Hegga.

| Mesure | Valeur |
|---|---|
| Grille | 2 015 × 1 444 |
| Cellules avec sol | 242 203 |
| Trajet cardinal | 3 307 pas de 50 cm |
| Arrivée, axes X et Z du serveur | 926 m et −645,5 m |
| SHA-256 du fichier de terrain | `43e8938d3eb26e2315637fa43f568fe1166a5dd62932d663394615bd5c122c31` |

## Serveur et clients

Recompiler Zig Server V2 avec le chargeur `broken_sky_zone.zig` compatible
format 2. Dans un répertoire privé neuf, installer les modèles d’accueil
et le terrain contrôlé sous `broken_sky_zone.json`. Omettre le fichier
facultatif `broken_sky_shop.json` de West Field dans ce nouveau profil.
Ce catalogue suppose un camp et un marchand sur la grille de West Field.
Le serveur refuse son installation avec `InvalidShop` sur la route du hameau.
Configurer uniquement
le processus de test avec `UO_BROKEN_SKY=1` et
`UO_BROKEN_SKY_ZONE_SHA256` égal à l’empreinte ci-dessus. Conserver TLS et
les contrôles de sélection du personnage. Le serveur vérifie la continuité
jusqu’au hameau avant d’accepter les entrées. Le client utilise les messages
de déplacement de l’accueil, sans les fonctions de combat de West Field.

Pour le test natif, placer les directions sans saut de ligne dans
`hewnwood.txt` à côté du terrain. Dans ce répertoire, avec la même empreinte
et `BS_HEWNWOOD_TEST=1`, lancer `zig test` sur le chemin absolu de
`src/networking/handlers/broken_sky_zone.zig`.

Le sélecteur est intégré dans `BSOdycerMode.cpp`. Reconstruire la cible
`BrokenSkyEditor` sous UE 5.9 avant de lancer les clients.

Chaque client UE reconstruit avec le profil `-BSOdycerHewnwood` utilise une
passerelle locale configurée pour le même royaume de test. Utiliser deux
comptes de test distincts et des héros neufs. Le [lanceur](../server/odycer/client.py)
accepte `--zone --hewnwood` avec `--engine`, `--port` et `--hero`.
Le profil est exclusif de `--west-field` et `--shop`. Un ancien binaire ne
peut pas confirmer la nouvelle empreinte.

Sur ce profil, le HUD situe le personnage à partir de la dernière position
confirmée par Zig. Il lit le centre et le rayon de `pl_hewnwood` dans
`places.json` et traduit le nom dans la langue du joueur. Sur le trajet
mesuré, le personnage franchit la limite des 55 m au pas 3 219. En français,
le bandeau affiche alors « Bois-Taillé ». Hors du hameau, il garde le nom
de zone habituel. Le compteur de proximité reste celui du serveur.

## Vérification à deux

Le banc `walk_pair` reçoit les deux réponses d’entrée et une fonction qui
envoie uniquement la direction et la séquence de chaque session. Le second
héros suit le premier à une cellule de distance. Vérifier la hauteur et la
position à chaque pas puis, au départ, tous les 250 pas et à l’arrivée,
confronter l’identité et les coordonnées de chaque voisin à celles reçues
sur sa propre session. Une observation à sens unique invalide le contrôle.

Pour refaire le test graphique privé sur Odin, lancer deux processus avec
deux héros neufs sur le même royaume, en mode `BSOdycerMode` dans `L_Zone`.
Utiliser `-game -BSOdycerHewnwood -BSHewnwoodWalk -unattended -RenderOffscreen -BSLanguage=fr`
et `-BSOdycerRoute=<chemin>` avec deux dossiers `-UserDir` distincts. Donner au
premier le fichier des 3 307 pas et au second la même suite prolongée par
`EEEE`. Les quatre pas à l’est séparent les deux modèles à l’arrivée.
N’activer ni la quête d’accueil ni West Field. Le test attend le partenaire,
envoie des directions par le canal normal puis enregistre `Hewnwood.png`.
Comparer les lignes `Hewnwood seq=` des deux journaux (coordonnées réseau
relatives en centimètres, ordre Z, X, hauteur) et inspecter chaque image.

Pour la qualification LAN, relever les deux noms de machines, les versions
des clients et les heures de présence simultanée. Conserver une capture par
client au même arrêt dans le hameau avec le partenaire visible. Un essai
automatisé sur une seule machine ne permet pas de conclure sur Glyph.

## Résultat du 28 décembre 2026

Deux exports Unreal indépendants ont produit la même empreinte. Sur Odin,
deux sessions automatisées sont entrées sur le même serveur Zig
privé via la passerelle, avec deux identités de test et deux connexions TLS.
Le premier personnage a effectué 3 307 pas et le second 3 306. Les 15
contrôles de présence réciproque ont réussi. Les positions finales en mètres
étaient (926, 26,54, −645,5) et (926, 26,55, −645). Le serveur a signalé
206 avertissements `bot_movement` pour ce parcours automatisé. Aucun pas
bloqué, aucun transfert de zone.

Lors du second essai, deux processus Unreal 5.9 en rendu Direct3D 12 hors
écran sur Odin ont parcouru 3 307 et 3 311 pas en 7 min 43 s environ.
Les 15 relevés de chaque client situent les deux acteurs sur le trajet aux
hauteurs attendues. Chacun a confirmé les deux positions finales en mètres,
(926, 26,54, −645,5) et (928, 26,44, −645,5). Les captures 1 280 × 720,
prises à 84 ms d’intervalle, montrent les deux chevaliers devant le panneau.
Le HUD indique la zone « Dawnglade » et « Nearby 1 ». Ces vues constituent
la première référence du hameau pour ce profil. Aucune capture antérieure
comparable. Le serveur a émis 206 avertissements de mouvement automatisé,
sans pas bloqué ni transfert. Les deux clients et les services de test ont
quitté proprement. La liaison Odin–Glyph et l’essai avec deux personnes
restent à vérifier.

### Diagnostic des 206 alertes du premier essai graphique

Le journal Zig contient 103 alertes `bot_movement` pour chacun des acteurs
14 et 15. Les parcours de 3 307 et 3 311 pas comportent chacun 103 séries
complètes de 32 déplacements. Chaque série a produit une alerte. Le module
`src/core/ultimate_shield.zig` mesure la variété des directions et des
vitesses. Une course rectiligne peut aussi déclencher ce signal.

Les directions seules reproduisent à l'arrondi du journal 205 sévérités.
La cinquième série du second personnage est compatible avec deux plages de
vitesse. Le journal ne donne pas les vitesses individuelles pour le confirmer.
Le score enregistré a culminé à 1,00 pour un seuil de sanction de 3,00.
Le serveur réduit le score après les mouvements valides. Aucune sanction,
correction forcée ou annulation de pas n'apparaît dans cet essai. Les
protections restent actives. Comparer les journaux des deux personnages
pendant une marche manuelle avant de conclure sur les joueurs humains.

Après correction du HUD, le même parcours sur Odin avec deux nouveaux
personnages a reproduit les 206 alertes, 103 chacun. Sur ce second essai,
les directions expliquent les 206 sévérités à la précision du journal.
Le score maximal reste de 1,00. Aucune sanction ni aucun pas bloqué.
Les 15 relevés de chaque client sont cohérents avec le terrain. Les deux
captures françaises affichent « Bois-Taillé / À proximité 1 » à l'arrivée
et montrent les deux personnages. Le raccourci « Inventory » reste en anglais.

### Consigne de reprise pour le test LAN

> Vérifier les réservations et la présence du profil BSOdycerHewnwood
> dans le mode privé. Construire le même client Unreal 5.9 sur les deux
> postes ou utiliser deux exemplaires vérifiés du même binaire. Lancer
> le royaume de test avec la grille vérifiée et deux personnages jetables.
> Contrôler simultanément les deux présences et les déplacements jusqu’à
> Bois-Taillé. Conserver les journaux et les vues appariées des deux postes.
> Laisser hors de cet essai les métiers, la boutique, les groupes, le combat
> et les événements. Ne pas commencer le convoi.
