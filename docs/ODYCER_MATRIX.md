# Broken Sky × Ultimate Odycer — 26 December baseline

Client d3d8a55. Recipe = isolated Guest 110 expiry tree, GameServer SHA-256
6d4e31213c04a45a9f6080404539409ac738795ac5a40907dfdbdd11086cb3f2.
Working = local server sources including uncommitted changes, last server commit 003f8642c.
Do not infer binary compatibility from the branch name. Reproduce from the repo root with
`python server/odycer/matrix.py RECIPE_ROOT WORKING_ROOT --check` (omit --check to refresh the index).
Each root contains src. Review the family rows by hand whenever fingerprints change.

## Priorities

1. **P0** Pin a supported profile, protect admission, inventory, currency and reconnect. Start with Alder and two then four independent HTTP players. Verify the same journey in UE separately. Freeze the title flow.
2. **P1** Choose the server baseline before enabling party, renewal, chat, P2P or instances. Require explicit server support and rejection receipts. Test disconnect during commit, concurrent offers, full bags, stale selections, party membership and instance isolation before enabling actions.
3. **P1 UI** Reuse the original Slate plates, fonts and palettes. Review matching FR/EN shots before adopting new layouts. Extend the existing 12-slot bar and save section in BSUIActionBar.cpp with two centre and two side bars. Separate per-hero bindings from device layout. Extend the General/Combat/Group tabs in SBSHudChat.cpp with +, channel masks, whisper target, resize and saved bounds. [Astreval V84](https://ultimateodycer.com/demo/astreval-v84/astreval.html) has renderHotbar, sideA/B, extraBars, saveChatLayout and channel colours. These are interaction references only. V87 at the analogous path returned 404.
4. **P2–3** Expand the catalog one family at a time, then package clean Development and Shipping builds on Windows and Linux. Preserve studio-specific features as opt-in templates.

## Feature matrix

Scope is the complete union of the two runtime MessageType enums, not a claim that every server subsystem has a packet. The final index supplies the dispatch evidence for each number. In src/networking/protocol.zig the Sky interceptor runs **before** general dispatch. It consumes unknown inputs. This says nothing about outgoing notifications. LoginServer has its own switch. A case may be a refusal, a conditional feature or an inert declaration.

**Mode** = BSOdycerMode + BSOdycerHUD, Development only, with an externally supplied session and hero. **Realm** = separate Unreal path, no implicit Zig connection. **Closed** = no Sky request path for this family. **None** = no identified Mode UI. Test names refer to server/odycer/test_NAME.py (offline only). Historical evidence is labelled. No row implies Shipping, human approval or a live deployment.

| IDs | Service | Client / UI | Gap or next check | Priority | Evidence at baseline |
|---|---|---|---|---|---|
| 1-3,13-14,253-255 | Admission and heartbeat | world.py + Gateway, Mode exit | Exercise timeouts and error mapping | P0 | world, gateway |
| 5-8,85,575-578 | Account, trial, key | Separate accounts menu | Decide identity migration, consent and recovery | P1 | LoginServer cases only |
| 10-12 | Login | bridge.py, external session | Connect selected server to UO without changing title design | P0 | bridge, historical HTTP |
| 9,15-16,93-95 | Time, resume, rotation | Checks 95 length, fresh login | No 93 resume, 15 only in working Sky, expiry soak | P0 | world |
| 20-23 | Heroes | heroes/create in gateway, Mode enter | Ownership, kits and hash enforced, no deletion UI in Mode | P0 | kits, world |
| 30-31,580,587 | World, movement, roster | Mode WASD, peer markers | One grid, no private scope, verify prediction and correction | P0 | zone, world |
| 32-39,230-234,1691 | Movement abilities | Realm only | Bind prediction to server mobility and collision | P2 | Index |
| 40-44 | Combat and drops | Mode attack, cast-result, loot | Verify five skills, death and contested loot | P1 | combat, creatures |
| 45,220,503-504 | Other skills | Realm bar | Need allowed skill deck, cast, cooldown and learning | P1 | Index |
| 50-51 | Inventory, gear, food, Alder | Mode Slate bag, I, click, right-click, Enter, B, 2–4, X | Original vendor window by default with --shop, 3D character sheet and worn slots on C by default in West Field, one unit per request, replay checks in market_probe.py | P0 | inventory, shop |
| 570-573 | Generic NPC vendors | Realm trade panel | Closed, bind stock and restock separately from 50/E3 | P1 | vendor.zig |
| 52-53 | Generic move and use | Realm bags, Mode session-only icon layout | Closed for Sky. No stack split, merge or saved server slot order | P1 | Index |
| 60-61 | Text and whispers | Realm chat only | Working Sky allows faction commands only, need channel ACL and acknowledgements | P1 | faction_command.zig |
| 65,157 | Voice | None | Consent, transport, moderation | P3 | Index |
| 70-71 | Contacts and progression | Mode E, journal, level via 31 | Hegga and Maera, one quest, verify repeat reward | P0 | quest, historical HTTP |
| 72-73 | Crafting | Realm professions | Closed, recipes, atomic costs and output | P2 | Index |
| 80-83,130-132,582-584,586,588 | Entities and NPC awareness | Limited peers via 587 | Bind names and actor lifetime, verify producer for 582–584 | P2 | world, index |
| 84,221,509,216 | Policy, flags, anti-cheat | None | Negotiate profile and safe refusals | P1 | Index |
| 91-92,96-99,108-109,608 | Appearance and morphs | Realm creator | Verify server-approved meshes and ownership | P2 | Index |
| 100-107 | Arena | None | Queue, match, exit and restore | P3 | Index |
| 51, 114 | Currency balances | Currencies on C, exact silver and optional gems | No premium operations or forced shop snapshot | P1 | inventory.py, world.py, selected_shop_snapshot.zig |
| 50/51 E4 local extension | Character titles | C, Titles, list, equip and clear via /uo/titles | Starter rewards and nearby labels via honors.sql, pending native achievement catalogs and cross-gateway visibility | P2 | server/odycer/titles.patch and titles.sql |
| 110-118,134-140 | Premium shop and cosmetics | Preview reads last gem balance from 114 | Keep separate from Alder, entitlement decisions | P3 | Index |
| 120-129,133,277,380-382 | VR and calibration | None | Opt-in hardware profile | P3 | Index |
| 141-144 | Notoriety and bounty | None | Verify claim settlement | P3 | Index |
| 150,245-246,256-259 | Terrain, time, weather, events | Realm presentation | Verify environment feeds | P2 | Index |
| 151-156,168-169,574 | Context, cryer and dialogue | Realm dialogue, separate title news | Bind NPC and context IDs, keep title news separate | P2 | Index |
| 160-167 | General quests and collection | Realm journal | Closed, catalog, abandon, checkpoint and donate | P2 | Index |
| 170-174 | Player exchange | Realm SBSHudP2PTrade | Closed, escrow, two confirmations, cancel and atomic retry | P1 | protocol.zig, entity.zig |
| 180-182 | Friends | None in Mode | Invite, block and presence privacy | P2 | Index |
| 183-187,217,241-244 | Guild and vault | None in Mode | Roles, chat, ledger and concurrent withdrawals | P2 | Index |
| 188-189,210-215,301-307,310-311 | Parties | Mode P/U/Y/L | Recipe closed, working 188/210/211/212 only, no kick or loot policy | P1 | party, historical docs/evidence/party_e2e_proof.json |
| 190-193 | Mounts | Realm riding | Closed, bind summon and rider state | P2 | Index |
| 194-196,280-283 | Territory and siege | None | World ownership and repair rights | P3 | Index |
| 200-208 | Realms, queues, shards | Restored title is separate | Verify LoginServer selection and durable transfer | P1 | Index |
| 240 | Factions | Mode G and default Reputations tab on C, cached standing and derived rank | One faction per push, no full list or membership actions in Mode | P1 | faction |
| 248-249 | Status | bridge status probe | Distinguish population from realm occupancy | P0 | bridge |
| 250-251 | Housing | None in Mode | Plot permissions, cost and persistence | P3 | Index |
| 260-264,520-524,581,585,1690 | Maps, planet, cities and world editing | None | Keep authoring privileged and profiles separate | P3 | Index |
| 270-275,360 | Auctions | None | Closed, bids, expiration and delivery | P2 | Index |
| 284-288,620-631 | Instances and dungeons | [Four local UE clients](ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal), P/U/Y/K, E6 roster, 30 movement, 40 attacks, 288 rewards, K return, equipped title after restart | Single room, no streamed doors or chests | P1 | instance_handler.zig, dungeon_doors.zig |
| 289-292 | OdyNet allocation | None | Recipe enum only, decide lease contract | P3 | Index |
| 321-327 | Mail | None | Closed, idempotent attachment claim | P2 | Index |
| 50/51 E5 local extension | Achievements and feats | J by default, five categories and title rewards via /uo/achievements | Pull on open or refresh, no native 501 stream | P2 | feats.sql, test_inventory.py |
| 500-502,505-508,510-511 | Stats, achievements and templates | Realm sheet, limited Mode vitals via 31 | Authoritative totals, traits, catalog version | P1 | world, index |
| 512 | Administration | Separate development inspector | Keep staff controls isolated | P3 | Index |
| 530-535 | Prologue | None | Profile-specific progression | P3 | Index |
| 540-552,592-595 | Cultivation, divine, techniques, care | None | Opt-in decks and resources | P3 | Index |
| 632-639,681-690 | Warion-specific services | None | Keep delivery, trial, risk, effects, climate and settlements isolated | P3 | Index |

### Services without a dedicated Sky opcode

- Character snapshots, leases, quarantine, durable writes and inventory operation receipts are server responsibilities. Inspect src/game/character_persistence.zig, src/data/offline_outbox.zig and handlers/broken_sky_shop.zig. Test logout, process restart and interruption independently.
- Navigation, creature AI, spawning and loot catalogs feed 31 and 40. Use the existing JSON templates and loaders. Do not copy the other game's content. World, class and gear configuration require matching manifest and grid fingerprints.
- Account mail, terms, news, title commands, web administration, telemetry, database migrations and asset distribution are separate services. No additional public access follows from the enum. The service list outside the wire index needs its own deployment audit.

### Systems beyond the packet names

Each identifier corresponds to src/game/IDENTIFIER_system.zig. This extra inventory checks module **presence** and coverage, not build inclusion. The UI column refers to the Zig development path only. Verify each optional module in the selected template before adding a route. The wire table gives the separately observed subset.

| Group | Modules | Existing surface | Next verification | Priority |
|---|---|---|---|---|
| S01 | access_level account activation_key anti_cheat audit_trail auto_backup auto_snapshot command config log_rotation permission persistence rate trust | Gateway and private sessions | Expiry, ownership, restore drills, rate limits, no player admin | P0 |
| S02 | character class class_race dynamic_class_race dynamic_inventory inventory item item_provenance ownership set_bonus | External hero selection and bag | Reconcile IDs, loadout and authoritative sheet | P0 |
| S03 | bank bulk_order contract economy insurance market_analytics player_shop premium_shop auction trade trade_hub trade_window vendor mail | Alder only | Recovery ledger, two-sided transfer, rollback, inbox | P1 |
| S04 | party raid matchmaking instance dungeon_instance peerless_dungeon vr_dungeon_instance portal rift phase region recall_teleport | Partial party panel | Private scope, entry, wipe, exit, reconnect | P1 |
| S05 | chat chat_channel speech_transcription voice_command guild guild_hall social_bonding faction factions reputation reputation_merit community_collection diplomacy | Cached standing and party | Verify channel rights, moderation, rank and vault | P1 |
| S06 | ability ai animation champion champion_spawn combat coord_effects corpse death_respawn dot_tick energy loot loot_roll loot_table_pity magic magic_field poison resurrection skill_check spawn spells stealth world_boss | Limited HUD, five skills, loot | Denial receipts, attribution, contested drops | P1 |
| S07 | achievement ai_tutorial collection daily_rare director dynamic_quest event exploration holiday_event narrative_quest npc_memory npc_psychology points procedural_talent quest reward talent town_cryer treasure_map veteran_rewards world_record | Welcome journal and XP | Resolve catalog IDs, milestones and reward receipts | P2 |
| S08 | archaeology chest crafting crafting_expert enchantment farm fishing harvesting_resource_node hunting industry logistics resource_gathering resource_restitution runic_reforging | None | Recipes, tools, stock and costs | P2 |
| S09 | advanced_building building claim construction expansion housing map_editor terrain foliage forest_deforestation | Baked terrain | Separate authoring and play, ownership, collision invalidation | P2 |
| S10 | companion_pet familiar pet pet_taming mobility mount mount_vehicle mounted_combat flight_master water_zone | Direction input only | Seat permissions, mounts, swimming and dismount correction | P2 |
| S11 | biome calendar environmental_hazard fire season weather_hazard aerial_challenge aerial_combat aerial_hazard aerial_loot aerial_portal wind_tunnel | None | Regional simulation, damage attribution, opt-in travel | P3 |
| S12 | bounty bounty_board clan_territory criminal_justice espionage governance guard history_writer incident incursion jail law notoriety_pvp politics poll pvp_ranking settlement_war_loot_tax siege vice_vs_virtue virtue | None | Confirm template rules for PvP, territory, tax, restitution | P3 |
| S13 | aether_infusion aether_pillar cultivation divine paragon tribulation cosmetic muscle_morphology race vanity vr | None | Gate progression and appearance by template and assets | P3 |
| S14 | casino gravity_dome naval nullsec planetary rts ship space_scanning | None | Determine relevance and isolate optional world rules | P3 |

### Copyable request for any unconnected row

> Take the service and IDs in the selected row of docs/ODYCER_MATRIX.md. Trace both dispatchers, the Sky gate, server policy, catalog and writes. Preserve the title and solo path. Propose the smallest versioned server and gateway contract before changing authority. Reuse existing Slate pieces. Deny unsupported operations explicitly. Verify positive, denied, duplicate, interrupted and reconnected requests with two then four private clients. Provide FR/EN matched captures and separate unit, UE and live Zig evidence. Do not deploy.

<!-- protocol-index -->

## Server dependencies

Both trees contain 192 named game systems in the table above and 46 distinct *_system or *_service fields in src/networking/server.zig. These are field declarations including optional dependencies. A file alone does not establish an active service, a packet or Sky access.

`account_system`, `anti_cheat_system`, `auction_system`, `bank_read_service`, `bounty_system`, `clan_territory_system`, `combat_system`, `community_collection_system`, `corpse_system`, `crafting_system`, `death_system`, `enchantment_system`, `exploration_system`, `faction_system`, `gem_service`, `guard_system`, `guild_bank_system`, `guild_restore_service`, `guild_system`, `handoff_system`, `housing_system`, `instance_system`, `insurance_system`, `inventory_system`, `loot_roll_system`, `mail_system`, `maintenance_service`, `mount_vehicle_system`, `notoriety_system`, `party_system`, `playtime_service`, `premium_shop_system`, `quest_system`, `replication_system`, `season_system`, `selected_cosmetic_service`, `selected_shop_service`, `siege_system`, `skills_system`, `spawn_system`, `stealth_system`, `town_cryer_system`, `trade_system`, `vendor_system`, `voice_command_system`, `weather_system`

## HTTP inventory

Literal calls in BSOdycerMode.cpp. Presence alone does not prove execution.

| Gateway.paths | Development client |
|---|---|
| /uo/login | Gateway only |
| /uo/heroes | Gateway only |
| /uo/create | Gateway only |
| /uo/enter | Mode |
| /uo/input | Mode |
| /uo/quest | Mode |
| /uo/inventory | Mode |
| /uo/equipment | Mode |
| /uo/attack | Mode |
| /uo/cast-result | Mode |
| /uo/loot | Mode |
| /uo/consume | Mode |
| /uo/shop | Mode |
| /uo/logout | Mode |
| /uo/party | Mode |
| /uo/party/invite | Mode |
| /uo/party/accept | Mode |
| /uo/party/leave | Mode |
| /uo/faction | Mode |

## Wire index

323 distinct numbers. Each column gives source line references. L = LoginServer case, G = general GameServer case, S = Sky input branch. A dash means no case found here (including replies, pushes and reserved fields). Absent means the enum has no such value. G alone never grants Sky access.

Source fingerprints (SHA-256 of UTF-8 text with LF, joined by NUL in FILES order)

- Recipe — 321 names, 10 L, 163 G, 14 S. `79ab3039df02425af8a602f30126a7455f51ca1c7fcd4cf9a662d7e50c06aa38`
- Working — 319 names, 10 L, 162 G, 20 S. `9ac63049bdadecf0566d79192071420ab0210a7a42ec1ea999c407f80ea6e482`

| ID | MessageType | Family | Recipe | Working |
|---:|---|---|---|---|
| 1 | `handshake_request` | Admission and heartbeat | L475 G106 S81 | L475 G107 S96 |
| 2 | `handshake_response` | Admission and heartbeat | — | — |
| 3 | `disconnect` | Admission and heartbeat | L1146 G107 S81 | L1133 G108 S96 |
| 5 | `account_create_request` | Account, trial, key | L516 G108 | L516 G109 |
| 6 | `account_create_response` | Account, trial, key | — | — |
| 7 | `account_delete_request` | Account, trial, key | L719 G113 | L719 G114 |
| 8 | `account_delete_response` | Account, trial, key | — | — |
| 9 | `time_sync` | Time, resume, rotation | G315 | G323 |
| 10 | `login_request` | Login | L796 G157 | L796 G156 |
| 11 | `login_response` | Login | — | — |
| 12 | `logout` | Login | — | — |
| 13 | `authenticate_request` | Admission and heartbeat | G296 S81 | G302 S96 |
| 14 | `authenticate_response` | Admission and heartbeat | — | — |
| 15 | `refresh_token_request` | Time, resume, rotation | G297 | G303 S95 |
| 16 | `refresh_token_response` | Time, resume, rotation | — | — |
| 20 | `character_create` | Heroes | G158 S82 | G157 S109 |
| 21 | `character_delete` | Heroes | G159 | G158 |
| 22 | `character_select` | Heroes | G160 S88 | G159 S115 |
| 23 | `character_list` | Heroes | G164 S81 | G168 S96 |
| 30 | `position_update` | World, movement, roster | G175 | G180 |
| 31 | `movement_request` | World, movement, roster | G176 S180 | G181 S211 |
| 32 | `teleport` | Movement abilities | G177 | G182 |
| 33 | `jump_request` | Movement abilities | — | — |
| 34 | `roll_request` | Movement abilities | — | — |
| 35 | `dodge_request` | Movement abilities | — | — |
| 36 | `grapple_request` | Movement abilities | G298 | G304 |
| 37 | `fly_request` | Movement abilities | — | — |
| 38 | `propulsion_request` | Movement abilities | — | — |
| 39 | `mobility_state_update` | Movement abilities | G300 | G306 |
| 40 | `attack_request` | Combat and drops | G178 S164 | G184 S191 |
| 41 | `attack_response` | Combat and drops | — | — |
| 42 | `damage_taken` | Combat and drops | — | — |
| 43 | `health_update` | Combat and drops | G194 | G200 |
| 44 | `combat_result` | Combat and drops | — | — |
| 45 | `ability_use` | Other skills | G303 | G309 |
| 50 | `inventory_request` | Inventory, gear, food, Alder | G198 S120 | G204 S147 |
| 51 | `inventory_update` | Inventory, gear, food, Alder | — | — |
| 52 | `item_move` | Generic move and use | G199 | G205 |
| 53 | `item_use` | Generic move and use | G200 | G206 |
| 60 | `chat_message` | Text and whispers | G202 | G208 S97 |
| 61 | `system_message` | Text and whispers | G201 | G207 |
| 65 | `voice_chat` | Voice | G208 | G214 |
| 70 | `interact_request` | Contacts and progression | G215 S159 | G221 S186 |
| 71 | `interact_response` | Contacts and progression | — | — |
| 72 | `craft_request` | Crafting | G218 | G224 |
| 73 | `craft_response` | Crafting | — | — |
| 80 | `entity_update` | Entities and NPC awareness | G194 | G200 |
| 81 | `entity_spawn` | Entities and NPC awareness | G194 | G200 |
| 82 | `entity_despawn` | Entities and NPC awareness | G194 | G200 |
| 83 | `entity_animation` | Entities and NPC awareness | — | G183 |
| 84 | `content_policy_sync` | Policy, flags, anti-cheat | — | — |
| 85 | `account_create_v2_request` | Account, trial, key | L1056 | L1043 |
| 91 | `appearance_update` | Appearance and morphs | G144 | G143 |
| 92 | `appearance_sync` | Appearance and morphs | G295 | G301 |
| 93 | `session_resume` | Time, resume, rotation | G141 | G140 |
| 94 | `session_resume_response` | Time, resume, rotation | — | — |
| 95 | `session_resume_token_push` | Time, resume, rotation | — | — |
| 96 | `morph_registry_sync` | Appearance and morphs | G142 | G141 |
| 97 | `codex_update` | Appearance and morphs | G140 | G139 |
| 98 | `avatar_morph_update` | Appearance and morphs | — | — |
| 99 | `morph_apply_batch` | Appearance and morphs | G143 | G142 |
| 100 | `arena_queue_join` | Arena | — | — |
| 101 | `arena_queue_leave` | Arena | — | — |
| 102 | `arena_queue_status` | Arena | — | — |
| 103 | `arena_match_start` | Arena | — | — |
| 104 | `arena_match_update` | Arena | — | — |
| 105 | `arena_match_end` | Arena | — | — |
| 106 | `arena_status_request` | Arena | — | — |
| 107 | `arena_status_response` | Arena | — | — |
| 108 | `appearance_import` | Appearance and morphs | G145 | G144 |
| 109 | `first_login_sync` | Appearance and morphs | G146 | G145 |
| 110 | `shop_purchase_request` | Premium shop and cosmetics | G285 | G291 |
| 111 | `shop_purchase_response` | Premium shop and cosmetics | — | — |
| 112 | `shop_action_submit` | Premium shop and cosmetics | G286 | G292 |
| 113 | `shop_action_response` | Premium shop and cosmetics | — | — |
| 114 | `shop_sync_data` | Premium shop and cosmetics | — | — |
| 115 | `cosmetic_catalog_request` | Premium shop and cosmetics | G289 | G295 |
| 116 | `cosmetic_catalog_response` | Premium shop and cosmetics | — | — |
| 117 | `cosmetic_purchase_request` | Premium shop and cosmetics | G290 | G296 |
| 118 | `cosmetic_purchase_response` | Premium shop and cosmetics | — | — |
| 120 | `vr_pose_update` | VR and calibration | G234 | G240 |
| 121 | `vr_gesture_event` | VR and calibration | G233 | G239 |
| 122 | `vr_haptic_feedback` | VR and calibration | — | — |
| 123 | `vr_boundary_warning` | VR and calibration | — | — |
| 124 | `vr_optic_activate` | VR and calibration | G238 | G244 |
| 125 | `vr_optic_deactivate` | VR and calibration | G239 | G245 |
| 126 | `vr_optic_mode_change` | VR and calibration | G240 | G246 |
| 127 | `vr_optic_state_sync` | VR and calibration | — | — |
| 128 | `vr_grab_event` | VR and calibration | G236 | G242 |
| 129 | `vr_release_event` | VR and calibration | G237 | G243 |
| 130 | `npc_action` | Entities and NPC awareness | — | — |
| 131 | `npc_despawn` | Entities and NPC awareness | — | — |
| 132 | `player_despawn` | Entities and NPC awareness | — | — |
| 133 | `vr_comfort_settings_sync` | VR and calibration | G235 | G241 |
| 134 | `cosmetic_equip_request` | Premium shop and cosmetics | G291 | G297 |
| 135 | `cosmetic_loadout_sync` | Premium shop and cosmetics | — | — |
| 136 | `shop_catalog_purchase_request` | Premium shop and cosmetics | G287 | G293 |
| 137 | `shop_catalog_purchase_response` | Premium shop and cosmetics | — | — |
| 138 | `shop_catalog_request` | Premium shop and cosmetics | G288 | G294 |
| 139 | `shop_catalog_response` | Premium shop and cosmetics | — | — |
| 140 | `shop_catalog_delivery` | Premium shop and cosmetics | — | — |
| 141 | `notoriety_sync` | Notoriety and bounty | — | — |
| 142 | `bounty_add_request` | Notoriety and bounty | G266 | G272 |
| 143 | `bounty_add_response` | Notoriety and bounty | — | — |
| 144 | `bounty_claim_broadcast` | Notoriety and bounty | — | — |
| 150 | `terrain_update` | Terrain, time, weather, events | G252 | G258 |
| 151 | `context_menu_request` | Context, cryer and dialogue | G216 | G222 |
| 152 | `context_menu_response` | Context, cryer and dialogue | — | — |
| 153 | `context_menu_select` | Context, cryer and dialogue | G217 | G223 |
| 154 | `town_cryer_news_request` | Context, cryer and dialogue | G248 | G254 |
| 155 | `town_cryer_news_response` | Context, cryer and dialogue | — | — |
| 156 | `town_cryer_announcement_broadcast` | Context, cryer and dialogue | — | — |
| 157 | `voice_settings_update` | Voice | G209 | G215 |
| 160 | `quest_list_request` | General quests and collection | G241 | G247 |
| 161 | `quest_list_response` | General quests and collection | — | — |
| 162 | `quest_accept` | General quests and collection | G242 | G248 |
| 163 | `quest_update` | General quests and collection | — | — |
| 164 | `quest_complete` | General quests and collection | G243 | G249 |
| 165 | `quest_abandon` | General quests and collection | G244 | G250 |
| 166 | `community_collection_donate` | General quests and collection | G245 | G251 |
| 167 | `community_collection_sync` | General quests and collection | G246 | G252 |
| 168 | `town_cryer_gossip_request` | Context, cryer and dialogue | G247 | G253 |
| 169 | `town_cryer_gossip_response` | Context, cryer and dialogue | — | — |
| 170 | `trade_request` | Player exchange | G257 | G263 |
| 171 | `trade_offer` | Player exchange | G258 | G264 |
| 172 | `trade_accept` | Player exchange | G259 | G265 |
| 173 | `trade_cancel` | Player exchange | G260 | G266 |
| 174 | `trade_result` | Player exchange | — | — |
| 180 | `friend_request` | Friends | G267 | G273 |
| 181 | `friend_response` | Friends | — | — |
| 182 | `friend_remove` | Friends | — | — |
| 183 | `guild_create` | Guild and vault | G268 | G274 |
| 184 | `guild_invite` | Guild and vault | G269 | G275 |
| 185 | `guild_join` | Guild and vault | G270 | G276 |
| 186 | `guild_leave` | Guild and vault | G271 | G277 |
| 187 | `guild_chat` | Guild and vault | G272 | G278 |
| 188 | `party_invite` | Parties | G277 | G283 S97 |
| 189 | `party_join` | Parties | — | — |
| 190 | `mount_summon` | Mounts | G224 | G230 |
| 191 | `mount_dismiss` | Mounts | G225 | G231 |
| 192 | `mount_ride` | Mounts | G226 | G232 |
| 193 | `mount_dismount` | Mounts | G227 | G233 |
| 194 | `territory_claim` | Territory and siege | G249 | G255 |
| 195 | `territory_attack` | Territory and siege | G250 | G256 |
| 196 | `territory_sync` | Territory and siege | G251 | G257 |
| 200 | `connect_to_shard` | Realms, queues, shards | — | — |
| 201 | `queue_position` | Realms, queues, shards | — | — |
| 202 | `queue_proceed` | Realms, queues, shards | — | — |
| 203 | `queue_timeout` | Realms, queues, shards | — | — |
| 204 | `server_full` | Realms, queues, shards | — | — |
| 205 | `realm_list_request` | Realms, queues, shards | L991 G118 | L978 G119 |
| 206 | `realm_list_response` | Realms, queues, shards | — | — |
| 207 | `realm_select_request` | Realms, queues, shards | L1020 G123 | L1007 G124 |
| 208 | `realm_select_response` | Realms, queues, shards | — | — |
| 210 | `party_accept` | Parties | G280 | G286 S97 |
| 211 | `party_leave` | Parties | G281 | G287 S97 |
| 212 | `party_update` | Parties | G278 | G284 S97 |
| 213 | `party_kick` | Parties | G282 | G288 |
| 214 | `party_role_assign` | Parties | G283 | G289 |
| 215 | `party_loot_method` | Parties | G284 | G290 |
| 216 | `anti_cheat_report` | Policy, flags, anti-cheat | G312 | G320 |
| 217 | `guild_action` | Guild and vault | G273 | G279 |
| 220 | `skill_usage_update` | Other skills | — | — |
| 221 | `feature_flags_sync` | Policy, flags, anti-cheat | — | — |
| 230 | `flight_toggle` | Movement abilities | G301 | G307 |
| 231 | `glide_toggle` | Movement abilities | G302 | G308 |
| 232 | `flight_sync` | Movement abilities | — | — |
| 233 | `flight_energy_sync` | Movement abilities | — | — |
| 234 | `grapple_entity_request` | Movement abilities | G299 | G305 |
| 240 | `standing_sync` | Factions | — | — |
| 241 | `guild_bank_deposit` | Guild and vault | G274 | G280 |
| 242 | `guild_bank_withdraw` | Guild and vault | G275 | G281 |
| 243 | `guild_bank_sync_request` | Guild and vault | G276 | G282 |
| 244 | `guild_bank_sync_response` | Guild and vault | — | — |
| 245 | `world_time_sync` | Terrain, time, weather, events | — | — |
| 246 | `weather_sync` | Terrain, time, weather, events | — | — |
| 248 | `server_status_request` | Status | G317 S81 | G325 S96 |
| 249 | `server_status_response` | Status | — | — |
| 250 | `housing_place_request` | Housing | G256 | G262 |
| 251 | `housing_update` | Housing | — | — |
| 253 | `heartbeat_response` | Admission and heartbeat | — | — |
| 254 | `heartbeat_request` | Admission and heartbeat | G316 S81 | G324 S96 |
| 255 | `error_message` | Admission and heartbeat | — | — |
| 256 | `world_event_start` | Terrain, time, weather, events | — | — |
| 257 | `world_event_update` | Terrain, time, weather, events | — | — |
| 258 | `world_event_end` | Terrain, time, weather, events | — | — |
| 260 | `map_editor_generate_request` | Maps, planet, cities and world editing | — | — |
| 261 | `map_editor_generate_response` | Maps, planet, cities and world editing | — | — |
| 262 | `world_edit_response` | Maps, planet, cities and world editing | — | — |
| 263 | `plant_state_update` | Maps, planet, cities and world editing | — | — |
| 264 | `ship_state_update` | Maps, planet, cities and world editing | — | — |
| 270 | `auction_create` | Auctions | G228 | G234 |
| 271 | `auction_bid` | Auctions | G229 | G235 |
| 272 | `auction_cancel` | Auctions | G230 | G236 |
| 273 | `auction_search` | Auctions | G231 | G237 |
| 274 | `auction_search_response` | Auctions | — | — |
| 275 | `auction_update_notify` | Auctions | — | — |
| 277 | `vr_pulse` | VR and calibration | — | — |
| 280 | `siege_attack_wall` | Territory and siege | G253 | G259 |
| 281 | `siege_repair` | Territory and siege | G254 | G260 |
| 282 | `siege_status_request` | Territory and siege | G255 | G261 |
| 283 | `siege_status_response` | Territory and siege | — | — |
| 284 | `instance_enter_request` | Instances and dungeons | G128 | G129 |
| 285 | `instance_enter_response` | Instances and dungeons | — | — |
| 286 | `instance_leave_request` | Instances and dungeons | G131 | G130 |
| 287 | `instance_leave_response` | Instances and dungeons | — | — |
| 288 | `dungeon_complete` | Instances and dungeons | — | — |
| 289 | `odynet_allocation_request` | OdyNet allocation | G129 | absent |
| 290 | `odynet_allocation_response` | OdyNet allocation | — | absent |
| 291 | `odynet_lease_redeem_request` | OdyNet allocation | G130 | absent |
| 292 | `odynet_lease_redeem_response` | OdyNet allocation | — | absent |
| 301 | `party_invite_notify` | Parties | — | — |
| 302 | `party_decline_notify` | Parties | — | — |
| 303 | `party_member_join_notify` | Parties | — | — |
| 304 | `party_chat_notify` | Parties | — | — |
| 305 | `party_member_leave_notify` | Parties | — | — |
| 306 | `party_role_change_notify` | Parties | — | — |
| 307 | `party_loot_method_change_notify` | Parties | — | — |
| 310 | `party_instance_enter_notify` | Parties | — | — |
| 311 | `party_instance_complete_notify` | Parties | — | — |
| 321 | `mail_list_request` | Mail | G261 | G267 |
| 322 | `mail_list_response` | Mail | — | — |
| 323 | `mail_send_request` | Mail | G262 | G268 |
| 324 | `mail_read_request` | Mail | G263 | G269 |
| 325 | `mail_claim_request` | Mail | G264 | G270 |
| 326 | `mail_delete_request` | Mail | G265 | G271 |
| 327 | `mail_update_notify` | Mail | — | — |
| 360 | `auction_action` | Auctions | — | — |
| 380 | `llm_calibration_setup` | VR and calibration | G313 | G321 |
| 381 | `llm_physics_observation` | VR and calibration | — | — |
| 382 | `llm_force_action` | VR and calibration | G314 | G322 |
| 500 | `stat_update` | Stats, achievements and templates | — | — |
| 501 | `achievement_update` | Stats, achievements and templates | — | — |
| 502 | `sovereign_rescue_sync` | Stats, achievements and templates | — | — |
| 503 | `spells_loaded` | Other skills | — | — |
| 504 | `racial_traits_loaded` | Other skills | — | — |
| 505 | `divine_status_update` | Stats, achievements and templates | — | — |
| 506 | `lineage_update` | Stats, achievements and templates | — | — |
| 507 | `energy_system_update` | Stats, achievements and templates | — | — |
| 508 | `sect_status_update` | Stats, achievements and templates | — | — |
| 509 | `anti_cheat_alert` | Policy, flags, anti-cheat | — | — |
| 510 | `character_setup` | Stats, achievements and templates | — | — |
| 511 | `template_request_all` | Stats, achievements and templates | — | — |
| 512 | `admin_command` | Administration | — | — |
| 520 | `planet_manifest` | Maps, planet, cities and world editing | G211 | G217 |
| 521 | `planet_delta_chunk` | Maps, planet, cities and world editing | G212 | G218 |
| 522 | `planet_upload` | Maps, planet, cities and world editing | G210 | G216 |
| 523 | `system_manifest` | Maps, planet, cities and world editing | G213 | G219 |
| 524 | `system_state` | Maps, planet, cities and world editing | G214 | G220 |
| 530 | `prologue_advance` | Prologue | G318 | G326 |
| 531 | `prologue_finish` | Prologue | G319 | G327 |
| 532 | `prologue_abort` | Prologue | G320 | G328 |
| 533 | `prologue_remontee_sync` | Prologue | — | — |
| 534 | `prologue_project` | Prologue | G321 | G329 |
| 535 | `prologue_projection_sync` | Prologue | — | — |
| 540 | `cultivation_qi_sync` | Cultivation, divine, techniques, care | — | — |
| 541 | `cultivation_breakthrough_request` | Cultivation, divine, techniques, care | G149 | G148 |
| 542 | `cultivation_breakthrough_response` | Cultivation, divine, techniques, care | — | — |
| 543 | `tribulation_start_request` | Cultivation, divine, techniques, care | G150 | G149 |
| 544 | `tribulation_strike_notify` | Cultivation, divine, techniques, care | — | — |
| 545 | `technique_use_request` | Cultivation, divine, techniques, care | G152 | G151 |
| 546 | `technique_use_response` | Cultivation, divine, techniques, care | — | — |
| 547 | `techniques_learned_sync` | Cultivation, divine, techniques, care | — | — |
| 548 | `technique_equip_request` | Cultivation, divine, techniques, care | G151 | G150 |
| 549 | `technique_learn_request` | Cultivation, divine, techniques, care | G153 | G152 |
| 550 | `divine_status_request` | Cultivation, divine, techniques, care | G147 | G146 |
| 551 | `divine_blessing_request` | Cultivation, divine, techniques, care | G148 | G147 |
| 552 | `divine_action_response` | Cultivation, divine, techniques, care | — | — |
| 570 | `vendor_shop_open_request` | Generic NPC vendors | G292 | G298 |
| 571 | `vendor_shop_list_response` | Generic NPC vendors | — | — |
| 572 | `vendor_buy_request` | Generic NPC vendors | G293 | G299 |
| 573 | `vendor_sell_request` | Generic NPC vendors | G294 | G300 |
| 574 | `npc_dialogue_open` | Context, cryer and dialogue | — | — |
| 575 | `guest_register_request` | Account, trial, key | L1149 | L1136 |
| 576 | `guest_register_response` | Account, trial, key | — | — |
| 577 | `claim_key_request` | Account, trial, key | L1265 | L1252 |
| 578 | `claim_key_response` | Account, trial, key | — | — |
| 580 | `world_spawn_select` | World, movement, roster | G166 S115 | G170 S142 |
| 581 | `earth_body_contract` | Maps, planet, cities and world editing | G172 | G177 |
| 582 | `npc_reaction_event` | Entities and NPC awareness | — | — |
| 583 | `visible_carry_state` | Entities and NPC awareness | — | — |
| 584 | `incident_feedback` | Entities and NPC awareness | — | — |
| 585 | `earth_region_select` | Maps, planet, cities and world editing | G173 | G178 |
| 586 | `player_presence` | Entities and NPC awareness | — | — |
| 587 | `player_roster` | World, movement, roster | G171 S81 | G176 S96 |
| 588 | `player_name` | Entities and NPC awareness | — | — |
| 592 | `amber_renewal_snapshot` | Cultivation, divine, techniques, care | G279 | G285 |
| 593 | `technique_catalog` | Cultivation, divine, techniques, care | G154 | G153 |
| 594 | `technique_deck` | Cultivation, divine, techniques, care | G155 | G154 |
| 595 | `self_care` | Cultivation, divine, techniques, care | G156 | G155 |
| 608 | `player_leather_appearance` | Appearance and morphs | — | — |
| 620 | `dungeon_catalog_request` | Instances and dungeons | G132 | G131 |
| 621 | `dungeon_catalog_response` | Instances and dungeons | — | — |
| 622 | `dungeon_geometry_request` | Instances and dungeons | G133 | G132 |
| 623 | `dungeon_geometry_response` | Instances and dungeons | — | — |
| 624 | `dungeon_doors_request` | Instances and dungeons | G134 | G133 |
| 625 | `dungeon_doors_response` | Instances and dungeons | — | — |
| 626 | `dungeon_door_action` | Instances and dungeons | G135 | G134 |
| 627 | `dungeon_door_receipt` | Instances and dungeons | — | — |
| 628 | `dungeon_chests_request` | Instances and dungeons | G137 | G136 |
| 629 | `dungeon_chests_response` | Instances and dungeons | — | — |
| 630 | `dungeon_npcs_request` | Instances and dungeons | G139 | G138 |
| 631 | `dungeon_npcs_response` | Instances and dungeons | — | — |
| 632 | `panier_delivery_request` | Warion-specific services | G138 | G137 |
| 633 | `panier_delivery_response` | Warion-specific services | — | — |
| 634 | `register_trial_action` | Warion-specific services | G136 | G135 |
| 635 | `register_trial_result` | Warion-specific services | — | — |
| 636 | `warion_risk_query` | Warion-specific services | G170 | G175 |
| 637 | `warion_risk_state` | Warion-specific services | — | — |
| 638 | `warion_effect_state` | Warion-specific services | absent | — |
| 639 | `warion_element_state` | Warion-specific services | absent | — |
| 681 | `warion_eaux` | Warion-specific services | G196 | G202 |
| 682 | `warion_armory` | Warion-specific services | G197 | G203 |
| 683 | `warion_settlements` | Warion-specific services | G195 | G201 |
| 684 | `warion_climate` | Warion-specific services | — | — |
| 685 | `warion_surface` | Warion-specific services | — | — |
| 686 | `warion_season` | Warion-specific services | — | — |
| 687 | `warion_hydrology` | Warion-specific services | — | — |
| 688 | `warion_fire` | Warion-specific services | — | — |
| 689 | `warion_storm` | Warion-specific services | — | — |
| 690 | `warion_vortex` | Warion-specific services | — | — |
| 1690 | `city_runtime_binding` | Maps, planet, cities and world editing | G174 | G179 |
| 1691 | `character_mobility` | Movement abilities | G165 | G169 |
