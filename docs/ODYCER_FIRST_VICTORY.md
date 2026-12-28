# First victory in the West Field

This extension belongs to the private Odycer profile. Export a fresh catalog with
`python -B -m server.odycer.catalog --output <new-fixture> --kits --creatures`
and stage the resulting quest and monster templates together. Use a matching
Zig server, gateway and Development client with both `-BSOdycerWelcome` and
`-BSOdycerWestField`. The client retains the existing quest panel. No realm
add-on or extra tracker is needed.

Talk to Hegga and then Maera. Use F when offered, or E if loot or gathering
takes priority. Follow the arrow to the West Field. The arrow switches to the
selected Driftstone or the nearest visible one. Tab changes targets and 1
uses the primary attack. Fight alone or help without joining a party.
As a Mender, use V to cycle nearby players and look for the green cross.
Press 2 and stand still for two seconds to cast Mending Light on a wounded
fighter within 30 m and in line of sight. The feedback shows actual HP
restored. No attack or party is required from the healer.
As a Knight with the starter shield equipped, use V to select another
player (gold shield) and T to guard them. Stay within 3 m and in sight.
The next Driftstone blow within 3 seconds can be reduced. The feedback
shows HP saved. The cooldown is 8 seconds from activation. This West Field
action is available at level 1, independently of Shield Rush and Stand Fast.
The counter stays at 0/1 until the server confirms the reward.

## Server contract

* On the terrain profile the existing 51-byte reply 71 uses phase 4 for
  Maera's follow-up and phase 5 after completion. Phase 4 carries the first
  reachable camp spawn in the existing X, Z and height fields. Phases 0–3
  retain their previous meaning. The gateway reports welcome as completed
  and adds first_victory (active or completed). A missing template retains
  the welcome-only behavior. No client claim, participant list or amount.
* Each live spawn tracks recent positive committed hits independently of the
  optional private duo flag. A helper must have completed the welcome quest
  when hitting and still have the same confirmed public-world session,
  character selection and nonce at death, within 15 seconds of the hit.
  A leash reset or respawn discards hits. Up to 64 distinct recent contributors
  are retained per spawn. The finishing blow is checked separately.
* Mending Light uses combat actions 7 (start) and 0x87 (receipt) with
  sk_mending_light on /attack and /cast-result. The server checks identities,
  distinct accounts, public world, live characters, class, weapon, range
  and sight at cast and resolution. A world tick applies the authored
  30–36 HP capped by missing health. Reply 44 carries the effective gain
  and final HP on success, zero XP. Only a read can return that receipt.
* Each spawn records up to 16 recent nonlethal wounds as ranges of missing
  HP. To qualify, restore at least one unspent HP from a wound inflicted by
  that exact spawn to someone who hit it. Both hit and wound must be
  within 15 seconds before healing. The healer must have finished Maera
  at heal time and retain the same public session and character until
  victory within 15 seconds. The patient's quest does not gate the healer.
  Separate partial heals can qualify independently. Support alone cannot
  serve as attack evidence for a chain of reciprocal heals.
* Interposition uses bs_interpose on /attack (8) and /cast-result (0x88).
  Server checks on intent and impact include separate accounts, public
  sessions, class, working off-hand shield, distance, sight and live actors.
  At most one guard can cover a target. The server plans the same blow
  twice using the same roll, once normally and once with half the incoming
  amount after equipment mitigation, rounded down. It commits only the
  guarded plan. Credit requires at least one actual HP saved after defense
  and HP caps. Only the remaining loss creates a healable wound.
  The one-shot receipt reports prevented HP, with no HP total or XP.
* The protected player must have damaged that same Driftstone within
  15 seconds before impact. The Knight must have finished Maera by impact
  and retain the same public session and character until victory within
  15 seconds. The Knight can earn the entire reward without an attack.
  Replaying an intent or reading a receipt cannot grant credit or shorten
  the cooldown. Support and attack credit share one entry per character.
* Admission happens on the kill. The existing kill event handles the finisher
  and the dedicated module submits a kill for each eligible helper. The
  non-repeatable quest bs_q_first_driftstone (710002) requires the welcome
  quest, one bs_cr_driftstone and pays 5 silver per character. QuestSystem
  defers completion through its normal character checkpoint. The journal
  reads that state. It never pays. The native combat XP and corpse rules
  remain separate. The HUD does not infer a reward amount from wallet totals.

## Reproduction and boundaries

Run `python -B -m unittest server.odycer.test_guard server.odycer.test_mending server.odycer.test_combat server.odycer.test_first_victory server.odycer.test_quest server.odycer.test_catalog server.odycer.test_creatures`.
In the private Zig tree run `zig test src/networking/handlers/broken_sky_first_victory.zig`.
To test the spell with its Fake host, put an unchanged copy of
`broken_sky_mending.zig` in a fresh temporary directory with empty
`broken_sky_kits.zig`, `broken_sky_zone.zig`, `broken_sky_food.zig` and
`broken_sky_presence.zig` files. Run `zig test -j1 -fllvm -flld broken_sky_mending.zig`
there. The same setup works for the two committed-damage tests in
`broken_sky_guard.zig`. The live imports otherwise reach beyond the standalone module root.
Check the Live host separately in the coordinated server build.
The isolated host models the kill producer and deferred save. It cannot
certify a real account checkpoint or the TLS connection.

For the integrated run use fresh disposable characters and the West Field
setup in [the client guide](ODYCER_CLIENT.md). Omit the old pre-Maera kill
probe. Capture matching 1280×720 views before and after the change at Hegga,
Maera, the field and the victory. Compare the solo path with two ungrouped
attackers, a Mender using only 2 and a nearby idle fourth character. Read
each wallet before and after death, after another kill and after a new session.
Expect +5, +5, +5, +0 on the first shared kill and no repeat quest payment.
Repeat with fresh characters, replacing the second attacker with a Knight
who only guards. Allow the first attacker to draw the Driftstone before
guarding. Verify positive prevented HP, then heal actual remaining damage.
Expect the same rewards. Check a missed lethal
response, a delayed projectile, a leash reset and a full bag. Use the
existing resume probe on both clients after reconnecting. Inspect each
image, including long labels, and time the human route separately.

Dawn Spark remains an attack. Proximity, joining a party, passive regeneration
and the optional duo heal grant no support credit. Before each new hit the
server reconciles prior wounds against actual HP to account for other healing.
This feature covers the first Driftstone quest only. There is no shared corpse claim.

**Integration prompt for support**

> In the private West Field profile, verify a non-attacking Mender and Knight,
> a fighter and a spectator across a kill, replay and reconnect. Repeat with
> a full target, interrupted cast, unrelated wound, passive heal, expired guard,
> removed shield and a guard that saves zero HP. Check independent quest
> checkpoints and capture the selected ally and HP feedback.
