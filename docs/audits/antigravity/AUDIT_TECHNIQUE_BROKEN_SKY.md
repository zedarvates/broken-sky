# Audit technique approfondi — *World of Oldcraft: The Broken Sky* (UE 5.9)

- **Projet** : `E:\broken-sky` (branche `ultimate-odycer`, commit `60f7c90`)
- **Moteur** : Unreal Engine 5.9 (`game/BrokenSky.uproject`)
- **Portée** : Audit statique approfondi du code C++ (`game/Source/BrokenSky/`), des plugins (`game/Plugins/Caldeira/`), de la configuration (`game/Config/`), des données (`game/Content/BrokenSky/Data/`) et des services serveur (`server/accounts/`, `server/odycer/`, `server/caldera/`).
- **Contraintes respectées** : Aucun fichier source modifié, aucune compilation lancée, Unreal Editor non démarré, aucun résultat de test inventé. Les vérifications runtime (`run_game.ps1`, `run_online.ps1`, `server/accounts/run.py test`, `unittest` Odycer) n'ont pas été exécutées durant cet audit statique et sont explicitement signalées comme méthodes de validation à exécuter.

---

## Légende de classification

- 🔴 **Bloquant** : Empêche la mise en production, casse une boucle joueur clé ou provoque perte de données / blocage de montée en charge.
- 🟠 **Important** : Limitation majeure d'architecture, de performance, de sécurité ou de parité multijoueur.
- 🟡 **Amélioration** : Optimisation technique, qualité de vie ou amélioration graphique à fort impact.
- 🟢 **Fonctionnel et vérifié** : Système complet et cohérent à la lecture du code et de la configuration (à confirmer en exécution via les scénarios dédiés).
- 🔵 **Proposition** : Évolution structurelle ou nouvelle fonctionnalité MMORPG recommandée.

---

## 1. Vue d'ensemble de l'architecture Client & Serveur

Le dépôt fait coexister **trois couches serveur/backend distinctes**, dont une seule porte aujourd'hui le jeu complet :

1. **Cœur MMORPG Unreal Engine 5.9 (`game/Source/BrokenSky/`)** :
   - **Client + Serveur Dédié Unreal** (`BrokenSkyServer.Target.cs`, `BrokenSkyPublic.Target.cs`, `BS_PUBLIC_BUILD`).
   - Architecture orientée `UWorldSubsystem` / `UGameInstanceSubsystem` + composants répliqués (`BSNetPlayerComponent`, `BSNetHeroComponent`, `BSNetUnitComponent`, `BSNetBagComponent`, `BSNetQuestComponent`).
   - Bus d'intentions unifié client → serveur (`FBSNetRequests::Send` / `Handle`, `BSNetRequests.h:109-120`) avec sérialisation bornée anti-DoS (`FBSNetArgs::NetSerialize`, `FBSNetName::SerializeName` empêchant la pollution de la table globale `FName`).
   - Chiffrement de la ligne client ↔ serveur dédié en AES-256-GCM via `AESGCMHandlerComponent` + `UBSNetLineFactory` (`DefaultEngine.ini:66-68`, `BSNetLine.h:10-42`).
   - Protection `RPCDoSDetection` activée (`DefaultEngine.ini:76-85`).

2. **Service Comptes & Persistance (`server/accounts/`)** :
   - Service HTTP JSON Python (`ThreadingHTTPServer`) + PostgreSQL (`psycopg`).
   - Gère comptes email / Odycer / test-logins, sessions, liste des royaumes, réservation des noms (incluant les noms des aventuriers IA), tickets à usage unique, clés AES de ligne (`/realm/line`) et sauvegardes JSONB versionnées par sections (`/realm/save`, `/realm/leave`).

3. **Pilotes expérimentaux parallèles** :
   - **Pilote Ultimate Odycer Zig (`server/odycer/` + `BSOdycerMode` / `BSOdycerZone`)** : Passerelle HTTP `/uo/*` hébergée dans `server/accounts/` traduisant du JSON HTTP vers TLS binaire pour un GameServer Zig externe (non distribué dans ce dépôt). Ne couvre qu'une tranche verticale (Dawnglade / West Field, 5 compétences de départ, 1 quête de bienvenue, Driftstones, échoppe d'Alder).
   - **Caldeira XL (`server/caldera/` + `game/Plugins/Caldeira/`)** : Bac à sable local Python + SQLite + panneau CEF (`SWebBrowser`) sur `127.0.0.1:8766`, opt-in via `-CaldeiraLocal` en Development/DebugGame uniquement.

---

## 2. Fonctionnalités réellement opérationnelles (🟢 Fonctionnel et vérifié en code)

> *Note : Vérifiées par lecture directe du code source et de la configuration. Les tests runtime (`smoke.txt`, `run_online.ps1`, `server/accounts/run.py test`) restent à exécuter pour validation dynamique.*

