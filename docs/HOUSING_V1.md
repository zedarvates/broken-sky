# Housing V1 · H01 à H06

H01 enregistre le paquet de configuration `housing@1.0.0` dans Broken Sky et dans le profil Broken Sky du serveur Zig. Son emplacement est `player-housing`, sa capacité `housing.v1` et son autorité `uo`. Le catalogue ne lui associe aucune dépendance obligatoire ou facultative.

## Contrat

Le [manifeste](../server/plugins/housing.json) est la référence pour les valeurs par défaut. Le [schéma JSON 2020-12](../server/plugins/housing.schema.json) décrit le paquet complet. Les douze clés de `settings` sont obligatoires. Fournir des entiers JSON sans fraction, des booléens JSON et aucune clé supplémentaire. La taille maximale du paquet est de 16 Kio.

| Réglage | Défaut | Sens prévu |
|---|---:|---|
| `enabled` | true | Autoriser Housing après sélection par l’hôte |
| `houses_per_character` | 1 | Une maison personnelle par personnage, sans colocation |
| `max_visitors` | 8 | De 0 à 8 visiteurs, hors propriétaire |
| `max_furniture` | 100 | De 1 à 100 meubles placés |
| `invitation_seconds` | 120 | Validité de 10 à 600 secondes |
| `allow_direct_visit` | true | L’invité peut choisir l’accès direct ou la porte du village. Si désactivé, seule la porte reste disponible |
| `allow_offline_visits` | false | Autoriser les visites permises en l’absence du propriétaire |
| `allow_extensions` | true | Autoriser les agrandissements |
| `extension_seconds` | 1800 | Durée d’un chantier de 0 à 604800 secondes |
| `allow_helper_contributions` | true | Permettre l’aide sans imposer de partenaire ni accorder de propriété |
| `offline_construction` | true | Laisser les travaux progresser hors connexion |
| `garden_enabled` | true | Autoriser le jardin |

## Sélection par l’hôte

Le [profil isolé](../server/plugins/profile_housing.json) permet de vérifier la résolution sur un registre vide, depuis la racine de Broken Sky.

```powershell
python -I -B server/plugins/preview.py server/plugins/catalog.json server/plugins/profile_housing.json --authority uo --uo-adapter
```

`game/Tools/export_realm.py` vérifie le paquet référencé par le catalogue et fournit `templates/broken_sky/housing.json` aux nouveaux royaumes. Conserver la même version dans le dépôt Zig. Pour un royaume existant, la présence du fichier seul laisse Housing désactivé.

Au prochain démarrage, `Catalog.load` lit le modèle et la variable d’environnement **du serveur** `BS_HOUSING_ADDON`.

| Valeur | Effet |
|---|---|
| Absente, vide ou `0` | Aucune sélection. Un ancien royaume sans modèle reste compatible |
| `1` | Sélectionner les valeurs du modèle |
| Objet JSON complet de `settings` | Utiliser les réglages fournis par l’hôte, y compris `enabled` |

Le gestionnaire `server/plugins/manage.py` produit cette variable via `environment` après installation et activation. L’hôte doit la transmettre au processus Zig. Une sélection sans modèle, un modèle présent invalide ou des réglages invalides font échouer le chargement. Le panneau F1 permet de préparer un profil local. Il ne modifie aucun serveur en cours de jeu.

## H02 · Première maison personnelle

Le serveur conserve les réglages dans `Catalog.housing`. L’acquisition est volontaire et gratuite. Elle crée une maison de niveau 1 pour le personnage sélectionné. Chaque personnage du même compte peut avoir la sienne. Aucun métier, ami, groupe ou autre add-on n’est nécessaire. Il n’existe aucune commande de transfert ou de colocation.

### Contrat de commande

Utiliser le canal TLS de Broken Sky, message `admin_command` (512), version `1` et opération joueur `4`. La charge utile contient deux octets `01 04`, le nonce d’admission non nul (u32 big-endian), puis le texte UTF-8 exact sans terminateur. Le serveur traite le préfixe `housing.` avant toute logique de contacts. Le nom du message partagé ne requiert aucun rôle administrateur pour ces deux commandes.

