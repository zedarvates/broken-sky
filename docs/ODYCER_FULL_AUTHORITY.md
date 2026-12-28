# Broken Sky et Ultimate Odycer · décisions du serveur et essais privés

> [Sommaire](README.md) · [Lancer deux clients](ODYCER_CLIENT.md#select-the-west-field-grid) · [Choisir une version du serveur](ODYCER_MATRIX.md)

---

## 1. Le périmètre réel

Le mode solo et les royaumes Unreal restent disponibles. Un royaume peut utiliser [Ultimate Odycer pour la connexion](../server/odycer/README.md) tout en laissant Unreal simuler le monde. Dans **West Field**, le serveur Zig décide des déplacements, des combats et de la progression sur une partie de la vallée. Ce mode expérimental nécessite un [serveur compatible fourni séparément](ODYCER_AUTHORITY.md#private-protocol-test).

Le profil `broken_sky_west` relie le monde `vates_carte` à la carte Unreal `/Game/BrokenSky/Maps/L_Zone`. La passerelle ouvre une connexion TLS par joueur au GameServer. Le serveur vérifie l’empreinte SHA-256 de la grille avant l’admission.

## 2. Cartographie

```text
Client Unreal 5.9 (C++, game/Source/BrokenSky)
        │  HTTP local, POST /uo/* (JSON, session opaque, ask entier)
        ▼
Service de comptes et passerelle (server/accounts et server/odycer)
        ├── TLS → Zig LoginServer (authentification)
        │  TLS, protocole binaire (13, 20, 22, 31, 40, 50, 70, 580, 587…)
        ▼
Zig GameServer (monde et persistance)
        │
        ├── broken_sky.zig      contrat réseau, garde-fous
        ├── broken_sky_zone.zig grille 533×443, pas 50 cm, empreinte
        ├── character_wire.zig  tracé sha256_v2, statuts de refus
        └── mount_prefetch.zig  lecture durable hors boucle tick
```

Pour se déplacer, le client envoie une direction `dx/dz` entre −1 et 1 et un numéro de séquence. Le serveur calcule la position et vérifie le relief et les collisions. Voir le [protocole de déplacement](ODYCER_AUTHORITY.md#private-protocol-test) et le [format de la grille](ODYCER_ZONE.md#grid-contract).

## 3. Décisions du serveur et limites

| Domaine | Décisions du serveur sur le profil compatible | Reste à vérifier ou à intégrer |
| --- | --- | --- |
| Identité | LoginServer + manifest + personnage possédé | races, apparence, tenues alternatives |
| Monde | `vates_carte`, grille Dawnglade, passage de chaque arête | obstacles dynamiques, étages, carte entière |
| Mouvement | direction + temps + position finale, collision, dénivelé | marche/jump/nage/monture/vol + prédiction-correction visuelle |
| Présence | roster filtré, positions, départ | interpolation L_Zone validée, apparence/équipement pilotés serveur |
| PNJ | 2 contacts statiques (Hegga, Maera), dialogue vérifié | roster étendu, navigation, IA |
| Créatures | 3 Driftstones, poursuite/retour/soin/remplacement | errance, contournement, autres camps |
| Combat | Cinq compétences, dégâts, mort et retour | Autres compétences, animations et capacités ennemies |
| Inventaire | Butin, équipement, nourriture et boutique d’Alder | Autres tables de butin et marchands |
| [Hôtel des ventes](HDV_ODYCER.md) | Accès, dépôt du lot, achat immédiat et livraison par courrier | Achats simultanés et récupération avec un sac plein |
| [Métiers](PROFESSIONS.md) | Récolte chronométrée, fabrication, stocks et rangs de West Field | Refaire le parcours à deux avec saisie manuelle |
| [Groupe et crypte](ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal) | Composition du groupe, combat dans une instance privée et récompenses | Défaite du groupe, retour interrompu et demande répétée de récompense |
| Quêtes | quête d'accueil, 2 points d'interaction, niveaux | autres objectifs, reprises et checkpoints interrompus |
| Sauvegarde | personnages et journaux UO, écritures versionnées | vérification complète des migrations après crash |

Le [tableau des responsabilités](ODYCER_AUTHORITY.md#what-owns-each-decision) détaille les fonctions du profil. Les essais de la crypte utilisent quatre héros et une salle prédéfinie côté Unreal. Ils ne couvrent pas les autres donjons.

## 4. Conditions de démarrage

1. Build Zig compatible, avec `UO_BROKEN_SKY=1` **dans le seul processus GameServer**.
2. PostgreSQL isolé, `fsync=on`, `synchronous_commit=on`, base jetable.
3. Configurer TLS avec le certificat et la clé du serveur de test et vérifier les 32 octets de `manifest_hash`.
4. Exporter la [grille de West Field](ODYCER_ZONE.md#include-west-field) depuis UE 5.9. Le fichier `broken_sky_zone.json` de référence contient 533 × 443 points espacés de 50 cm. Renseigner `UO_BROKEN_SKY_ZONE_SHA256` avec l’empreinte du fichier. Le client et le serveur doivent utiliser la même grille.
5. Passerelle : `BS_ODYCER_GAME_HOST`, `BS_ODYCER_GAME_PORT`, `BS_ODYCER_WORLD_MANIFEST` (64 hex). Sans manifest, les routes `/uo/*` sont désactivées.
6. Profil de données : `UO_GAME_TEMPLATE=broken_sky_west`, addon `sky_west.json`, kits/creatures/boutique exportés du jeu.
7. Sidecar stable hors dépôt (`DB_SQLITE_FALLBACK_PATH`) ; jamais de modification PostgreSQL directe pendant qu'un sidecar détient une tête `(generation, revision)` antérieure — sinon `CharacterExternalHeadConflict` (statut `3`).

Suivre la [procédure d’export](ODYCER_ZONE.md#generate-and-verify) puis [activer la grille sur le serveur de test](ODYCER_ZONE.md#enable-the-grid-on-an-isolated-zig-gameserver).

## 5. Protocole entre la passerelle et le serveur Zig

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
| `50`/`51` | inventory / inventory_update | `00 05` sac, `0xe1` équipement, `0xe2` nourriture, `0xe3` boutique, marché et courrier, `0xe6` état de la crypte |
| `70` | interact_request | Hegga / Maera |
| `248` | server_status_request | sonde population/version |
| `580` | world_spawn_select | allowlist `vates_carte`, liée au nonce |
| `587` | player_roster | présence bornée + accusé |

Le [guide des refus de sélection](ODYCER_AUTHORITY.md#character-selection-refusal-statuses-and-mount-prefetch) détaille les cinq statuts de `character_select`. Le statut `5` signale un profil ou une empreinte de grille incompatible avant toute réservation du personnage.

## 6. Déroulé d'une session

1. `/uo/login` → session opaque ; vérifier `ask` et `ok` à chaque appel.
2. `/uo/heroes`, `/uo/create` si besoin.
3. `/uo/enter` avec `zone` = empreinte de la grille. Zig compare avec son propre hash, accuse l'opcode `22`, puis seulement applique propriété, bail et reprise.
4. `/uo/input` avec une séquence croissante. Zig renvoie snapshot + `blocked`. Le client recale son affichage sur la position confirmée, même quand le mouvement est refusé.
5. Après l’entrée, les [routes du monde](../server/odycer/gateway.py) couvrent notamment les quêtes, le sac, le groupe et la crypte. L’[extension du service de comptes](../server/accounts/accounts/odycer_market.py) ajoute `/uo/market`, `/uo/professions` et `/uo/rules`. Le marché et la boutique partagent le même compteur de séquence.
6. Deux clients, comptes jetables, héros différents : tester la présence croisée et l'isolation des journaux.
7. `/uo/logout`, arrêt propre du GameServer, redémarrage, re-vérification des états persistés.

Pour lancer deux clients, choisir la [grille d’accueil](ODYCER_ZONE.md#launch-two-l_zone-clients) ou la [grille étendue de West Field](ODYCER_CLIENT.md#select-the-west-field-grid).

## 7. Portes de vérification

- `python -B -m unittest server.odycer.test_shop server.odycer.test_catalog server.odycer.test_inventory server.odycer.test_world server.odycer.test_gateway server.odycer.test_bridge`
- `zig build test-character-cycle build-server` sur le dépôt Zig compatible.
- Banc 265 XP : `PASS`, preuve dans [bench_xp_conv_proof.json](evidence/bench_xp_conv_proof.json) (265 XP → niveau 3, 15 XP, 140/140 PV, reconnexion, 0 conflit).
- Banc prefetch 43 octets : `PASS`, preuve dans [prefetch_43b_proof.json](evidence/prefetch_43b_proof.json) (`claim_ref_ns` 4 928 200 ns → 9 000 ns, 1 `MOUNT_PREFETCH`, 0 conflit).
- Groupes (party) : banc de fil deux comptes TLS `PASS`, preuve dans [party_e2e_proof.json](evidence/party_e2e_proof.json) (invitation, acceptation, snapshot partagé, départ, auto-invitation refusée, 0 conflit).
- Banc de grille : route de 387 traversées, arrêt devant l'obstacle ouest, récompense unique, second dépôt refusé, positions conservées après redémarrage ([ODYCER_ZONE.md](ODYCER_ZONE.md#observations-on-16-december-2026)).
- Localisation et rendu du client actuel à contrôler selon le [guide de contribution](../CONTRIBUTING.md) et la [procédure de revue visuelle](visual-review/GUIDE.md). Les essais datés ci-dessous concernent leurs versions respectives.

## 8. Reproduire avec un autre projet — recette générique

1. **Choisir le serveur d'autorité.** Un processus TLS dédié, un profil activé par variable d'environnement, jamais par le client.
2. **Définir une frontière d'autorité écrite.** Une table « qui décide quoi » avec une colonne « reste à faire ». C'est le document le plus utile : il empêche de croire que le mode est complet.
3. **Export géométrique hors ligne.** Depuis le moteur, produire une grille versionnée avec : identifiant de niveau, pas, origine, hauteurs, arêtes franchissables, empreinte SHA-256. Vérifier que deux exports indépendants donnent les mêmes octets. Le client ne fournit jamais sol ni collision.
4. **Lier la session à l'empreinte.** Le client envoie le hash à l'admission ; le serveur compare avant tout montage de personnage. Refus fail-closed.
5. **N'envoyer que des intentions.** Pas de coordonnées, pas de vitesse, pas de temps. Séquence croissante par canal (mouvement, interaction, objet).
6. **Persistance versionnée.** Écritures avec `(generation, revision)` ; conflits explicites, jamais de contournement ; sidecar hors ligne cohérent.
7. **Roster borné et filtré.** Le client ne voit que les joueurs autorisés dans le même monde.
8. **Tester avec deux clients jetables.** Vérifier la ligne finale, les erreurs, chaque image, puis redémarrer et revérifier la base.
9. **Documenter les écarts.** Chaque capacité serveur non utilisée doit être listée, avec une invite d'intégration copiable (`docs/visual-review/PROMPTS.md`).

Points de vigilance pour le portage — conserver les identifiants de monde attendus par le serveur, comparer les empreintes des fichiers exportés, vérifier les sources de la version serveur et distinguer les essais de protocole des essais en jeu.

## 9. Résultats des essais privés

- **Récolte et fabrication, 27 décembre 2026.** [Deux clients Unreal automatisés](PROFESSIONS.md#validation-de-la-récolte-chronométrée-sur-west-field) ont réussi 13 récoltes sur 15 et effectué 13 fabrications. Les sacs, positions, stocks et rangs ont été retrouvés après redémarrage.
- **Crypte de l’aube, 27 décembre 2026.** [Quatre clients Unreal](ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal) ont rejoint la même instance privée. L’option Unreal `-BSOdycerCrypt` est nécessaire. Le [lanceur standard](../server/odycer/client.py) ne l’ajoute pas.
- Extension `MountPrefetch` aux paquets 43 octets : compilée, testée et mesurée (4,93 ms → 0,009 ms) ; gain **à l'échelle multi-clients pas mesuré** (deux sessions simultanées sur le même compte refusées par ce build).

- **Groupes (party)** : implémenté de bout en bout. Serveur `7c29e85c1`, passerelle `7d2bcb1`, client `2a56905`, spec `SPEC_ODYCER_PARTY.md`. Banc de fil deux comptes TLS `PASS` (`f29d6e4`, preuve `evidence/party_e2e_proof.json`). Revue visuelle à deux clients UE faite le 20 décembre (voir §11).
- **Réputation de factions.** La passerelle expose la lecture via `/uo/faction`. La revue du 20 décembre (§11) a vérifié l’affichage de deux réputations différentes. L’adhésion à une faction reste à intégrer dans la passerelle.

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

Références : [ODYCER_AUTHORITY.md](ODYCER_AUTHORITY.md), [ODYCER_ZONE.md](ODYCER_ZONE.md), [ODYCER_CLIENT.md](ODYCER_CLIENT.md), [SPEC_ODYCER_PARTY.md](SPEC_ODYCER_PARTY.md), [SPEC_ODYCER_FACTION.md](SPEC_ODYCER_FACTION.md).