- 🟢 **Boucle MMORPG complète sur Serveur Dédié Unreal** :
  - **Déplacement autoritaire & anti-triche** (`game/Source/BrokenSky/Net/BSHeroMovementComponent.cpp`, `BSNetSettings.h:35-236`) : validation serveur vitesse, saut, chute, nage, monture, galop (charge serveur indépendante), planeur (descente minimale, banc/piqué/flare à 15 Hz) et dashs gérés côté serveur.
  - **Combat autoritaire & ciblage** (`game/Source/BrokenSky/Net/BSNetCombat.cpp:551-840`, `BSNetUnitComponent.h:476-540`, `BSCombatComponent.cpp`) : 5 classes, arbres de compétences/talents, portée + ligne de vue serveur, grâce de latence (`SkillReachSlack`, `SkillCooldownSlack`), buffs/debuffs, mort et résurrection.
  - **Quêtes instanciées par joueur en ligne** (`game/Source/BrokenSky/Net/BSNetQuestComponent.cpp:386-600`, `game/Content/BrokenSky/Data/quests.json`) : 37 quêtes, progression privée par héros, objets de quête, panneaux d'affichage, jeu de bonneteau (`BSShellGame`), choix narratifs, sauvegarde en ligne (`BSQuestRealm.cpp:198`).
  - **Inventaire, équipement, vendeurs et maîtres de classe** (`game/Source/BrokenSky/Net/BSNetBag.cpp:263-490`, `BSItemRealm.cpp:260-371`) : 16 ensembles d'armures modulaires, 56 armes/pièces, achat/vente/rachat PNJ, entraînement, sauvegarde en ligne du niveau, sac, argent, cooldowns et barre d'actions.
  - **Groupes (Party) en ligne** (`game/Source/BrokenSky/Party/BSPartySubsystem.cpp:351-385`) : invitation, réponse, départ, exclusion, partage de règles.
  - **Chat multijoueur sécurisé** (`game/Source/BrokenSky/Net/BSNetChat.cpp:50-125, 732`) : Say, Zone, Whisper, Party, Guild, Emotes, rate-limiting burst/débit (`BSNetSettings.h:358-366`), plafonnement UTF-8.
  - **Aventuriers IA simulés (`AIPlayers/`)** : population active de la vallée, quêtes, montures, sièges, emotes et bavardages, activable aussi côté serveur (`BSAIPlayerSubsystem.cpp:103, 359, 572`).
  - **Voyage rapide, Runes et Retour** (`BSTravelSubsystem.cpp:169, 250`, `BSRuneSubsystem.cpp:197, 365`, `BSReturnSubsystem.cpp:184, 273`) : branchés sur `FBSNetRequests` et sauvegardés sur `UBSNetRealm`.
  - **Sécurité réseau & hygiène de production** : chiffrement AES-256-GCM (`BSNetLine.h`), `RPCDoSDetection` (`DefaultEngine.ini:76-85`), `FBSNetName` anti-pollution FName (`BSNetRequests.h:75-97`), garde-fous `BS_PUBLIC_BUILD` et `!UE_BUILD_SHIPPING` sur les RPCs de test (`BSNetPlayerComponent.cpp:1019, 2161`, `BSNetHeroComponent.cpp:579`, `BSDemonSubsystem.cpp:378`), contournement propre des fuites mémoire UE 5.9 Chaos/NetDriver (`BSGameMode.cpp:76-99`) et GC incrémental serveur (`DedicatedServerEngine.ini:9-12`, `BrokenSkyServer.Target.cs:15`).
  - **Localisation 6 langues** (`DefaultGame.ini:24-30`) : `en`, `ru`, `es-ES`, `pt-BR`, `zh-Hans`, `ja` avec scripts de vérification stricte (`game/Tools/Loc/loc.py`).

---

## 3. Problèmes identifiés, fonctionnalités incomplètes, performances, réseau et graphismes

### 3.1 Synchronisation multijoueur & Persistance