| Corps | Effet |
|---|---|
| `housing.status` | Consulter la propriété sans créer de maison |
| `housing.acquire` | Créer la première maison ou renvoyer celle qui existe déjà |

Le compte et le personnage proviennent de la session authentifiée. La sélection, le nonce et la présence dans le monde public doivent être valides. Un personnage mort ou en attente de réapparition ne peut pas acquérir de maison. Le client ne fournit aucun identifiant de propriétaire, prix, niveau ni horodatage.

La réponse contient la version `1`, un octet de résultat, le même nonce, puis le JSON en cas de succès. Le résultat `1` sans corps indique un refus ou une erreur. Ne jamais en déduire une absence de propriété. Avec le résultat `0`, le champ `status` vaut `disabled`, `unowned` ou `owned`. Exemple de réponse après acquisition, avec la date serveur en millisecondes Unix.

```json
{"status":"owned","level":1,"revision":1,"acquired_at":1798457000000}
```

### Persistance et reprise

La sauvegarde utilise la base SQLite locale du royaume, via `OfflineOutbox.local_key_value` et une clé unique `broken_sky.housing.v1.<character_db_id>`. Conserver cette base lors des redémarrages et des migrations. H02 ne réplique pas ces lignes dans PostgreSQL. Les bases en mémoire et les modes sans les garanties de durabilité du serveur sont refusés.

Le serveur vérifie le compte et le personnage dans la ligne persistée. La création est transactionnelle et ne remplace jamais une ligne existante. Après une réponse perdue, relancer la consultation ou l’acquisition. Une sauvegarde incompatible bloque l’opération. Désactiver l’add-on conserve les maisons.

Pour les tests ciblés depuis la racine du serveur Zig, utiliser `rtk zig build test-sky-housing -j1`. Les tests emploient des sessions simulées et de vraies bases SQLite temporaires.

## H03 · Porte commune et retour dans la vallée

Dans le client Odycer de développement, sur la carte West Field de Dawnglade, le serveur choisit une porte commune à quatre mètres de Hegga. Le client la construit à partir des matériaux et accessoires du village après confirmation du serveur. Aucun changement de carte binaire n’est nécessaire. Quand Housing est désactivé, la porte est absente.

1. S’approcher à moins de 2,5 m de la porte et appuyer sur **Début** (`Home`).
2. Si le personnage ne possède pas encore de maison, appuyer sur **Entrée** pour accepter l’acquisition gratuite ou **Échap** pour annuler. Un propriétaire entre directement.
3. Marcher avec les **flèches** ou **WASD**. **Échap** ou **Début** ramène le personnage à son point de départ dans la vallée.

### Autorité et transitions

La passerelle transporte les commandes sur le canal joueur 512/4 existant via `/uo/friends`. Le préfixe `housing.` est réservé avant la gestion des contacts. Le client utilise le passage de traitement des touches de West Field avant la sélection des compétences. Les commandes fonctionnent sans groupe, liste d’amis, métier ni add-on de donjon.

| Action | Réponse attendue |
|---|---|
| `housing.door` | `disabled`, `door` avec x, y, z en mètres relatifs à Hegga, ou `inside` si la session est déjà à l’intérieur |
| `housing.enter` | `unowned` si une confirmation est nécessaire, `inside` si la propriété est confirmée, `too_far` si le passage est inaccessible |
| `housing.claim` | Acquisition H02 et entrée après un nouveau contrôle de proximité |
| `housing.north`, `housing.south`, `housing.east`, `housing.west` | `inside` avec les décalages `east` et `south` en centimètres |
| `housing.leave` | `outside`, y compris si la sortie a déjà réussi |

