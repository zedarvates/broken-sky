# Broken Sky integration prompts

[Français](PROMPTS_FR.md)

## Document every visible change

```text
Read AGENTS.md and docs/visual-review/GUIDE.md. Before editing a visible feature, preserve its baseline screenshots, revision, log and reproduction settings. Obtain the project permissions required for launches. After each visible milestone repeat the same scenario, camera, time, resolution and player state. Compare each shot against its baseline with review.py in a new directory. Inspect each image and deliver a side-by-side PNG, an animated WebP when pixels differ, sources, benefits, defects and remaining checks. For network changes inspect both clients and distinguish server confirmation from prediction. For invisible changes report the relevant tests. If evidence is missing, explain why and give the exact reproduction command. Do not substitute historical illustrations for new evidence. Include a standalone prompt for each unused server capability. Do not publish.
```

## 1 · Explain quest refusals

```text
Read AGENTS.md, docs/ODYCER_QUEST.md and BSOdycerMode.cpp. Add localized advice to private Odycer mode using the latest /uo/quest result. Reuse RequestQuest and its sequence. Suggest moving closer for out_of_range, refreshing the journal for wrong_stage, hiding stale data for stale and hiding the objective for not_installed. Clear the hint on success. Never retry automatically or award locally. Preserve solo and development guards. Update all languages. Test delayed responses after reconnect and verify advice stays private with two disposable accounts. Deliver tests and matching screenshots without publishing.
```

## 2 · Nearby player radar

```text
Read AGENTS.md, docs/ODYCER_CLIENT.md and BSOdycerMode.cpp. Add an optional north-up radar to private Entry mode using Peers and Confirmed. Convert Unreal centimetres to metres. Use visible players from the latest snapshot. Hide identifiers and predicted positions. Remove absent peers, clear after two seconds without updates and reset on disconnect. Preserve solo. Test four directions, missing updates and recovery. Confirm opposing movements with two private clients. Document the command and matching views from both clients. Do not publish.
```

## 3 · Personal reward receipt

```text
Follow AGENTS.md and docs/ODYCER_QUEST.md. In the private Odycer client show a localized receipt once on the confirmed transition from active to completed for The Reeve’s Welcome. Reuse /uo/quest. Preserve the precision of decimal XP and silver strings and compare badge and loaf counts in the bag. Show observed changes without attributing every delta to the quest. If no baseline exists show totals only. Never change balances locally. Test large numbers, duplicate replies, reconnect after completion and two independent players. Preserve solo. Deliver tests and a visual comparison without publishing.
```

## 4 · Shared quest design

```text
Review AGENTS.md, docs/ODYCER_QUEST.md, server/odycer/quest.py and the Ultimate Odycer JSON templates. Check support for consent-based quest invitations. If missing, propose a versioned contract and isolated tests for invitation, refusal, expiry, disconnect and concurrent acceptance. Keep progress individual and rewards unique per player under server control. Never send unsupported actions to /uo/quest. Keep the UI disabled without advertised support. If compatible support exists, reuse the documented loader and protocol in the private client and test two disposable accounts. Document simulated and verified behavior separately. Do not publish.
```
