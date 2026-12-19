# Spec — Réputation de factions dans le profil Broken Sky / Odycer

> **Statut : non implémentée.** Cette spec corrige le catalogue initial, qui classait la réputation de factions en « faible effort ». Le stockage serveur est prêt, mais aucun opcode de fil n'est câblé et le montage est derrière un flag expérimental. Aucune route passerelle ni panneau client n'existe encore.

## 1. Ce qui existe déjà

### Moteur — `src/game/faction_system.zig`

Carte en mémoire `faction_id -> entity_id -> i32`, bornée à 256 entrées par snapshot. `getReputation`, `setReputation`, `modifyReputation`, `prepareRewardSnapshot` et publications préparées qui n'écrivent jamais sans verrou monde/faction. Identifiants validés (UTF-8, 1..128 octets, sans octet nul, jamais « neutral »).

### Catalogue — `src/game/faction_catalog.zig`

Entrées `id`, `name`, `description`, `initial_standing`, `allies`, `enemies`. `lookup` et `relation` (allié / ennemi). Aucun catalogue JSON authoré pour le profil `sky`.

### Persistance — `src/game/character_persistence.zig`

`loadFactionReputationsForMount` et `saveFactionReputationsAtRef` écrivent `character_faction_reputation(character_id, faction_id, reputation)` sous les mêmes gardes de révision que le personnage (`CharacterRevisionConflict`, `CharacterExternalHeadConflict`, `CharacterWritePendingCatchup`). Migrations `migration_095_character_faction_reputation.sql` et `migration_096_faction_checkpoint.sql` présentes, reçus de checkpoint immuables.

### Montage — `src/networking/server.zig:4713-4726`

La lecture des réputations au montage est derrière `UO_FACTION_MOUNT_EXPERIMENTAL` (`temporalMountOptIn`). Sans ce flag, `faction_rows` / `faction_view` restent `null`.

## 2. Le blocage réel

1. Aucun opcode câblé. `standing_sync = 240` est déclaré dans `src/core/core_types.zig:439` sous « Reputation (240-249) », mais aucun fichier ne le référence. `broken_sky.zig` intercepte les opcodes de groupe (`188`, `210`, `211`, `212`) sans branche réputation, donc `standing_sync` tombe dans le `else => return true` fail-closed.
2. Montage expérimental. Sans `UO_FACTION_MOUNT_EXPERIMENTAL=1`, les réputations ne sont pas chargées au montage.
3. Aucun chemin passerelle ni client. `server/odycer/gateway.py` et `world.py` n'exposent pas de route `/uo/factions`, et `BSOdycerMode.cpp` / `BSOdycerHUD.cpp` n'ont aucun panneau de réputation.

## 3. Décision produit requise

Le profil `sky` n'a aucun catalogue de factions authoré. Il faut choisir les factions de Dawnglade et leurs réputations initiales. Proposition minimale à valider :

| `faction_id` | Nom | `initial_standing` |
| --- | --- | ---: |
| `dawnglade_settlers` | Villageois de Dawnglade (Hegga, Maera, Reeves) | 100 |
| `driftstone_cult` | Culte des Driftstones | -100 |

La quête d'accueil de Reeves peut récompenser de la réputation `dawnglade_settlers`, ce qui donne une donnée réelle à afficher dès la première heure de jeu.

## 4. Découpage

1. **Phase serveur (lecture seule)** : exposer un snapshot de réputation via `standing_sync` (240), fail-closed dans `broken_sky.zig` pour un personnage admis et lié au monde, et charger les réputations au montage pour le profil `sky` sans flag expérimental. Test unitaire Zig.
2. **Phase passerelle** : route `/uo/factions` (lecture seule, `session` opaque) qui décode le snapshot en JSON. Tests `test_world.py`.
3. **Phase client** : panneau Slate compact dans `BSOdycerHUD.cpp` affichant factions et réputations, alimenté par polling. Textes en `TEXT()` brut comme le panneau de groupe.
4. **Validation** : banc deux comptes TLS (isolation par personnage, lecture seule), revue visuelle du panneau.

## 5. Critères d'acceptation

- Le client ne reçoit que la réputation de son propre personnage, jamais celle d'autrui.
- Aucune écriture client, aucune route d'écriture. Lecture seule tant qu'aucun producteur durable n'est branché.
- `standing_sync` reste refusé par `broken_sky.zig` tant que le personnage n'est pas admis et lié au monde (`vates_carte`, `private_instance == 0`).
- `zig build test-character-cycle build-server` et `python -B -m unittest server.odycer.test_world` verts.
- Aucun changement de `CharacterRevisionConflict` (statut `2`) ni `CharacterExternalHeadConflict` (statut `3`).

## 6. Hors périmètre

Écriture de réputation pilotée par quêtes, guerre de territoires (`faction_territory_war_engine.zig`), PNJ awareness, donjons instanciés, renommage des identifiants de monde.