Zig vérifie le nonce, la sélection, la grille, la distance, le passage dégagé et la propriété. Une instance `house` accueille une seule personne. Les positions relatives dans la pièce sont limitées à ±256 cm et ±160 cm avec un pas de 32 cm toutes les 90 ms au maximum. Le client interpole les positions reçues. L’instance et le registre du monde isolent les personnages, y compris entre deux maisons différentes. Le portail conserve la position publique et la rétablit à la sortie. La maison H02 reste en base après la destruction de l’instance.

En cas de réponse perdue, le client vérifie l’état avec `housing.door` avant de reprendre les déplacements publics. L’acquisition n’est jamais renvoyée automatiquement. La sortie reste possible après désactivation. La pièce et son mobilier initial sont une présentation fixe. Le placement de meubles, les invitations et les travaux ne font pas partie de H03.

### Vérifications

La cible Zig `rtk zig build test-sky-interior -j1` utilise le gestionnaire d’instances, le registre du monde, l’ECS et SQLite. Le test supplémentaire de terrain nécessite le fichier privé `broken_sky_zone.json` et son empreinte West Field dans `UO_BROKEN_SKY_ZONE_SHA256`. Les tests `server/accounts/tests/test_odycer_housing.py` vérifient les trames sur des paires de sockets locales.

Pour la revue visuelle et réseau à deux clients, utiliser la consigne suivante.

> Sur un royaume privé West Field avec Housing seul, connecter deux personnages de test. Capturer la porte depuis Hegga, annuler puis confirmer la première acquisition. Contrôler que le second personnage ne voit plus le premier dans la vallée, puis le faire entrer dans sa propre maison. Comparer les deux vues, vérifier les limites de marche, sortir dans l’ordre inverse, contrôler les positions et la réapparition mutuelle. Relancer avec Housing désactivé et vérifier l’absence de porte. Conserver les captures privées.

## H04 · Décorer sa maison

Dans sa propre maison, **B** ouvre la décoration. Le personnage reste sur place. Un socle indique le meuble sélectionné. Chaque personnage dispose de dix exemplaires de chacun des dix modèles du village. Sept objets sont déjà posés à la première visite, dans la limite de `max_furniture`. Le tapis, les murs et la porte font partie de la pièce.

| Touche | Effet |
|---|---|
| Tab | Alterner entre les meubles de la pièce et la réserve personnelle |
| ← et → | Choisir un meuble posé ou un modèle disponible en réserve |
| Entrée | Prévisualiser le placement ou le déplacement |
| Flèches et R | Déplacer l’aperçu par pas de 32 cm et tourner par quarts de tour |
| Entrée pendant l’aperçu | Demander la sauvegarde. En cas d’obstacle, corriger la position ou annuler |
| Retour arrière | Ranger le meuble sélectionné dans la pièce, hors aperçu |
| Échap | Annuler l’aperçu, fermer la décoration, puis quitter la maison selon le contexte |

### Contrat de décoration

Même transport 512/4 que H03. Seul le personnage propriétaire présent dans son instance peut consulter et modifier le mobilier. Les commandes contiennent des entiers en décimal séparés par un espace. Aucun identifiant de maison ou de personnage ne vient du client.

| Corps | Effet |
|---|---|
| `housing.decor` | Lire la disposition enregistrée |
| `housing.place REV ID X Y Q` | Sortir un exemplaire de la réserve et le poser |
| `housing.move REV ID X Y Q` | Déplacer un meuble posé ou modifier uniquement son orientation |
| `housing.store REV ID` | Remettre cet exemplaire en réserve |

La révision `REV` commence à 0. Le centre de la pièce est en (0, 0). X va de −10 à 10 vers la droite, Y de −7 à 7 vers le bas et Q de 0 à 3 par pas de 90°. Les identifiants 1 à 10 désignent dans l’ordre table, banc, tonneau, caisse, pots de fleurs, tabouret, lanterne, tonneau de pommes, panier fleuri et cagette de prunes. Le cycle se répète jusqu’à 100. Les identifiants absents de la réponse sont en réserve.

