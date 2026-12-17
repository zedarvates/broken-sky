# Duo — private paired playtests

Python 3.11+, standard library. Run from the Broken Sky checkout root.

    python -B -m server.odycer.bots
    python -B -m server.odycer.bots --realtime
    python -B -m unittest server.odycer.bots.test_duo server.odycer.test_gateway server.odycer.test_quest server.odycer.test_world

Default stdout is a JSON simulation trace. Exit 0 means the scenario completed,
1 indicates failure. Default time is virtual. Real time sleeps one second per
tick plus processing. Pass --profile PATH for a JSON file like duo.json.
Three stops use fixed fictional cues. The seed varies their location. The scout
keeps a short lead and the guardian chooses assistance, regrouping or gathering.
Memory lasts for this run. No graphics, live chat, combat, account writes or
server rewards in simulation. The result is a regression fixture, not evidence
of Unreal play or the time a human would need.

## Optional language experiment

--jev makes up to three billable HTTPS calls to TypeSafe System One with
TYPESAFE_API_KEY set in the process environment. Only the fixed French lines
in jev.py, the question and model name go out. No player or profile data.
Inspect source and signal in the events. Below 0.85 confidence, regroup.
An outage or malformed answer yields unavailable. Physical distress overrides
the classifier. The threshold is provisional. Test on representative labelled
cues before expanding the role of inference. The default uses authored cues.

## Two local HTTP pilots

    python -B -m server.odycer.bots --sandbox
    python -B -m unittest server.odycer.bots.test_system server.odycer.bots.test_duo server.odycer.test_gateway server.odycer.test_world server.odycer.test_zone server.odycer.test_client server.odycer.test_quest

The runner opens an ephemeral loopback listener for this run only. It uses
LocalAccount, the gateway Link, the binary quest codec and an in-memory world.
Each client owns one character. They wait for each other, accept the quest,
move to the second contact, turn in independently, log out, re-enter and
compare positions (1 cm tolerance), ownership and balances. The test expects
the catalogue reward (55 XP, 5 silver, one badge and two loaves per fresh hero). The first target
lies west of spawn, the second east. The test map is synthetic. No external
login, Zig server, disk persistence or AI inference is involved.

## Private UO run

Read docs/ODYCER_AUTHORITY.md and docs/ODYCER_QUEST.md. Use a disposable
private realm with the welcome fixture, loopback accounts gateway, two distinct
test accounts and fresh owned characters matching the profile. Never use a
player save. This mode moves characters and can permanently complete quests.

    python -B -m server.odycer.bots --private-uo-port 7700
    python -B -m server.odycer.bots --private-uo-port 7700 --grid "C:/private/broken_sky_zone.json"

Enter both logins at the prompts. No account creation. Flat mode needs a clear
path. Grid mode checks the pinned bake and local map, supplies the digest on
each admission and follows validated half-metre cells after acceptance.
The two pilots send only movement and journal intents after entering. They do
not send chat, group or transfer commands. The same reconnect checks apply.
Calls are sequential. A failure may leave one character further along. Inspect
both journals before reusing a fixture. There is no automatic replay.
The timeout is checked between rounds. Reconnection does not restart Zig.

## Two Unreal development clients

After permission to run the game, use a built UE 5.9 Development Editor
target. On Odin use the heavy coordination runner and a fresh log path.

    python -B -m server.odycer.bots --unreal "C:/Program Files/Epic Games/UE_5.9" --logs "C:/private/duo-run-01"

This launches two unattended Entry probes with NullRHI against the synthetic
HTTP world. Both use the positive quest probe. The westward approach lets each
probe observe the other moving west, then each travels east to finish. Require
two fresh logs, both exit codes zero, reciprocal movement, both welcome reward
markers and exactly one turn-in each. Unreal closes its probes on completion.
This mode does not test rendering, L_Zone, reconnect or Zig.

## Integration prompt

Run the sandbox and regression suite first. On an isolated disposable realm
with two fresh profiles, exercise the grid route and compare both journals
before and after reconnect. Record any rejected step without retrying it.
Keep session handles and account details out of reports. Preserve the private
build guards. Do not publish or modify player saves.

## West Field autonomous expedition

Use the West Field grid from docs/ODYCER_ZONE.md, a compatible private Zig
server with starting kits, creature templates, two fresh characters named
Aldric (mage) and Lyra (knight), and separate disposable accounts.
From the repository root run

    python -B -m server.odycer.bots.journey --grid C:/private/west.json --record C:/private/trip01 --memory C:/private/pair01 --jev

Use a new recording directory per run. Use the same private memory directory
only for the same pair across test resets. A second run needs fresh characters.
The local JSON files retain damage, assists, previous injuries, completed
journeys, landmarks and the last reward separately. A previously injured
guardian stays close on later trips. Do not share memory between teams.

The 16-minute target is paced in real time on open ground. The route is
computed from the grid and catalogue. Lyra leads and intercepts. Aldric closes
the gap during threats and uses Rune Bolt against Lyra's target. Only Zig
determines damage, defeat, experience and inventory. Five optional Jev requests classify scripted companion
reports with live threat count, injury and proximity. Set TYPESAFE_API_KEY
in the process environment for --jev. The API is billable. A timeout, missing
key or uncertain choice keeps the pair together. Immediate defense stays local.
No account data, world coordinates, memory files or chat are sent to Jev.

## Private duo support

Set UO_BROKEN_SKY_DUO=1 on the compatible Zig GameServer for an isolated
two-player West Field. Leave it unset for normal play. There is no party
membership check on this dedicated scenario. Never enable it on a public realm.
On a Driftstone kill, a living second contributor from the same encounter
must still be visible within 10 metres and have hit within 15 seconds.
The server splits the original kill XP, with any odd point going to the
finisher. Quest rewards and corpse ownership keep their existing rules.
The companion automatically treats the hero missing the most HP once per
shared kill, restoring up to 20 HP. Each character saves independently.

Read dialogues.txt during the walk or filter events.jsonl for dialogue,
shared_xp and recovery. Local authored replies follow remembered wounds,
assists and care. Each speaker remembers the last twelve lines they spoke.
The clients report net HP changes between snapshots, which can include
incoming damage. The Sky duo server log gives the actual heal. Clients
skip ambiguous level changes. The lines are local to the bots and do not
enter player chat or the Unreal HUD.

## Review captured states

After building the Development Editor and obtaining permission, run the
following under the Odin heavy runner with an unused output path.

    python -B -m server.odycer.bots.replay C:/private/trip01 "C:/Program Files/Epic Games/UE_5.9" C:/private/views01

This is a read-only presentation of three server snapshots on L_Zone.
The local replay does not reconnect to the realm or execute combat again.
Keep frames.jsonl and the actor IDs private. The presentation flags
-BSLocalLyra and -BSLyraActor=<runtime-id> select the existing HumanF body
for the knight. Default characters keep their existing appearance.
The private viewer records stills, not a continuous Unreal playthrough.
