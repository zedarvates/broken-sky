# Spec — Réputation de factions dans le profil Broken Sky / Odycer

> **Statut : serveur, passerelle et client (lecture seule) implémentés et validés.** Consolidation F: terminée (voir §4). `standing_sync` (240) envoie l'adhésion à une seule faction, pas la liste multi-factions supposée au départ. Revue visuelle à deux clients UE faite le 20 décembre (panneau faction : `faction_outlaw` −1500 contre `neutral` 0). Reste : une route passerelle de join si le join depuis le client UE est souhaité.

## 1. Ce qui existe déjà

### Moteur — `src/game/faction_system.zig`

Carte en mémoire `faction_id -> entity_id -> i32`, bornée à 256 entrées par snapshot. `getReputation`, `setReputation`, `modifyReputation`, `prepareRewardSnapshot` et publications préparées qui n'écrivent jamais sans verrou monde/faction. Identifiants validés (UTF-8, 1..128 octets, sans octet nul, jamais « neutral »).

### Catalogue — `src/game/faction_catalog.zig`

Entrées `id`, `name`, `description`, `initial_standing`, `allies`, `enemies`. `lookup` et `relation` (allié / ennemi). Catalogue Dawnglade : `templates/guilds/broken_sky_factions.json`.

### Persistance — `src/game/character_persistence.zig`

`loadFactionReputationsForMount` et `saveFactionReputationsAtRef` écrivent `character_faction_reputation(character_id, faction_id, reputation)` sous les mêmes gardes de révision que le personnage (`CharacterRevisionConflict`, `CharacterExternalHeadConflict`, `CharacterWritePendingCatchup`). Migrations `migration_095_character_faction_reputation.sql` et `migration_096_faction_checkpoint.sql` présentes, reçus de checkpoint immuables.

### Montage — `src/networking/server.zig:4713-4726`

La lecture des réputations au montage est derrière `UO_FACTION_MOUNT_EXPERIMENTAL` (`temporalMountOptIn`). Sans ce flag, `faction_rows` / `faction_view` restent `null`.

## 2. Ce qui est câblé côté serveur (consolidé dans F:)

1. `standing_sync` (240) est émis par `shop.zig sendSelectedFactionSync` à la sélection du personnage (`entity.zig:2180`) et après un changement de faction. Format `[1B len][faction UTF-8][4B standing i32 BE][name UTF-8]`, soit l'adhésion à une seule faction (`PlayerComponent.factionId()`), pas la liste des réputations. Le standing vient de `server.faction_system.getReputation`.
2. `catalog_factions.zig` : commande `/faction list / info / join`, dispatchée depuis la branche `chat_message` de `protocol.zig`. Le join écrit `characters.faction_id` via les gardes de transaction (`requireDurablePostgresCommit`, `guardCharacterAtRef`).
3. Catalogue Dawnglade : `templates/guilds/broken_sky_factions.json`, chargé quand `UO_BROKEN_SKY=1` (sinon `templates/guilds/factions.json`).

## 3. Catalogue Dawnglade (décision prise)

Le catalogue est créé dans `templates/guilds/broken_sky_factions.json` :

| `faction_id` | Nom | `initial_standing` |
| --- | --- | ---: |
| `dawnglade_settlers` | Villageois de Dawnglade (Hegga, Maera, Reeves) | 100 |
| `driftstone_cult` | Culte des Driftstones | -100 |

La quête d'accueil de Reeves peut récompenser de la réputation `dawnglade_settlers`, ce qui donnera une donnée réelle à afficher dès la première heure de jeu.

## 4. Découpage

1. **Phase serveur** : faite et consolidée dans F: — moteur + catalogue Dawnglade (`8941627ee`), `factionId`/`custom_faction` + `sendSelectedFactionSync` réel (`a021d9bc2`), alignement `main.zig` (`ea9dbefa3`), couche persistance/gardes (`9807abf72`), `/faction` + dispatch chat (`0498e64cc`), reste du worktree serveur (`011210c2c`).
2. **Phase passerelle** : faite — `/uo/faction` lecture seule (`25cde26`).
3. **Phase client** : faite — panneau `F` (`c00d4df`), à recompiler et revoir visuellement.
4. **Validation** : banc de fil et revue visuelle à deux clients UE faits (20 décembre, voir `ODYCER_FULL_AUTHORITY.md` §11). Une route passerelle `/uo/faction/join` reste à spécifier si le join depuis le client UE est souhaité.

## 5. Critères d'acceptation

- Le client ne reçoit que la réputation de son propre personnage, jamais celle d'autrui.
- Le panneau client reste en lecture seule. Le join passe par la commande serveur `/faction join`, gardée par les verrous de persistance.
- `standing_sync` reste refusé par `broken_sky.zig` tant que le personnage n'est pas admis et lié au monde (`vates_carte`, `private_instance == 0`).
- `zig build test-character-cycle build-server` et `python -B -m unittest server.odycer.test_world` verts.
- Aucun changement de `CharacterRevisionConflict` (statut `2`) ni `CharacterExternalHeadConflict` (statut `3`).

## 6. Hors périmètre

Écriture de réputation pilotée par quêtes, guerre de territoires (`faction_territory_war_engine.zig`), PNJ awareness, donjons instanciés, renommage des identifiants de monde.