Exemple après avoir rangé tous les meubles sauf la table, puis l’avoir tournée.

```json
{"status":"decor","result":"ok","revision":7,"limit":100,"items":[[1,-6,-4,1]]}
```

Zig vérifie l’encombrement après rotation, les autres meubles, les murs, la porte, le point d’arrivée et le personnage. Le quota limite les nouvelles poses. Si l’hôte le réduit, les meubles sauvegardés peuvent encore être déplacés ou rangés. Le sol disponible peut être rempli avant le quota.

Une écriture validée incrémente la révision dans une transaction SQLite sous `broken_sky.decor.v1.<personnage>` du royaume. Les déplacements du personnage utilisent la disposition en mémoire. Les résultats `blocked`, `state`, `limit` et `stale` renvoient la disposition inchangée. Après une réponse perdue, Unreal relit la pièce sans renvoyer la modification. Les meubles restent indépendants du sac, du commerce, des métiers et de tout autre add-on. La pose en hauteur, l’empilement et les visites restent hors H04.

### Revue à deux clients

> Activer uniquement Housing sur un royaume privé West Field. Capturer les deux pièces initiales à cadrage identique. Avec A, déplacer et tourner la table, annuler un aperçu puis ranger le banc. Vérifier le refus d’une pose devant la porte. Avec B, vérifier que les meubles initiaux restent intacts. Sortir, reconnecter A et comparer les captures après réouverture de la base de test. Contrôler la marche devant le banc retiré, la lisibilité à 720p et 1080p et le retour des deux personnages dans la vallée.

## H05 · Inviter un visiteur

H05 ouvre la maison individuelle de H03 aux invités. Le propriétaire garde seul la gestion des invitations et la décoration. L’invité peut marcher, voir les autres occupants et consulter la disposition des meubles. Il ne peut ni modifier la maison ni inviter quelqu’un à son tour. Il n’a pas besoin de posséder une maison, d’être dans un groupe ou de figurer dans une liste d’amis.

### Chez soi

1. Entrer dans sa maison et appuyer sur **Inser** pour afficher les visiteurs, les invitations en attente et les personnages disponibles dans la vallée du même royaume.
2. Choisir un nom avec **← ou →**. **Tab** passe à la page suivante, **Inser** actualise la liste depuis la première page.
3. Appuyer sur **Entrée** pour inviter le personnage sélectionné. Une invitation en attente réserve une place.
4. Sur une entrée en attente ou en visite, **Suppr** retire l’accès. Un visiteur présent retrouve son point de départ. **Échap** ferme la liste.

### Dans la vallée

Le bandeau indique le nom de l’hôte et le temps restant. Le personnage peut continuer à marcher.

| Choix du visiteur | Commande |
|---|---|
| Rejoindre directement | **Inser** si le royaume autorise cet accès |
| Passer par le village | **Fin** affiche la consigne de rejoindre la porte. Appuyer sur **Fin** à moins de 2,5 m de la porte avant expiration |
| Refuser | **Suppr** |
| Entrer dans sa propre maison | **Début** devant la porte. Changer d’instance invalide l’invitation reçue |
| Quitter la visite | **Échap** ou **Début**. Retour à la position personnelle précédant l’entrée |

### Réglages du royaume

Les quatre paramètres existent dans le manifeste H01. Ils s’appliquent au démarrage du royaume.

| Paramètre | Comportement |
|---|---|
| `max_visitors` | 0 ferme les visites. De 1 à 8 places en plus du propriétaire, 8 par défaut |
| `invitation_seconds` | De 10 à 600 secondes, 120 par défaut. La durée concerne l’entrée. Une visite commencée peut continuer après ce délai |
| `allow_direct_visit` | Activé par défaut. Si désactivé, le serveur impose la porte et vérifie la distance et le passage |
| `allow_offline_visits` | Désactivé par défaut. Le départ de l’hôte met fin aux visites et invalide les invitations. Si activé, un invité peut rester ou utiliser une invitation déjà reçue en l’absence du propriétaire |

