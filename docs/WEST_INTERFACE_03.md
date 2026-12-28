# West Field · Sac et métiers

Le client Unreal Development utilise les données du serveur Odycer. Les 48 cases par page sont une unité d’affichage. Seul le serveur décide si un objet peut être ajouté.

- **I** ouvre le sac. Un clic gauche sélectionne une pile. Le double clic sur cette même pile utilise le consommable ou équipe la pièce. Sur un équipement porté, il demande le retrait. Le clic droit et Entrée gardent leur fonctionnement. Le double clic ne vend rien.
- Glisser une pile vers une case vide la déplace. Sur une case occupée, les positions sont échangées. Au-delà de 48 piles libres, tourner la molette dans la grille. Les pièces portées restent à part. Une icône de sac remplace une illustration absente ou ambiguë.
- **F** effectue au plus une action. Le butin à portée passe avant la ressource, puis vient le contact de quête proche. **E** conserve l’interaction de quête et prime sur F en cas d’appui simultané. Pour les ressources, F consulte le stock puis commence la récolte sur confirmation si la même ressource reste à portée. Échap interrompt la récolte.
- **J** ouvre les succès. **Maj + J** inspecte la ressource proche. **K** ouvre les métiers hors priorité de la crypte. Depuis Forge, cliquer sur Compétences puis sur Alchimie pour ouvrir les deux fenêtres. La croix ferme une fenêtre, Échap ferme l’ensemble. Les deux ateliers partagent le même stock et sérialisent leurs requêtes.
- Faire glisser le bandeau pour déplacer une fenêtre et tirer le coin inférieur droit pour la redimensionner. Le sac seul et chaque atelier conservent leur disposition locale dans `Saved/WestFieldUI/<héros>/`. Avec la fiche ou le marchand, le sac reprend temporairement sa position réservée. Aucune quantité, monnaie ni session enregistrée dans ces préférences.

## Contrôles

Depuis la racine, dans un environnement MSVC, exécuter `cl /nologo /std:c++20 /Zs game/Tools/Tests/WestInterface03.cpp`. Les assertions de compilation couvrent la priorité des touches, la consommation unique des gestes, la lecture différée, les 48 cases pleines, la 49e pile et le rétablissement des positions. Elles ne simulent ni la souris Windows ni le chargement de fichiers par Unreal.

Pour la recette coordonnée, reprendre les prérequis, le témoin et le personnage jetable décrits dans [le parcours du sac](ODYCER_CLIENT.md). Utiliser un dossier utilisateur privé et un port de test. Conserver les images de référence avant de lancer une version modifiée.

~~~powershell
& "$env:BROKEN_SKY_ENGINE/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" `
  (Resolve-Path game/BrokenSky.uproject).Path `
  "/Game/BrokenSky/Maps/L_Zone?game=/Script/BrokenSky.BSOdycerMode" `
  -game -unattended -nosound -NoLiveCoding -BSNoLoading -RenderOffscreen `
  -windowed -ResX=1280 -ResY=720 -ForceRes -d3d12 "-BSAccountsPort=$Port" `
  -BSOdycerWelcome -BSOdycerWestField -BSOdycerShop -BSOdycerBagInputProbe `
  "-UserDir=$RunDir" "-ABSLOG=$RunDir/bag03.log"
~~~

Exiger les deux traces `SkyClient single select then double left equip` et `SkyClient single select then double left use`, le refus de consommation à pleine santé, la ligne `SkyClient bag input complete` et les captures correspondantes. Les sondes sac ne lisent ni n’écrivent la disposition personnelle.

Dans une session distincte, vérifier deux personnages sur le même poste. Déplacer le sac et les ateliers, permuter deux piles, refermer, reconnecter et comparer les positions. Tester un vrai refus de production pour sac plein et vérifier les stocks avant/après. Une santé pleine et une grille de 48 cases occupées ne prouvent pas ce refus. Comparer les images des deux clients selon [le guide visuel](visual-review/GUIDE.md).

## Raccord réseau à contrôler

> Sur deux clients de test West Field raccordés à la passerelle et au serveur Zig, comparer les vues avant et après. Vérifier F avec butin, ressource et PNJ à proximité puis E+F. Compter une seule intention et vérifier le reçu. Fermer pendant la lecture de stock, puis pendant la barre de récolte. Vérifier l’absence de production tardive. Réouvrir les ateliers et comparer la révision, le stock et le sac après reconnexion. Ne modifier aucun compte réel et ne rien publier.

La passerelle actuelle ne fournit ni capacité du sac dans la vue d’inventaire ni service de synchronisation des préférences d’interface. Les files de fabrication persistantes, les barres et les profils étendus ne font pas partie de cette phase.