#### P1 — 🔴 Bloquant : Progression du Démon non sauvegardée sur serveur dédié en ligne
- **Fichier et lignes** : `game/Source/BrokenSky/Demon/BSDemonSubsystem.cpp:160-164` et `1863-1885`.
- **Preuve du problème** : `UBSDemonSubsystem` gère bien les requêtes réseau en ligne (`demon.press`, `demon.summon`, `demon.back`, `demon.choose`, `demon.seen`, lignes `322-375`), mais dans `OnWorldBeginPlay` (lignes `160-164`), il s'enregistre uniquement auprès de `UBSSaveSubsystem` (sauvegarde locale solo, ordre `555`) et n'implémente ni n'enregistre aucun `IBSNetHeroSection` auprès de `UBSNetRealm`.
- **Impact sur le joueur** : Sur un serveur dédié, toute progression des pierres du démon (`Part->Stones`) est silencieusement perdue dès que le joueur se déconnecte ou que le serveur redémarre.
- **Correction recommandée** : Implémenter une section `IBSNetHeroSection` dans `UBSDemonSubsystem` (section `"demon"`, ordre `555`) et l'enregistrer sur `UBSNetRealm::Get(this)` dans `OnWorldBeginPlay`, en appelant `Realm->RequestSave()` à chaque pierre activée ou étape clé.
- **Difficulté / Priorité** : Faible / **P0 (Critique)**.
- **Méthode de validation** : Scénario deux clients avec `server/accounts` actif : activer une pierre, déconnecter/reconnecter et redémarrer le serveur dédié, puis vérifier la persistance de `Stones` dans la table `heroes.sections` et en jeu.

#### P2 — 🔴 Bloquant : Plafond réel verrouillé à 32 joueurs malgré `MaxPlayers=100`
- **Fichier et lignes** : `game/Source/BrokenSky/Net/BSNetRealm.cpp:308`, `game/Source/BrokenSky/Net/BSNetSettings.h:369-370`, `server/accounts/accounts/service.py:506, 802` vs `game/Config/DefaultGame.ini:803`.
- **Preuve du problème** : `DefaultGame.ini:803` configure `MaxPlayers=100` et `BSNetSettings.h:303` dimensionne les anneaux de spawn pour 127 héros, mais `BSNetRealm.cpp:308` impose un clamp codé en dur : `FMath::Clamp(UBSNetSettings::Get()->RealmLimit, 1, 32)`, et `service.py:802` fixe `--limit` à `32` par défaut (refusant `/realm/hello` au-delà, ligne `506`).
- **Impact sur le joueur** : Un royaume configuré pour 100 joueurs reste bloqué à 32 connexions simultanées, avec refus d'entrée à la file dès le 33e joueur.
- **Correction recommandée** : Unifier la limite via `UBSNetSettings::RealmLimit` (relever `ClampMax` à `200`, aligner le défaut avec `GameSession.MaxPlayers` après test de charge) et synchroniser le paramètre `--limit` côté `server/accounts`.
- **Difficulté / Priorité** : Faible / **P0 (Critique pour montée en charge MMO)**.
- **Méthode de validation** : Démarrer `server/accounts` avec `--limit 100`, enregistrer un serveur dédié avec `RealmLimit=64` ou `100`, vérifier `/realms` et exécuter un test de charge (`BSNetLoadBot` / `BSNetLoadServer`) pour mesurer le tick serveur.

#### P3 — 🔴 Bloquant : Absence d'économie joueur-à-joueur (Échange P2P, Courrier, Hôtel des ventes)
- **Fichier et lignes** : `game/Source/BrokenSky/Net/BSNetBag.cpp:263-490`, `game/Source/BrokenSky/UI/BSUITrade.cpp:1-120`.
- **Preuve du problème** : Tous les handlers enregistrés dans `BSNetBag.cpp` (`items.buy`, `items.sell`, `items.learn`, `items.undo`) et l'UI `BSUITrade.cpp` concernent exclusivement le commerce avec des **PNJ vendeurs et maîtres**. Aucun handler ni RPC n'existe pour échanger des objets ou de l'argent entre deux joueurs.
- **Impact sur le joueur** : Impossible de donner une pièce d'équipement, des consommables ou de l'argent à un coéquipier ou membre de guilde — rupture majeure par rapport aux attentes de base d'un MMORPG.
- **Correction recommandée** : Ajouter un module transactionnel serveur `BSNetTrade` (états `Offer` → `Lock` → `Confirm`, validation atomique de proximité/vie/slots/argent, appels `RequestSave` immédiats pour les deux joueurs) avec fenêtre Slate dédiée.
- **Difficulté / Priorité** : Moyenne à Élevée / **P1**.
- **Méthode de validation** : Test deux clients + coupure réseau en cours d'échange + test de double-clic / latence (`-Lag 200 -Loss 5`) vérifiant l'absence de duplication d'objets ou d'argent après redémarrage serveur.