Une seule invitation en attente par destinataire. Elle est liée au personnage, à la sélection et à la session. Elle disparaît après acceptation, refus, révocation, expiration, changement de sélection ou redémarrage du serveur. L’absence de l’hôte ne rend jamais sa maison publique. La fonction ne distribue pas de clé permanente.

### Transport et autorité

Les commandes utilisent le canal joueur 512/4 de H03. Aucun add-on social ou de donjon n’est requis.

| Corps de commande | Réponse |
|---|---|
| `housing.guests`, `housing.page N` | `guests` avec limite, résultat, lignes et curseur `next` (0 en fin de liste). Jusqu’à 64 candidats publics par page |
| `housing.invite ID` | L’identifiant provient d’une ligne `available` de la liste du propriétaire. La place devient `pending` |
| `housing.inbox` | `empty` ou `invitation` avec le nom de l’hôte, le numéro d’invitation, les secondes restantes et la disponibilité de l’accès direct |
| `housing.direct ID`, `housing.gate ID` | `inside` ou refus explicite parmi `door_only`, `too_far`, `unsafe`, `expired` et `full` |
| `housing.decline ID`, `housing.cancel ID` | Le destinataire refuse ou le propriétaire retire l’accès en utilisant le numéro de l’invitation |

Zig vérifie l’identité, la présence, la capacité, l’état de combat et la propriété. Le numéro seul ne confère aucun droit. La réponse `inside` inclut le rôle `guest`, la révision du mobilier et les positions relatives des autres occupants. Chaque personnage conserve son point de retour public. Les vérifications de groupe et de proximité des donjons ignorent les occupants admis dans la maison. Les déplacements et la consultation des meubles restent séparés de la progression publique.

### Revue à deux clients

> Sur un royaume privé West Field avec Housing seul, connecter A et B sur deux comptes. Depuis sa maison, A invite B qui se trouve loin du village. Capturer les choix et le compte à rebours. B rejoint directement, marche puis observe A déplacer un meuble. Vérifier les vues réciproques, l’absence des commandes de décoration chez B et le retour exact de B après révocation. Réinviter B et passer par la porte du village. Capturer le refus après expiration. Refaire le parcours avec accès direct désactivé, puis avec visites en l’absence de l’hôte activées. Vérifier que B quitte la maison sans modifier sa propriété. Comparer les captures privées à 720p et 1080p.

## H06 · Agrandir la maison et aménager le jardin

**P** ouvre le plan depuis la maison. Les flèches **← →** sélectionnent un espace. **Entrée** permet de rejoindre un espace construit. Pour lancer un chantier, le propriétaire appuie sur **Entrée**, relit la durée et confirme avec **Entrée**. **Échap** annule la confirmation ou ferme le plan. Les travaux validés sont définitifs.

| Espace | Accès et usage |
|---|---|
| Séjour | Point d’arrivée des occupants. Les meubles des anciennes sauvegardes y restent |
| Chambre | Alcôve avec lit et commode, espace central personnalisable |
| Atelier | Établi, râtelier et réserve de bois décoratifs. Aucun métier requis |
| Jardin | Parcelle extérieure privée avec mobilier libre. Une fois dans le jardin, ouvrir **P**, sélectionner Jardin et utiliser **R** pour alterner entre jardin fleuri, potager et terrasse |

La maison commence au niveau 1. La chambre et l’atelier peuvent être construits dans les deux ordres. Chaque pièce terminée augmente le niveau de la maison de 1, jusqu’au niveau 3. Le jardin est indépendant du niveau. Le potager est décoratif. Aucun achat, matériau ou autre add-on n’est nécessaire.

### Construction

