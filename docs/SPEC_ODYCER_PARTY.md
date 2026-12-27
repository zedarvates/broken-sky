# Spec — Groupes (party) dans le profil Broken Sky / Odycer

> **Statut : phases 1 à 4 implémentées.** Phase 4 validée par banc de fil deux comptes TLS (`f29d6e4`, preuve `docs/evidence/party_e2e_proof.json`) puis revue visuelle à deux clients UE le 20 décembre (voir `ODYCER_FULL_AUTHORITY.md` §11). Cette spec corrige l'ordre du catalogue initial : la réputation de factions paraissait « faible effort », mais elle n'a **aucun opcode** et son montage est derrière `UO_FACTION_MOUNT_EXPERIMENTAL` (`server.zig:4713-4726`). Les groupes ont déjà un protocole et des handlers. On commence donc par les groupes.

## 1. Ce qui existe déjà (preuves fichier par fichier)

### Protocole — `src/core/core_types.zig`

| Opcode | Nom | Charge utile |
| ---: | --- | --- |
| `188` | `party_invite` | `!Q` identifiant joueur cible |
| `210` | `party_accept` | vide |
| `211` | `party_leave` | vide |
| `212` | `party_update` | requête vide ; réponse `party_update` |
| `213` | `party_kick` | dédié au leader |
| `214` / `215` | `party_role_assign` / `party_loot_method` | rôles / butin |
| `301`, `303`, `305` | `party_invite_notify`, `party_member_join_notify`, `party_member_leave_notify` | notifications serveur |

### Dispatch Zig — `src/networking/protocol.zig:280-283`

`party_invite` → `entity_handler.handlePartyInvite`, `party_update` → `handlePartySnapshot`, `party_accept` → `handlePartyAccept`. `party_leave` → `handlePartyLeave`.

### Handlers — `src/networking/handlers/entity.zig:6441-6523`

- `handlePartySnapshot` : payload vide, `requireAuth`, puis `party_system.sendSnapshot(viewer)`.
- `handlePartyInvite` : payload **8 octets** big-endian, refus si cible absente ou égale à soi ; crée le groupe si l'inviteur n'en a pas.
- `handlePartyAccept` / `handlePartyLeave` : payload vide.
- Refus joueur (Warion) : `party.full`, `party.no_invite`, `party.locked`, `party.not_leader`, `party.already_joined` (`entity.zig:6460-6472`).

### Snapshot — `src/game/party_system.zig:747-791`

`party_update` (212), taille `31 + 30 × membres`, max 5 :

- `buf[0] = 1`, `buf[1..9]` révision `u64 BE`, `buf[9..17]` spectateur `u64 BE` ;
- `buf[17..21]` ID groupe `u32 BE`, `buf[21..29]` leader `u64 BE`, `buf[29]` droits (bit 7 = leader, bit 3 = soigneur), `buf[30]` nombre de membres ;
- chaque enregistrement de 30 octets : ID membre `u64 BE`, rôle, drapeaux (1 en ligne, 2 PV, 4 position, 8 vivant), puis PV courant/max `u32 BE` et position `3 × f32` BE.

## 2. Le blocage réel

`src/networking/handlers/broken_sky.zig:84-191` intercepte tous les messages. Sa branche `else => return true` (ligne 190) **avale** tout opcode non listé — donc `188`, `210`, `211`, `212`, `213` n'atteignent jamais `protocol.zig` dans le profil `sky`.

Correction minimale, fail-closed :

1. Ajouter les opcodes de groupe à la liste `return false` de `intercept`, **après** `gateEconomicPacket(stream, registration, message, packet_bytes)` et vérification `requireSelectedCharacter` + adhésion au monde confirmée (`world_memberships.playerRosterScope`, `world == .vates_carte`, `private_instance == 0`).
2. Ne pas autoriser `party_role_assign` ni `party_loot_method` dans un premier temps : ces droits restent bloqués tant que l'UI ne les expose pas.
3. Aucune modification de `CharacterExternalHeadConflict` ni des écritures durables.

## 3. Passerelle — `server/odycer/gateway.py`

`Gateway.paths` (`142-144`) et `Link.dispatch` (méthode autour de `120-138`) reçoivent quatre routes :

| Route | Champs | Opcode envoyé |
| --- | --- | --- |
| `/uo/party/invite` | `session`, `hero` (ID joueur cible, décimal) | `188` + `!Q` |
| `/uo/party/accept` | `session` | `210` vide |
| `/uo/party/leave` | `session` | `211` vide |
| `/uo/party` | `session` | `212` vide → réponse `212` décodée |

Règles conservées : `ask` entier vérifié, `session` opaque, verrou par lien, expiration 60 s, aucune coordonnée ni vitesse envoyée par le client. Le snapshot est décodé en JSON avec `revision`, `group`, `leader`, `rights`, `count`, `members[]` (id, role, flags, hp, hp_max, position). La passerelle ne prend **aucune** décision d'appartenance.

## 4. Client Unreal — C++ uniquement

`game/Source/BrokenSky/Net/BSOdycerHUD.cpp` / `.h` : un panneau compact, alimenté par polling de `/uo/party`, affichant leader, membres en ligne, PV et présence. Aucune logique locale d'invitation : les boutons envoient les routes de la passerelle. `SBSHudParty.cpp` reste le chemin realm, non modifié.

Textes : nouvelles chaînes `BSLOC` à ajouter dans `game/Loc/<culture>/code_ui.json` pour toutes les cultures livrées (11 depuis lang-003, 19 décembre 2026), puis `loc.py build` (UE 5.9) pour régénérer manifest/archives/`.locres`.

## 5. Découpage

1. **Phase serveur** : pass-through fail-closed dans `broken_sky.zig` + test unitaire `test-character-cycle`.
2. **Phase passerelle** : 4 routes + tests dans `server/odycer/test_world.py` (deux comptes jetables, invitation, acceptation, snapshot, départ).
3. **Phase client** : panneau Slate et localisation.
4. **Validation** : deux clients TLS, scénario `/uo/party`, revue visuelle avec baseline dédiée.

## 6. Critères d'acceptation

- Un membre voit le leader, la liste, les PV et la présence confirmés par Zig ; aucun client ne peut s'auto-ajouter.
- Refus serveur (`party.full`, `party.no_invite`, `party.locked`, `party.not_leader`) remontés sans contournement.
- Le profil `sky` continue de refuser tout ce qui n'est pas explicitement autorisé.
- `zig build test-character-cycle build-server` et `python -B -m unittest server.odycer.test_world` verts.
- Aucun changement de `CharacterRevisionConflict` (statut `2`) ni `CharacterExternalHeadConflict` (statut `3`).

## 7. Hors périmètre

Réputation de factions, trade/enchères, donjons instanciés (`private_instance == 0` reste verrouillé), renommage des identifiants de monde (voir `ROADMAP_WORLD_IDENTIFIERS.md`).