#### P4 — 🟠 Important : Guildes non persistantes et non partagées entre vrais joueurs
- **Fichier et lignes** : `game/Source/BrokenSky/UI/BSUIGuild.cpp:1-51`, `game/Source/BrokenSky/Net/BSNetQuestComponent.cpp:527-541`, `server/accounts/accounts/service.py:61-129`.
- **Preuve du problème** : La table PostgreSQL (`service.py:61-129`) ne contient aucune table `guilds` ni `guild_members`. En ligne, `BSNetQuestComponent.cpp:538` commente explicitement : `// (2: the guild he left was his own founding, which nobody else is under: it is closed.)`. Les guildes listées dans le registre proviennent des guildes statiques des IA (`BSAIPlayerSubsystem::GetGuilds()`).
- **Impact sur le joueur** : Un joueur qui fonde sa guilde ne peut ni inviter d'autres vrais joueurs, ni consulter un roster partagé de guilde, ni gérer des rangs ou conserver une guilde vivante entre sessions.
- **Correction recommandée** : Introduire des tables `guilds` et `guild_members` dans `server/accounts/` (avec unicité de nom par royaume), exposer les endpoints `/realm/guild/*` et synchroniser le roster/rangs/invitations via un `BSGuildSubsystem` serveur.
- **Difficulté / Priorité** : Élevée / **P1**.
- **Méthode de validation** : Tests unitaires PostgreSQL dans `server/accounts/tests/` + test deux clients (fondation, invitation, acceptation, chat de guilde, déconnexion/reconnexion).

#### P5 — 🟠 Important : Réplication d'inventaire et d'apparence sans `FFastArraySerializer`
- **Fichier et lignes** : `game/Source/BrokenSky/Net/BSNetBagComponent.h:286-291`.
- **Preuve du problème** : `UPROPERTY(ReplicatedUsing = OnRep_Bag) FBSNetBagState Bag;` et `UPROPERTY(ReplicatedUsing = OnRep_Shown) TArray<FName> Shown;` sont répliqués comme structures/tableaux complets sans delta-sérialisation `FFastArraySerializer` (0 occurrence de `FFastArraySerializer` dans tout le dépôt).
- **Impact sur le joueur** : À chaque changement d'un seul slot d'inventaire ou d'une pièce d'armure, l'intégralité du sac ou de la liste d'équipement est re-sérialisée et envoyée (et `Shown` est diffusé à tous les clients dans le rayon de 300 m, `HeroSeenDistance = 30000.f`). En ville peuplée, cela augmente la bande passante et le coût CPU de réplication.
- **Correction recommandée** : Migrer `FBSNetBagState` (slots) et `Shown` vers `FFastArraySerializer` (ou un bitmask compact d'indices d'items pour `Shown`).
- **Difficulté / Priorité** : Moyenne / **P2**.
- **Méthode de validation** : Profiler la bande passante réseau (`stat net`, `NetProfiler`) avec 16–32 bots en zone urbaine avant et après migration.