- **Un seul chantier à la fois** par maison, jardin compris. La durée fixée au démarrage vient de `extension_seconds`, par défaut 30 minutes. Une durée nulle termine immédiatement les travaux.
- **Construction individuelle** possible jusqu’au bout. Si `allow_helper_contributions` est actif, un visiteur admis peut ouvrir **P** puis appuyer sur **H**. Chaque personnage aidant réduit le temps restant de 10 % de la durée initiale, une fois par chantier, jusqu’à huit aides distinctes. Les droits de propriété et de décoration restent inchangés.
- Avec `offline_construction`, le serveur calcule le temps écoulé à la prochaine consultation ou entrée, y compris après un redémarrage. Sinon, le chantier avance pendant la présence du propriétaire dans la maison. Le serveur enregistre le temps à la sortie et périodiquement pendant les échanges avec le client. Une déconnexion brutale peut perdre le temps depuis le dernier enregistrement. En l’absence du propriétaire, le visiteur voit le chantier en pause et ne peut pas le faire progresser.
- `allow_extensions` autorise les nouvelles pièces. Le réglage `garden_enabled` contrôle séparément la construction, l’accès et l’aménagement du jardin. Une désactivation conserve les espaces construits et les meubles. Ceux du jardin restent réservés jusqu’à sa réactivation.

### Meubles et visiteurs

Chaque occupant choisit sa pièce indépendamment, dans la même instance privée. Seuls les occupants de l’espace courant apparaissent à l’écran. La sortie vers la vallée reste possible depuis chaque espace. Le plan recharge les mêmes droits de visite que H05.

**B** ouvre la décoration dans l’espace actuel. La réserve et la limite `max_furniture` sont communes à toute la propriété. Pour transférer un meuble, le ranger avec **Retour arrière**, fermer la décoration, changer de pièce avec **P**, puis le ressortir avec **B** et **Tab**. Les collisions sont calculées séparément pour chaque espace.

### Contrat de commande

Le transport reste le canal joueur 512/4. Les identifiants d’espace sont 0 pour le séjour, 1 pour la chambre, 2 pour l’atelier et 3 pour le jardin. La révision du plan est distincte de celle du mobilier.

| Commande | Effet |
|---|---|
| `housing.plan` | Lire le niveau, la révision, le masque des espaces ouverts, le chantier, le temps restant et les droits |
| `housing.build REV ESPACE` | Démarrer le chantier choisi de 1 à 3 |
| `housing.help REV` | Enregistrer l’aide du personnage visiteur authentifié |
| `housing.room ESPACE` | Changer d’espace sur validation de Zig. Un refus renvoie le plan |
| `housing.land REV STYLE` | Enregistrer le jardin fleuri (0), le potager (1) ou la terrasse (2) depuis le jardin |

Le bit de rang `ESPACE` dans `mask` représente l’accès acquis. Le champ `job` vaut 0 hors chantier. `inside` ajoute `area`, `theme`, `plan_revision` et `owner_present`. La réponse `decor` contient les meubles de l’espace courant et les identifiants placés ailleurs dans `elsewhere`. Hors séjour, ajouter le numéro de l’espace en dernier argument des commandes de pose, déplacement et rangement. Le serveur refuse une commande destinée à un autre espace.

Zig enregistre la progression dans la ligne SQLite de propriété H02. Une ancienne ligne sans extension reste valide. La première pose hors séjour fait évoluer la disposition H04 vers la version 2. Le numéro de série d’un meuble reste unique dans les quatre espaces. Une modification périmée renvoie la disposition ou le plan actuel.

### Revue à deux clients

> Sur un royaume privé avec Housing seul et un chantier de 30 secondes, reprendre une maison meublée. Capturer le séjour, puis construire l’atelier avant la chambre. Inviter B, vérifier que son aide réduit le temps de trois secondes une seule fois. Faire entrer B dans une autre pièce, puis le rejoindre et vérifier les deux vues. Construire le jardin, comparer ses trois styles à cadrage constant et y transférer un banc. Reconnecter les deux personnages et contrôler la sauvegarde, le quota commun et le retour en vallée. Refaire un chantier en solo, puis avec progression hors connexion désactivée. Conserver les captures privées à 720p et 1080p.
