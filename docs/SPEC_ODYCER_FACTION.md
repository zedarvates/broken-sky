# Spec — Réputation de factions dans le profil Broken Sky / Odycer

> **Statut : passerelle + client (lecture seule) implémentés — `25cde26`, `c00d4df`.** Correction : `standing_sync` (240) est déjà câblé côté serveur Zig, mais non commité dans F:. Il envoie l'adhésion à une seule faction, pas la liste multi-factions supposée au départ. La consolidation de F: reste à faire.

## 1. Ce qui existe déjà

### Moteur — `src/game/faction_system.zig`

Carte en mémoire `faction_id -> entity_id -> i32`, bornée à 256 entrées par snapshot. `getReputation`, `setReputation`, `modifyReputation`, `prepareRewardSnapshot` et publications préparées qui n'écrivent jamais sans verrou monde/faction. Identifiants validés (UTF-8, 1..128 octets, sans octet nul, jamais « neutral »).

### Catalogue — `src/game/faction_catalog.zig`

Entrées `id`, `name`, `description`, `initial_standing`, `allies`, `enemies`. `lookup` et `relation` (allié / ennemi). Aucun catalogue JSON authoré pour le profil `sky`.

### Persistance — `src/game/character_persistence.zig`

`loadFactionReputationsForMount` et `saveFactionReputationsAtRef` écrivent `character_faction_reputation(character_id, faction_id, reputation)` sous les mêmes gardes de révision que le personnage (`CharacterRevisionConflict`, `CharacterExternalHeadConflict`, `CharacterWritePendingCatchup`). Migrations `migration_095_character_faction_reputation.sql` et `migration_096_faction_checkpoint.sql` présentes, reçus de checkpoint immuables.

### Montage — `src/networking/server.zig:4713-4726`

La lecture des réputations au montage est derrière `UO_FACTION_MOUNT_EXPERIMENTAL` (`temporalMountOptIn`). Sans ce flag, `faction_rows` / `faction_view` restent `null`.

## 2. Ce qui est déjà câblé (non commité dans F:)

1. `standing_sync` (240) est émis par `shop.zig sendSelectedFactionSync` à la sélection du personnage (`entity.zig:2180`) et après un changement de faction. Format `[1B len][faction UTF-8][4B standing i32 BE][name UTF-8]`, soit l'adhésion à une seule faction (`PlayerComponent.factionId()`), pas la liste des réputations.
2. `catalog_factions.zig` (non suivi) : commande `/faction list / info / join`. Le join écrit `characters.faction_id` (durable, versionné).
3. Ce travail est non commité et mélangé à un changeset énorme dans F: (`protocol.zig` +829, `entity.zig` +4484 lignes non commitées). La consolidation est l'étape critique restante.

## 3. Décision produit requise

Le profil `sky` n'a aucun catalogue de factions authoré. Il faut choisir les factions de Dawnglade et leurs réputations initiales. Proposition minimale à valider :

| `faction_id` | Nom | `initial_standing` |
| --- | --- | ---: |
| `dawnglade_settlers` | Villageois de Dawnglade (Hegga, Maera, Reeves) | 100 |
| `driftstone_cult` | Culte des Driftstones | -100 |

La quête d'accueil de Reeves peut récompenser de la réputation `dawnglade_settlers`, ce qui donne une donnée réelle à afficher dès la première heure de jeu.

## 4. Découpage

1. **Phase serveur** : déjà codée (non commitée) dans F:. Consolider — committer `faction_system.zig`, `faction_catalog.zig`, `catalog_factions.zig` et les extraits faction de `shop.zig` / `entity.zig`.
2. **Phase passerelle** : faite — `/uo/faction` lecture seule (`25cde26`).
3. **Phase client** : faite — panneau `F` (`c00d4df`).
4. **Validation** : banc de fil + revue visuelle, une fois F: consolidé.

## 5. Critères d'acceptation

- Le client ne reçoit que la réputation de son propre personnage, jamais celle d'autrui.
- Aucune écriture client, aucune route d'écriture. Lecture seule tant qu'aucun producteur durable n'est branché.
- `standing_sync` reste refusé par `broken_sky.zig` tant que le personnage n'est pas admis et lié au monde (`vates_carte`, `private_instance == 0`).
- `zig build test-character-cycle build-server` et `python -B -m unittest server.odycer.test_world` verts.
- Aucun changement de `CharacterRevisionConflict` (statut `2`) ni `CharacterExternalHeadConflict` (statut `3`).

## 6. Hors périmètre

Écriture de réputation pilotée par quêtes, guerre de territoires (`faction_territory_war_engine.zig`), PNJ awareness, donjons instanciés, renommage des identifiants de monde.
