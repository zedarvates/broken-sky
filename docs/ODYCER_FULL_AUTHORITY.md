# Topo — Broken Sky ↔ Ultimate Odycer en mode full authoritative

> Guide de reprise. Il décrit **ce qui existe aujourd'hui**, comment les pièces se relient, et comment reproduire l'intégration avec un autre projet. Ce n'est pas une promesse : le mode est authoritative sur une **tranche étroite** du jeu, pas sur le jeu entier.

---

## 1. Le périmètre réel

Le jeu Broken Sky (UE 5.9, C++) garde ses deux chemins historiques : solo et realm. Le chemin Odycer est **expérimental** : une connexion TLS par joueur vers un serveur Zig dédié, via une passerelle HTTP locale (`server/odycer/`). Le dépôt public **ne contient pas le serveur Zig** ; un build compatible est fourni séparément ([ODYCER_AUTHORITY.md](ODYCER_AUTHORITY.md#L1-L6)).

Le profil `broken_sky_west` du serveur Zig est l'adaptateur de protocole : `src/networking/handlers/broken_sky.zig`. Il verrouille un monde unique (`vates_carte` → `/Game/BrokenSky/Maps/L_Zone`), `private_instance == 0`, TLS obligatoire et grille de collision SHA-256.

## 2. Cartographie

```text
Unreal 5.9 (C++, Source/BrokenSky)
        │  opcodes TLS (1,13,20,22,31,40,50,70,580,587…)
        ▼
accounts gateway  server/odycer/bridge.py + world.py
        │  routes /uo/* (JSON, session opaque, ask entier)
        ▼
Zig LoginServer  →  auth, JWT        (port dédié)
Zig GameServer   →  monde, persistance (TLS,DB_SQLITE_FALLBACK_PATH)
        │
        ├── broken_sky.zig      contrat réseau, garde-fous
        ├── broken_sky_zone.zig grille 533×443, pas 50 cm, empreinte
        ├── character_wire.zig  tracé sha256_v2, statuts de refus
        └── mount_prefetch.zig  lecture durable hors boucle tick
```

Le client n'envoie que des **intentions** : direction `dx/dz` (-1..1), action, numéro de séquence. Il n'envoie jamais de position absolue, de vitesse, de temps écoulé, de hauteur de sol ni de drapeau de collision ([ODYCER_AUTHORITY.md](ODYCER_AUTHORITY.md#L59-L68), [ODYCER_ZONE.md](ODYCER_ZONE.md#L3-L6)).

## 3. Frontière d'autorité — l'état réel

| Domaine | Décidé par Zig aujourd'hui | Pas encore authoritative |
| --- | --- | --- |
| Identité | LoginServer + manifest + personnage possédé | races, apparence, tenues alternatives |
| Monde | `vates_carte`, grille Dawnglade, passage de chaque arête | obstacles dynamiques, étages, carte entière |
| Mouvement | direction + temps + position finale, collision, dénivelé | marche/jump/nage/monture/vol + prédiction-correction visuelle |
| Présence | roster filtré, positions, départ | interpolation L_Zone validée, apparence/équipement pilotés serveur |
| PNJ | 2 contacts statiques (Hegga, Maera), dialogue vérifié | roster étendu, navigation, IA |
| Créatures | 3 Driftstones, poursuite/retour/soin/remplacement | errance, contournement, autres camps |
| Combat | 5 compétences, dégâts, mort, retour | autres compétences, animations, capacités ennemies |
| Loot/économie | butin, équipement, nourriture, boutique Alder | autres tables, marchands, commerce joueur |
| Quêtes | quête d'accueil, 2 points d'interaction, niveaux | autres objectifs, reprises et checkpoints interrompus |
| Sauvegarde | personnages et journaux UO, écritures versionnées | vérification complète des migrations après crash |

Source : table « What owns each decision? » dans [ODYCER_AUTHORITY.md](ODYCER_AUTHORITY.md#L8-L21). **Conclusion : dire « full authoritative » aujourd'hui serait faux.** Le serveur est authoritative sur la tranche testée, pas sur le jeu.

## 4. Conditions de démarrage

1. Build Zig compatible, avec `UO_BROKEN_SKY=1` **dans le seul processus GameServer**.
2. PostgreSQL isolé, `fsync=on`, `synchronous_commit=on`, base jetable.
3. TLS privé : certificat, clé, `manifest_hash` 32 octets acceptable par le client.
4. Grille exportée d'UE 5.9 : `broken_sky_zone.json` (version 1, map `/Game/BrokenSky/Maps/L_Zone`, pas 50 cm, 533×443, 236 119 cases). Sa empreinte de fichier est fournie par `UO_BROKEN_SKY_ZONE_SHA256` ; c'est elle que le client doit renvoyer.
5. Passerelle : `BS_ODYCER_GAME_HOST`, `BS_ODYCER_GAME_PORT`, `BS_ODYCER_WORLD_MANIFEST` (64 hex). Sans manifest, les routes `/uo/*` sont désactivées.
6. Profil de données : `UO_GAME_TEMPLATE=broken_sky_west`, addon `sky_west.json`, kits/creatures/boutique exportés du jeu.
7. Sidecar stable hors dépôt (`DB_SQLITE_FALLBACK_PATH`) ; jamais de modification PostgreSQL directe pendant qu'un sidecar détient une tête `(generation, revision)` antérieure — sinon `CharacterExternalHeadConflict` (statut `3`).

La procédure d'export et de vérification est dans [ODYCER_ZONE.md](ODYCER_ZONE.md#L8-L102).

## 5. Contrat de fil (résumé)

| Opcode | Rôle | Détail important |
| ---: | --- | --- |
| `1`/`2` | handshake | version `1.0.0`, JWT, `manifest_hash` |
| `10`/`11` | login | LoginServer |
| `13`/`14` | authenticate | admission GameServer (après `95`) |
| `20` | character_create | kits de classe |
| `22` | character_select | 8 o legacy ou 41 o `sha256_v2` (ID, version `2`, SHA-256) |
| `23` | character_list | personnages possédés |
| `31` | movement_request | layout `5` = PV + `level/xp/xp_to_next/max_level` |
| `40`/`44` | attack / combat_result | Hew, loot, Quick Shot, Dawn Spark, Twin Cut, Rune Bolt |
| `50`/`51` | inventory / inventory_update | `00 05` sac, `0xe1` équipement, `0xe2` nourriture, `0xe3` boutique |
| `70` | interact_request | Hegga / Maera |
| `248` | server_status_request | sonde population/version |
| `580` | world_spawn_select | allowlist `vates_carte`, liée au nonce |
| `587` | player_roster | présence bornée + accusé |

Refus `character_select` sur 9 octets : `1` générique, `2` révision/rattrapage, `3` tête externe/quarantaine, `4` handoff expiré, `5` grille incompatible. Le statut `5` est renvoyé **avant** tout bail de persistance ([WEST_FIELD.md](/F:/w/bench-xp-conv-20261217/Development/Backend/Servers/zig-server-v2/docs/WEST_FIELD.md#L25-L42)).

## 6. Déroulé d'une session

1. `/uo/login` → session opaque ; vérifier `ask` et `ok` à chaque appel.
2. `/uo/heroes`, `/uo/create` si besoin.
3. `/uo/enter` avec `zone` = empreinte de la grille. Zig compare avec son propre hash, accuse l'opcode `22`, puis seulement applique propriété, bail et reprise.
4. `/uo/input` avec une séquence croissante. Zig renvoie snapshot + `blocked`. Le client recale son affichage sur la position confirmée, même quand le mouvement est refusé.
5. `/uo/quest`, `/uo/inventory`, `/uo/equipment`, `/uo/consume`, `/uo/shop` avec des séquences séparées.
6. Deux clients, comptes jetables, héros différents : tester la présence croisée et l'isolation des journaux.
7. `/uo/logout`, arrêt propre du GameServer, redémarrage, re-vérification des états persistés.

Le guide de lancement des deux clients est dans [ODYCER_ZONE.md](ODYCER_ZONE.md#L123-L160).

## 7. Portes de vérification

- `python -B -m unittest server.odycer.test_shop server.odycer.test_catalog server.odycer.test_inventory server.odycer.test_world server.odycer.test_gateway server.odycer.test_bridge`
- `zig build test-character-cycle build-server` sur le dépôt Zig compatible.
- Banc 265 XP : `PASS`, preuve dans [bench_xp_conv_proof.json](evidence/bench_xp_conv_proof.json) (265 XP → niveau 3, 15 XP, 140/140 PV, reconnexion, 0 conflit).
- Banc prefetch 43 octets : `PASS`, preuve dans [prefetch_43b_proof.json](evidence/prefetch_43b_proof.json) (`claim_ref_ns` 4 928 200 ns → 9 000 ns, 1 `MOUNT_PREFETCH`, 0 conflit).
- Groupes (party) : banc de fil deux comptes TLS `PASS`, preuve dans [party_e2e_proof.json](evidence/party_e2e_proof.json) (invitation, acceptation, snapshot partagé, départ, auto-invitation refusée, 0 conflit).
- Banc de grille : route de 387 traversées, arrêt devant l'obstacle ouest, récompense unique, second dépôt refusé, positions conservées après redémarrage ([ODYCER_ZONE.md](ODYCER_ZONE.md#L202-L245)).
- Localisation : `lang_check.py` → `clean`, `loc.py check` → tous les textes traduits, 6 `.locres` régénérés.
- Visuel : revue avant/après milestone selon `docs/visual-review/GUIDE.md`. Non faite pour la dernière milestone.

## 8. Reproduire avec un autre projet — recette générique

1. **Choisir le serveur d'autorité.** Un processus TLS dédié, un profil activé par variable d'environnement, jamais par le client.
2. **Définir une frontière d'autorité écrite.** Une table « qui décide quoi » avec une colonne « reste à faire ». C'est le document le plus utile : il empêche de croire que le mode est complet.
3. **Export géométrique hors ligne.** Depuis le moteur, produire une grille versionnée avec : identifiant de niveau, pas, origine, hauteurs, arêtes franchissables, empreinte SHA-256. Vérifier que deux exports indépendants donnent les mêmes octets. Le client ne fournit jamais sol ni collision.
4. **Lier la session à l'empreinte.** Le client envoie le hash à l'admission ; le serveur compare avant tout montage de personnage. Refus fail-closed.
5. **N'envoyer que des intentions.** Pas de coordonnées, pas de vitesse, pas de temps. Séquence croissante par canal (mouvement, interaction, objet).
6. **Persistance versionnée.** Écritures avec `(generation, revision)` ; conflits explicites, jamais de contournement ; sidecar hors ligne cohérent.
7. **Roster borné et filtré.** Le client ne voit que les pairs Authorisés dans le même monde.
8. **Tester avec deux clients jetables.** Vérifier la ligne finale, les erreurs, chaque image, puis redémarrer et revérifier la base.
9. **Documenter les écarts.** Chaque capacité serveur non utilisée doit être listée, avec une invite d'intégration copiable (`docs/visual-review/PROMPTS.md`).

Pièges observés ici : noms de monde hérités du lore ([roadmap de renommage](/F:/_Serv%20ULtimate%20Od/Development/Backend/Servers/zig-server-v2/docs/ROADMAP_WORLD_IDENTIFIERS.md)), hash de fichier vs hash interne du JSON, `broken_sky.zig` non suivi sur une branche, bancs couplés à un harness Python au lieu du client réel.

## 9. État du fil à ce jour

- Banc 265 XP : terminé et prouvé.
- Documentation opcodes / statuts / prefetch : synchronisée.
- Extension `MountPrefetch` aux paquets 43 octets : compilée, testée et mesurée (4,93 ms → 0,009 ms) ; gain **à l'échelle multi-clients pas mesuré** (deux sessions simultanées sur le même compte refusées par ce build).
- Localisation : 11 cultures, `.locres` rebuildés (domaine d'un autre agent, non touché ici).
- Règles agent : client C++ uniquement, max 2 worktrees, pas de toucher aux fichiers d'un autre agent.
- **Groupes (party)** : implémenté de bout en bout. Serveur `7c29e85c1`, passerelle `7d2bcb1`, client `2a56905`, spec `SPEC_ODYCER_PARTY.md`. Banc de fil deux comptes TLS `PASS` (`f29d6e4`, preuve `evidence/party_e2e_proof.json`). Revue visuelle à deux clients UE faite le 20 décembre (voir §11).
- **Réputation de factions** : serveur, passerelle et client (lecture seule) implémentés et validés. Serveur consolidé dans F: : moteur + catalogue Dawnglade `dawnglade_settlers`/`driftstone_cult` (`8941627ee`), `factionId`/`custom_faction` + `standing_sync` réel (`a021d9bc2`, `ea9dbefa3`), couche persistance/gardes (`9807abf72`), `/faction list/info/join` + dispatch chat (`0498e64cc`), reste du worktree serveur (`011210c2c`). Passerelle `/uo/faction` (`25cde26`) avec correctif de capture pendant `enter` (`46d60c2`), panneau client `F` (`c00d4df`). Revue visuelle à deux clients UE faite le 20 décembre (§11). Reste : route de join côté passerelle si souhaitée.

---

## 10. Visual review — 19 December 2026

Purpose: verify that the rebuilt localization and the Zig contract work did not change the rendered game. This is technical verification, not player approval.

- Command: `pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt` with `BROKEN_SKY_ENGINE=C:\Program Files\Epic Games\UE_5.9`.
- Result: exit `0`, self-quit `True`, `script ran to its end: True`, `0` error lines, `3` fresh PNGs (`smoke_01_walked`, `smoke_02_riding`, `smoke_03_jump`), 63 s.
- Evidence: `builds/visual/odycer-full-authority/smoke-v01/` (shots and log). Archived pre-run shots and log: `builds/visual/pre_smoke_20261219/`.
- Static pairs: `builds/visual/odycer-full-authority/review-smoke_01_walked/`, `review-smoke_02_riding/`, `review-smoke_03_jump/` (generated with Miniconda Python because the default interpreter lacks `beautifulsoup4`). Each contains `pair.png`, both full views, `change.webp`, `index.html` and `record.json` with SHA-256 of both inputs.
- Observation: the three scenes are visually near-identical. Minor differences appear in the bottom-right quick icons and minimap detail. The archived baseline revision is unknown, so those differences cannot be attributed to this work; they may come from other agents' UI edits.
- Gap: smoke covers movement only. The 16 translated strings belong to the Odycer account/login screen, for which no timed shot scenario exists and no baseline was captured. The visible delta of this milestone is therefore **not demonstrated**.
- Separate check: `lang_switch.txt` started in English and resolved the first language checks correctly (en → ru → es-ES), confirming the rebuilt `.locres` works. It then failed at its final step: after two `BSLanguage next` calls the test expects English but the six-culture cycle yields es-ES (`BSLanguageExpect: NO` and `BSTextLookup: NO` in the log). This looks like a stale test expectation, not a regression from this work; the file belongs to the localization domain and was left untouched.


---

## 11. Visual review — party and faction panels, two UE clients — 20 December 2026

Purpose: verify the Slate party panel (`P`) and faction panel (`F`), and the gateway `/uo/faction` capture, with two real Unreal 5.9 clients instead of Python wire clients.

- Build: `BrokenSkyEditor Win64 Development` succeeded. `BSOdycerMode` gained a development probe (`-BSOdycerPartyProbe=1|2`) that drives both panels without a keyboard and requests frames with `FScreenshotRequest`.
- Setup: isolated PostgreSQL 18, native Zig server (`broken_sky_west`, West Field grid `27b6…`), gateway `server/odycer/gateway.py` served over HTTP on 127.0.0.1:7700, disposable accounts `visparty_a` / `visparty_b`, fresh heroes `VispolA` (id 5) and `VispolB` (id 6). Hero 5 carried `faction_id = faction_outlaw` (standing −1500) set offline before the run; hero 6 stayed `neutral`.
- Run: two offscreen D3D12 clients at 1280×720, `-BSOdycerWestField -BSOdycerPartyProbe=1|2`; both exited 0.
- Evidence (private): `builds/visual/odycer-full-authority/party-faction-review-v01/` with `shots/` (7 PNG), `review.json`, `client-a.log`, `client-b.log`, `game_visual_2.stderr.log`, `run_review.py`.
- Observed: the party panel shows `No party yet`, then `178 (leader) online alive 100/100 HP` and `179 online alive 100/100 HP` on both clients after invite/accept, then only the leader after leaving. The faction panel shows `faction_outlaw (Member) standing -1500` on client A and `neutral (Neutral) standing 0` on client B. The server log shows the `PARTY:` invite/create/join/accept/leave sequence with no errors. A gateway timeline bug was fixed during this work: `standing_sync` (240) is pushed before `world.runtime` is assigned and is now captured during `enter` (`46d60c2`).
- Limits: the probe sets the panel state directly and requests the frames, so physical key presses were not exercised; rendering is offscreen; the new panels have no before/after baseline pair; panel strings remain raw `TEXT()`.

Références : [ODYCER_AUTHORITY.md](ODYCER_AUTHORITY.md), [ODYCER_ZONE.md](ODYCER_ZONE.md), [ODYCER_CLIENT.md](ODYCER_CLIENT.md), [SPEC_ODYCER_PARTY.md](SPEC_ODYCER_PARTY.md), [SPEC_ODYCER_FACTION.md](SPEC_ODYCER_FACTION.md), [WEST_FIELD.md](/F:/w/bench-xp-conv-20261217/Development/Backend/Servers/zig-server-v2/docs/WEST_FIELD.md), [GAME_TERRAIN_PROFILES.md](/F:/w/bench-xp-conv-20261217/Development/Backend/Servers/zig-server-v2/docs/GAME_TERRAIN_PROFILES.md), [ROADMAP_WORLD_IDENTIFIERS.md](/F:/_Serv%20ULtimate%20Od/Development/Backend/Servers/zig-server-v2/docs/ROADMAP_WORLD_IDENTIFIERS.md).