#### P6 — 🟠 Important : Fracture architecturale et transport HTTP polling sur le pilote Ultimate Odycer
- **Fichier et lignes** : `game/Source/BrokenSky/Net/BSOdycerMode.cpp:987-999`, `server/odycer/gateway.py:157-184, 203`, `docs/ODYCER_AUTHORITY.md:10-21`.
- **Preuve du problème** :
  1. Le client UE en mode Odycer envoie des requêtes HTTP JSON POST `/uo/input` toutes les 80 ms (`NextInput = Now + .08`, `BSOdycerMode.cpp:989`) via la passerelle Python `ThreadingHTTPServer`, au lieu d'un socket persistant UDP/TCP.
  2. `gateway.py:203` plafonne le nombre de sessions à **64** en dur (`len(self.links) < 64`).
  3. Le thread `_expire` (`gateway.py:157-184`) effectue séquentiellement des keepalives TLS bloquants (`link.world.receive(253, 2)`, jusqu'à 2 s par lien), risquant de bloquer la maintenance des autres sessions.
  4. Le périmètre gameplay Zig reste partiel (pas de saut/nage/monture/planeur, 1 quête, 5 sorts, 3 Driftstones, pas de partage d'XP en groupe).
- **Impact sur le joueur** : Latence accrue, saccades de mouvement, plafond strict à 64 joueurs par passerelle et fragmentation des efforts de développement entre deux moteurs serveur incompatibles.
- **Correction recommandée** : Trancher stratégiquement : soit conserver le **Serveur Dédié Unreal** comme serveur de jeu principal (en gardant uniquement Odycer pour le login SSO), soit remplacer la passerelle HTTP polling par un client C++ TLS/UDP asynchrone direct vers Zig si le portage Zig est l'objectif cible.
- **Difficulté / Priorité** : Élevée / **P1 (Décision d'architecture)**.
- **Méthode de validation** : Benchmark latence aller-retour (`RoundTripMs` dans `BSOdycerMode`) avec 32+ clients simulés et tests de charge sur `gateway.py`.

---

### 3.2 Performances, Scalabilité & Stabilité

#### P7 — 🔴 Bloquant : Niveau `L_Zone.umap` monolithique (269 Mo) entraînant des temps de chargement jusqu'à 143 s
- **Fichier et lignes** : `game/Content/BrokenSky/Maps/L_Zone.umap` (269 323 218 octets), `game/Config/DefaultEngine.ini:60-64`.
- **Preuve du problème** : `DefaultEngine.ini:61-64` documente explicitement le symptôme : *« Under load on this machine clients took up to 143 s »*, forçant l'augmentation d'`InitialConnectTimeout=240.0` (4 minutes). De plus, `L_Zone.umap` est exclu de Git à cause de sa taille (`AGENTS.md:7`, `CONTRIBUTING.md:39`), rendant toute collaboration sur le level design conflictuelle.
- **Impact sur le joueur** : Temps d'attente de 1 à 2+ minutes à l'entrée dans le monde, pic RAM/VRAM au chargement de toute la vallée d'un seul bloc, et risques de timeouts réseau sur machines modestes.
- **Correction recommandée** : Convertir `L_Zone` vers **World Partition** (UE 5.9 natif) avec cellules de streaming + HLODs générés, ce qui résout simultanément le temps de chargement, l'empreinte mémoire et la collaboration Git (fichiers OFPA par acteur).
- **Difficulté / Priorité** : Élevée / **P1**.
- **Méthode de validation** : Mesurer le temps de chargement froid et chaud (`stat loadtime`) et la mémoire pic avant/après conversion, puis rejouer `smoke.txt` et les scénarios `L_Zone`.

#### P8 — 🟠 Important : Scalabilité du service `server/accounts` (Threads non bornés, Pool Postgres non borné, Write Amplification)
- **Fichier et lignes** : `server/accounts/accounts/service.py:223-243, 319-321, 772-789`.
- **Preuve du problème** :
  1. `Server(ThreadingHTTPServer)` (`ligne 772`) crée un thread OS par requête entrante sans limite de workers.
  2. `App.db()` (`lignes 223-243`) ne conserve que 16 connexions inactives en pool, mais ouvre un nombre **illimité** de nouvelles connexions `psycopg.connect` en cas de pic concurrent, pouvant saturer `max_connections` de PostgreSQL.
  3. `account_of()` (`ligne 319`) exécute `UPDATE sessions SET last_used = clock_timestamp()` à **chaque appel authentifié**, générant une écriture SQL et un verrou de ligne à chaque requête lecture (`/realms`, `/heroes`, `/name`, etc.).
- **Impact sur le joueur** : Sous pic de connexions (lancement, redémarrage de royaume, ou trafic `/uo/`), le service d'authentification peut s'effondrer en HTTP 503 (`unavailable`), bloquant connexions et sauvegardes de tous les royaumes.
- **Correction recommandée** : Remplacer `ThreadingHTTPServer` + pool maison par un serveur ASGI/WSGI borné (ex. `uvicorn`/`gunicorn` ou `ThreadPoolExecutor` borné) + `psycopg_pool.ConnectionPool(min_size=4, max_size=32)` et limiter l'UPDATE `sessions.last_used` à une fois par minute (`AND last_used < clock_timestamp() - interval '60 seconds'`).
- **Difficulté / Priorité** : Moyenne / **P1**.
- **Méthode de validation** : Exécuter `python server/accounts/run.py test` + script de charge concurrent (100 requêtes/s sur `/realms` et `/realm/save`) et vérifier 0 erreur 503 et nombre de connexions Postgres borné.

#### P9 — 🟠 Important : Chargements synchrones d'assets (`LoadObject` / `LoadSynchronous`) sur le Game Thread
- **Fichier et lignes** :
  - `game/Source/BrokenSky/Net/BSOdycerZone.cpp:129, 148, 157, 172-174, 202, 221, 344, 364-366` (11 appels synchrones, dont VFX Niagara en plein combat).
  - `game/Source/BrokenSky/Demon/BSDemonLook.cpp:208, 245, 262, 311, 441, 449, 675, 745, 756, 1683, 1741` (11 appels synchrones).
  - `game/Source/BrokenSky/Gear/BSWornComponent.cpp:790, 871` (`LoadBodyPart` / `FindKept` synchrones malgré un préchargement asynchrone partiel lignes `760-781`).
  - `game/Source/BrokenSky/NPCs/BSNpcSubsystem.cpp:616, 641, 661` (3 `LoadSynchronous`).
- **Preuve du problème** : 63 appels `LoadSynchronous` / `LoadObject<T>` recensés dans `game/Source/BrokenSky/`. Plusieurs surviennent en plein jeu (apparition de VFX d'impact dans `BSOdycerZone.cpp:129-157`, chargement d'armures/parties de corps à l'approche d'un héros dans `BSWornComponent.cpp:790, 871`).
- **Impact sur le joueur** : Micro-freezes (hitches de 20 à 150 ms) à l'apparition d'autres joueurs en ville, au déclenchement de sorts ou à l'approche de l'arène du Démon.
- **Correction recommandée** : Mettre en cache les références résolues au démarrage ou basculer tous les chargements à la volée vers `FStreamableManager::RequestAsyncLoad` (comme déjà amorcé dans `BSWornComponent.cpp:780`).
- **Difficulté / Priorité** : Moyenne / **P2**.
- **Méthode de validation** : Capture Unreal Insights (`-trace=cpu,loadtime`) en traversant Dawnglade et Highcrown à cheval : vérifier l'absence de pics `StaticLoadObject` > 2 ms sur le Game Thread.

#### P10 — 🟡 Amélioration : Densité de boucles `Tick()` (49 classes/subsystems) et génération NavMesh dynamique globale
- **Fichier et lignes** : `game/Config/DefaultEngine.ini:57-58` (`RuntimeGeneration=Dynamic`), et 49 fonctions `::Tick(` actives dans `game/Source/BrokenSky/` (notamment `BSAIPlayerSubsystem.cpp:558`, `BSCreature.cpp:2578`, `BSCombatSubsystem.cpp:1552`, `BSUISubsystem.cpp:549`, `BSFarTrees.cpp:85`).
- **Preuve du problème** : `RecastNavMesh` est configuré en `RuntimeGeneration=Dynamic` sur une carte ouverte de 269 Mo (avec 26 074 arbres et des obstacles mobiles), ce qui impose une surcharge CPU de reconstruction de tuiles NavMesh à l'exécution. Parallèlement, la multiplication des `Tick` actifs chaque frame (dont `BSFarTrees::Tick` chaque frame) pèse sur le budget CPU client et serveur.
- **Impact sur le joueur** : Chutes de FPS dans les zones denses (forêts, villages peuplés d'IA) et augmentation du temps de tick serveur dédié.
- **Correction recommandée** : Passer `RecastNavMesh` en `DynamicModifiersOnly` (sauf si la géométrie statique change en jeu), cadencer les subsystems non critiques par timers (5–10 Hz) ou distance caméra (`SetActorTickInterval`), et désactiver le tick d'`ABSFarTrees` hors mouvement significatif de caméra.
- **Difficulté / Priorité** : Moyenne / **P2**.
- **Méthode de validation** : Mesurer `stat game` et `stat navmesh` en ville et sur serveur dédié avec 16+ joueurs/bots (`tick_ms` / `tick_ms_most` dans l'état du royaume, `BSNetRealmState.cpp:81-82`).

#### P11 — 🟡 Amélioration : Intégration Caldeira XL non industrialisée (URL en dur, debug text, hors localisation)
- **Fichier et lignes** : `game/Plugins/Caldeira/Source/Caldeira/StoneSubsystem.cpp:25, 61, 87-89, 114-115` et `server/caldera/caldera.py:1-160`.
- **Preuve du problème** : URL codée en dur (`http://127.0.0.1:8766/`, ligne `25`), invite joueur affichée via `GEngine->AddOnScreenDebugMessage` (ligne `87`), logs sur `LogTemp`, bilinguisme FR/EN codé en dur (lignes `88, 114`) au lieu des string tables 6 langues du jeu, et aucune authentification liée au héros Unreal.
- **Impact sur le joueur** : Inutilisable en production ou pour les joueurs dans les 4 autres langues ; affichage de style "debug" qui rompt l'immersion.
- **Correction recommandée** : Si Caldeira doit devenir une fonctionnalité joueur, remplacer l'invite debug par le système d'interaction standard (`BSQuestSettings` / `SBSHud`), passer les textes par `BSLOC`, externaliser l'URL en config et lier l'accès à un jeton court émis par le serveur.
- **Difficulté / Priorité** : Moyenne / **P3**.
- **Méthode de validation** : Exécuter `caldera_gate.txt` et `python game/Tools/Loc/loc.py check --strict`.

---

### 3.3 Améliorations graphiques & rendu UE 5.9 (🟡 / 🔵)

#### G1 — 🟡 Amélioration : Éclairage statique sans cycle jour/nuit ni météo dynamique
- **Fichier et lignes** : `game/Source/BrokenSky/Combat/BSCombatSettings.h:461` (*« The zone has no night of its own »*), `game/Content/BrokenSky/Data/light.json:1-110`.
- **Preuve du problème** : La vallée utilise un éclairage fixe (heure dorée / jour) sans cycle jour/nuit synchronisé serveur ni variation météorologique (pluie, brouillard d'altitude, nuages dynamiques), bien que des lanternes (`BSLanterns.cpp`) et une Light Function de nuages (`BSLightSubsystem.cpp:1301`) existent déjà !
- **Impact sur le joueur** : Le monde paraît plus figé sur des sessions longues, alors que l'infrastructure de lanternes et d'ombres de nuages est déjà en place.
- **Correction recommandée** : Ajouter un temps de monde synchronisé par le serveur (`BSGameState`), pilotant la rotation du soleil, la courbe de SkyAtmosphere, l'allumage progressif des lanternes existantes (`BSLanterns`) et 2–3 états météo pilotés par `BSLightSubsystem`.
- **Difficulté / Priorité** : Moyenne / **P2**.
- **Méthode de validation** : Revue visuelle avant/après (`docs/visual-review/GUIDE.md`) à 4 heures clés (aube, midi, crépuscule, nuit) + vérification de lisibilité du héros en ombre et de stabilité FPS.

#### G2 — 🟡 Amélioration : Compromis Lumen / Niagara Light / VSM à affiner par niveau de scalabilité
- **Fichier et lignes** : `game/Config/DefaultEngine.ini:8-28`, `game/Config/DefaultScalability.ini:13-116`.
- **Preuve du problème** :
  1. `fx.EnableNiagaraLightRendering=0` (`DefaultEngine.ini:28`) désactive globalement les lumières dynamiques des effets Niagara (sortilèges, feu du démon, impacts magiques) pour éviter un excès de bloom autour du phare — privant tous les sorts d'éclairage local en combat.
  2. `r.Lumen.TraceMeshSDFs=0` (`DefaultEngine.ini:11`) désactive le traçage Mesh SDF de Lumen alors que `r.GenerateMeshDistanceFields=True` (`ligne 9`) paie quand même le coût mémoire/GPU de génération des Distance Fields !
  3. Le pool de streaming textures est commenté à 1 150–1 530 Mo (`DefaultScalability.ini:104-116`), ce qui fait déborder les presets Low/Medium et oblige un pool à 1600/2000 Mo en High/Epic.
- **Impact sur le joueur** : Sorts magiques visuellement plats la nuit/en intérieur (pas de lumière projetée), VRAM gaspillée en Distance Fields si non utilisés par Lumen/ombres, et textures floues (« blotches ») sur GPU 6–8 Go en presets intermédiaires.
- **Correction recommandée** :
  - Réactiver `fx.EnableNiagaraLightRendering=1` sur High/Epic en corrigeant l'intensité du phare spécifiquement dans son système Niagara.
  - Auditer si `r.GenerateMeshDistanceFields=True` est requis (ex. Distance Field Shadows / eau / Niagara) ; sinon le désactiver pour économiser VRAM/GPU, ou activer `TraceMeshSDFs=1` en Epic.
  - Compresser/redimensionner les textures 4096 non critiques (PNJ secondaires, props) en 2048 ou Virtual Textures pour ramener le budget sous 1 000 Mo.
- **Difficulté / Priorité** : Faible à Moyenne / **P2**.
- **Méthode de validation** : `stat streaming`, `stat gpu`, captures comparatives avant/après (`docs/visual-review/GUIDE.md`) sur combat nocturne/ombre et sur profil VRAM 8 Go.

#### G3 — 🔵 Proposition : Upscaling temporel (TSR / DLSS / FSR) et préréglages de performance explicites dans l'UI
- **Fichier et lignes** : `game/Config/DefaultScalability.ini:1-116`, `game/Source/BrokenSky/UI/BSUISettings.h`.
- **Preuve du problème** : `DefaultScalability.ini` tune finement ombres, GI, distance d'affichage, feuillage et textures, mais ne configure pas explicitement `r.ScreenPercentage` / TSR (`r.AntiAliasingMethod=4`) par palier de qualité.
- **Impact sur le joueur** : Sur GPU milieu de gamme ou Steam Deck (explicitement mentionné dans `DefaultScalability.ini:109`), le rendu natif avec Lumen + VSM coûte cher en GPU.
- **Correction recommandée** : Exposer un curseur de résolution dynamique / TSR (Qualité 75 %, Équilibré 65 %, Performance 55 %) dans `BSUISettings` avec profil Steam Deck dédié.
- **Difficulté / Priorité** : Faible / **P2**.
- **Méthode de validation** : Comparaison FPS (`stat unit`) et netteté en mouvement (capture WebP animée) sur Low/Medium/High.

---

## 4. Feuille de route en 10 missions indépendantes

| # | Mission | Catégorie | Effort | Bénéfice joueur | Priorité |
|---|---|---|---|---|---|
| **M1** | **Persistance en ligne du Démon (`IBSNetHeroSection`)** : Enregistrer `UBSDemonSubsystem` sur `UBSNetRealm` pour sauvegarder `Stones` et l'état du Démon dans PostgreSQL. | 🔴 Bloquant | 0,5–1 j | Élevé (supprime une perte de progression réelle) | P0 |
| **M2** | **Déblocage du plafond 32 joueurs & alignement `MaxPlayers`** : Supprimer le clamp `32` dans `BSNetRealm.cpp:308`, synchroniser `RealmLimit` et `--limit` dans `service.py`, valider à 64–100 bots. | 🔴 Bloquant | 1–2 j | Élevé (capacité MMO réelle par royaume) | P0 |
| **M3** | **Durcissement & scalabilité de `server/accounts`** : Remplacer `ThreadingHTTPServer` et le pool DB non borné par workers bornés + `psycopg_pool`, throttler `UPDATE sessions.last_used` à 60 s. | 🟠 Important | 2–3 j | Élevé (stabilité login/sauvegarde sous pic) | P1 |
| **M4** | **Élimination des chargements synchrones (`LoadObject` / `LoadSynchronous`)** : Passer `BSWornComponent`, `BSDemonLook`, `BSNpcSubsystem` et `BSOdycerZone` en chargement asynchrone (`FStreamableManager`) + cache. | 🟠 Important | 2–3 j | Élevé (suppression des micro-freezes en ville/combat) | P1 |
| **M5** | **Optimisation rendu & VRAM (Niagara Lights + Distance Fields + TSR + Audit 4K)** : Réactiver `fx.EnableNiagaraLightRendering` sur High/Epic (corriger le phare), aligner `MeshDistanceFields`/`TraceMeshSDFs`, ajouter profils TSR et réduire les textures 4096 excessives. | 🟡 Amélioration | 2–3 j | Très élevé (sorts plus beaux + gain FPS/VRAM immédiat) | P1 |
| **M6** | **Échange joueur-à-joueur (P2P Trade) sécurisé** : Implémenter le protocole transactionnel serveur (`Offer/Lock/Confirm`) + sauvegarde atomique des deux héros + UI Slate. | 🔴 Bloquant | 5–7 j | Très élevé (pilier social & économique MMO) | P1 |
| **M7** | **Guildes multijoueur persistantes en base PostgreSQL** : Tables `guilds` / `guild_members`, API `/realm/guild/*`, invitations entre vrais joueurs, roster et rangs synchronisés. | 🟠 Important | 5–8 j | Très élevé (rétention sociale long terme) | P1 |
| **M8** | **Migration `FFastArraySerializer` pour inventaire & équipement visible** : Remplacer la réplication monolithique de `FBSNetBagState` et `TArray<FName> Shown` par delta-sérialisation. | 🟠 Important | 3–4 j | Moyen (réduit bande passante & lag en foule) | P2 |
| **M9** | **Cycle jour/nuit synchronisé serveur & météo légère** : Horloge partagée dans `BSGameState`, pilotage Soleil/SkyAtmosphere/Lanternes (`BSLanterns`) et 2 états météo via `BSLightSubsystem`. | 🟡 Amélioration | 3–5 j | Très élevé (immersion & identité visuelle) | P2 |
| **M10** | **Conversion de `L_Zone.umap` vers World Partition + HLOD & `DynamicModifiersOnly` NavMesh** : Découper la carte monolithique de 269 Mo pour diviser les temps de chargement (143 s → <20 s) et débloquer l'édition collaborative. | 🔴 Bloquant | 7–10 j | Très élevé (fin des chargements de 2 min + RAM) | P1 |

*(Note stratégique sur Odycer/Caldeira : avant d'investir davantage dans `BSOdycerMode` / `server/odycer/gateway.py`, il est recommandé de formaliser si le serveur dédié Unreal reste le serveur de production avec Odycer en SSO uniquement, afin d'éviter de dupliquer tout le gameplay dans deux moteurs.)*

---

## 5. Top 3 des missions au meilleur rapport Bénéfice Joueur / Effort

1. **M1 — Persistance en ligne du Démon (`IBSNetHeroSection`)** *(Effort : 0,5–1 j | Bénéfice : critique)*
   - Corrige un bug de perte de progression réelle sur serveur dédié en réutilisant exactement le pattern déjà en place pour `BSRuneSubsystem` et `BSTravelSubsystem` (~50 lignes de C++).

2. **M5 — Optimisation rendu & VRAM (Niagara Lights, TSR, audit textures 4K & MeshSDF)** *(Effort : 2–3 j | Bénéfice : immédiatement visible à chaque seconde de jeu)*
   - Rend les combats magiques nettement plus spectaculaires (lumières dynamiques des sorts), élimine le flou de texture sur cartes 6–8 Go et offre un gain direct de FPS via TSR sur configurations modestes/Steam Deck sans toucher au gameplay.

3. **M4 — Élimination des chargements synchrones (`LoadObject` / `LoadSynchronous`)** *(Effort : 2–3 j | Bénéfice : fluidité ressentie partout)*
   - Supprime les micro-freezes sur le Game Thread à l'approche d'autres joueurs en armure, des PNJ et du Démon, transformant immédiatement la sensation de fluidité en zone peuplée.
