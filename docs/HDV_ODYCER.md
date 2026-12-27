# Hôtel des ventes · profil Odycer West Field

Dans la zone de Dawnglade du client de développement, approchez-vous d’Alder à moins de 3 m et appuyez sur **H**. Un administrateur autorisé peut aussi ouvrir l’hôtel des ventes depuis **F1** à distance. **M** ouvre directement le courrier, même hors de la ville. Dans ce cas, les onglets de commerce restent désactivés à distance. **Tab** change d’onglet, **↑ ↓** sélectionnent un lot, **R** actualise, **Entrée** prépare puis confirme. Les boutons fonctionnent à la souris. **H** ou **Échap** ferme la fenêtre. Le vendeur retrouve son lot dans Acheter avec la mention « votre lot » et peut le retirer.

La fenêtre utilise le cadre, la typographie, les boutons et la pièce du kit Slate. Le profil Odycer isole volontairement le sac local et le mode Royaume. Le sac ne donne plus accès au marché. La commande /hdv du mode Royaume reste indépendante de Zig.

## Règles économiques

* La vente dépose une pile entière pour 8 heures au prix unitaire indiqué. Le dépôt coûte 5 % du prix total, arrondi vers le bas avec un minimum de 1. La taxe de vente en zone sécurisée est de 2 %, arrondie vers le bas.
* Le serveur utilise l’unité native gold que le pont inventaire présente comme silver. Aucune conversion monétaire. L’acheteur reçoit l’objet par courrier, le vendeur reçoit le produit net par courrier. Les retours transitent aussi par courrier. Dans Courrier, sélectionnez un envoi et confirmez la récupération. Le serveur transfère les pièces jointes puis le client recharge le sac et les envois en attente.
* Seuls les rachats immédiats buyout-v1 sont affichés, trois par page dans l’ordre décroissant des identifiants. Le marché compare les prix unitaires de la page. Les lots doivent avoir un nom UTF-8 de 1 à 64 octets imprimables, un total entier divisible par la quantité et un total au plus égal à 2 147 483 647. La recherche native refuse plus de 100 résultats. Une annonce vendue ou retirée disparaît à l’actualisation.
* PostgreSQL et les migrations natives de dépôt, reçus, expiration et courrier sont nécessaires. Un échec ne provoque aucune transaction locale de secours. Vérifier le sac, les annonces et les courriers après une réponse incertaine.

## Contrat et tests

Le service de comptes enregistre /uo/market via accounts.odycer_market.Gateway. Le verrou de session et le compteur de boutique sont partagés avec /uo/shop. Dans le profil TLS Broken Sky, la demande inventaire 50 / E3 réutilise les 38 octets de la boutique. Le contrôle économique et la sélection du héros précèdent le traitement. Les actions 3 à 6 sont consulter, déposer, racheter et retirer. Les actions 7 et 8 listent les envois en attente et récupèrent les pièces jointes d’un courrier. Le curseur et la cible sont des identifiants de courrier sur 64 bits transmis en chaînes décimales au client. Le serveur contrôle la proximité du PNJ ou les droits administratifs pour les actions 3 à 6. Le corps de réponse 51 contient l’écho, le statut puis, en cas de succès, la page ou le reçu de dépôt. La consultation suivante du sac lit la vue 5. Le serveur fixe l’identité, la propriété, la durée, la taxe et les effets durables. Le UUID de dépôt est conservé par le moteur natif. Le rachat et le retrait ciblent un identifiant unique de lot. Les erreurs de transport ne sont pas rejouées automatiquement.

La preuve de bout en bout doit relier deux clients Unreal hors écran à deux héros de test indépendants, obtenir deux piles de pains via la quête, déposer un lot de deux pains à 1 chacun et vérifier un seul transfert, les deux soldes, les deux courriers et les huit captures puis contrôler les deux inventaires après reconnexion, le refus du courrier d’autrui et l’absence de doublon après une seconde demande. Les tests de transport avec réponses imposées et les captures sur données de test ne prouvent pas ce transfert.

### Suite d’intégration

> Dans Broken Sky West Field, teste aussi la récupération avec un sac plein puis après libération d’une place. Ajoute la recherche paginée côté serveur, les offres progressives et hybrides, puis l’historique uniquement avec des données réellement disponibles. Conserve les contrôles du profil, le cloisonnement des comptes et la validation à deux clients. Ne déploie rien.
