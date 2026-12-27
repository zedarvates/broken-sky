# Broken Sky menu inventory

The comparison uses player tasks from [Blizzard's returning player guide](https://worldofwarcraft.blizzard.com/en-gb/news/24263354) and [character selection overview](https://worldofwarcraft.blizzard.com/en-us/news/24061008/). It covers the main MMO journeys, without reproducing another game's interface or assuming equivalent content. See the [title](../wiki/pages/title.html), [controls](../wiki/pages/controls.html) and [HUD](../wiki/pages/ui.html) for the existing experience. Status refers to the source, not a live realm.

## Find a screen

| Player task | Menu path | Illustrated guide |
| --- | --- | --- |
| Start without a realm | Play solo → New Hero or an existing hero | [Local heroes](../wiki/pages/title.html#play-solo) |
| Sign in to a realm | Terms of use → Login → Choose a realm | [First login and renewal](../wiki/pages/title.html#terms-of-use) |
| Read an announcement | News on the title screen or the hero list | [Eleven languages](../wiki/pages/news.html#languages) |
| Change language | Settings → General → Language | [Language picker](../wiki/pages/ui.html#language) |
| Find a game window | Escape → Adventure guide | [Available shortcuts](../wiki/pages/ui.html#adventure-guide) |

The screenshots come from the Unreal development client at 1280 × 720. The account screens use a private test service. The plain terrain behind some windows belongs to the development map. Open an image in the [offline interface guide](../wiki/hub/interface.html) to inspect the controls at full resolution.

![Account login with Play solo, Server / Realm and Settings on the left and News, Help and Credits on the right](../wiki/media/interface/login_en.webp)

**Local or online play.** On the account screen, Play solo skips online login. Without an accounts service the local form appears instead. Watch intro remains grey. Select [Help or Credits](../wiki/pages/title.html#title-links) for a working reader.

| First online launch | New edition during login |
| --- | --- |
| ![Test terms with Accept and Decline](../wiki/media/interface/agreement.webp) | ![Updated terms with a different edition identifier](../wiki/media/interface/renewal.webp) |
| Accept on the final page for the next login attempt. | Review the new edition before continuing to a realm. |

| Settings → General | Language |
| --- | --- |
| ![Language button at the upper right of General](../wiki/media/interface/general.webp) | ![Eleven languages with French selected](../wiki/media/interface/languages.webp) |
| The language button sits above the interface scale slider. | Pick a language by its own name. The interface updates immediately. |

| Escape menu | Adventure guide |
| --- | --- |
| ![Escape menu with the guide near the bottom](../wiki/media/interface/pause.webp) | ![Six enabled guide entries followed by eight unavailable entries](../wiki/media/interface/guide.webp) |
| Close the active window first, then press Escape. | Character, Bag, Skills, Quest log, Map and Settings open directly. |

## Menu coverage

| Journey | Available now | Behaviour and gaps |
| --- | --- | --- |
| Launch | Local or account login, Settings, Quit | News, help, credits and reading terms in one column. Watch intro disabled pending media and a player. |
| Online agreement | Edition check on account realms | Automatic reader on first online launch and on renewal, preview from login, account-specific check before realm access. Disabled offline. |
| Account | Register, confirm, resend, forgot password, reset, logout | No account management or support tickets. No local passwords sent to the terms endpoints. |
| Server | Realm status, population, refresh, retries, direct host and ports | No unified queue or maintenance dashboard. Direct travel is a separate path. |
| Heroes | Select, create, customize, name check and enter | No cross-realm favourites, recovery or rename service. |
| System | Escape, resume, return to village, settings, title and quit confirmation | Adventure guide added. Add-ons opens the admin panel where that panel is allowed. No HUD editor or profiles. |
| Preferences | General, graphics, audio sliders, controls and key changes | Settings → General → Language is the only language selector, available from login and in game. Choose any of the eleven languages by its own name. No dedicated accessibility or audio-device screen. |
| Progression | Character, equipment and skills | Guide links to character and skills. Achievements opens the atlas record. No account-wide progression summary. |
| Exploration | Quest log, map, quest dialogue, boards, travel | Guide links to quests and map. Calendar disabled. No encounter journal. |
| Inventory | Bags, merchant, trainer, trade and item views | Guide links to bag. Professions opens the atlas on the class's skills. No auction house, mailbox or shared bank. |
| Social | Chat, party interactions, guild ledger and trading | Friends, group finder and raid roster disabled. No matchmaking or raid management. |
| Collection | Mount choice and stable | Collections disabled. No account-wide wardrobe, pets or toy catalogue. |
| Competitive | Combat HUD | No battleground queue, rankings or seasonal reward screen. |
| Assistance | First-time hints and controls | Launch help explains starting, Esc and key changes. No ticket submission. |

## Interaction and ownership

The title column keeps the skyline visible. The same button rectangles drive drawing and clicks. A dark modal uses a single paginated reader for news, credits, help and terms. Wheel, arrows and Page Up/Down turn pages. Escape closes or declines. Accept is explicit on the final page. The adventure guide under Escape separates working shortcuts from unavailable services. Disabled entries never trigger a request. Unimplemented services with no plausible entry point remain in this inventory.

The client uses Slate in SBSHudTitle.cpp and SBSHudMenus.cpp. BSAccountTitle.cpp uses the existing account request generation and session. The account service owns the publication in [terms.json](../server/accounts/accounts/terms.json). The sample terms cover all 11 client languages and require operator review before public use. Edition test-2 adds nine translations. Replacing test-1 changes the revision, so accounts using this fixture must accept again.

At online startup a new edition opens over login. An explicit click applies to the next login attempt only and the client sends the revision once authentication succeeds. A failed login discards the pending click. Registration and password recovery also clear it. A local SeenEdition preference suppresses the initial presentation after server acknowledgement. It never grants access. Another account on the same PC still has to accept when the server requests it. Decline returns to login and leaves solo available.

## News on the title and hero screens

| Edition A | Edition B |
| --- | --- |
| ![French test bulletin announcing road repairs](../wiki/media/interface/first.webp) | ![French test bulletin announcing the reopened road](../wiki/media/interface/second.webp) |
| The cliff road is closed. | The same client receives the new issue on reopening News. |

The examples are test announcements. Publishing an issue leaves the terms revision untouched. See [News and languages](../wiki/pages/news.html) for the hero list and all eleven translations.

The [accounts service bulletin](../server/accounts/accounts/news.json) supports all eleven game languages. Follow the [publication instructions](../server/accounts/README.md#publishing-multilingual-news) to check and replace an issue. Opening News on either screen requests the active language from `POST /news`, without login or session data. The language selector stays in Settings. Changing language while reading also refreshes the issue. Reopen News to see a new publication in the same language.

The reader keeps the last valid response per language until the client exits. It uses the bundled translation before the first successful response, including in offline play. News never gates access. The separate direct Odycer client has no account subsystem and keeps the bundled bulletin.

Use `menu_terms_languages.txt` with a fresh profile and the isolated accounts service to preview the eleven versions of the same terms revision. The scenario dismisses the initial prompt and never accepts the terms. Use `menu_news.txt` against an isolated accounts service to check eleven languages and solo. For `menu_live_news.txt`, send editions A and B on the first two opens, delay the third reply by two seconds, return C on the fourth, make the fifth unavailable and serve D in Japanese. Check that C survives both the delayed reply and the outage.

> For the separate direct Odycer client, identify the approved public endpoint for news. Connect the existing reader without a session, preserve offline fallback and test all eleven languages, publication changes and stale replies with isolated profiles. Leave the live service unchanged.

## Publish and renew on a test realm

1. Configure the normal account service and set AccountsOrigin in the test client's net settings. Empty means offline. The account service applies schema 6 at startup. Use a disposable home or the project's backup and migration procedure.
2. Optionally point BS_TERMS_FILE at a private operator-managed UTF-8 JSON file before starting the service. Start from the bundled example. The edition uses 1–32 ASCII letters, digits, dot, underscore or dash. Each text is nonempty plain text up to 16 KiB. English is required. Language fallback goes from exact tag to base language to English.
3. Edit a temporary sibling file and replace the published file atomically. Use a new unique edition even when reissuing identical wording. The revision covers the edition and all translations. A change to any translation renews the whole set. Formatting JSON alone does not. No player endpoint edits the file. Invalid or missing documents block access.
4. POST /terms with ask and language returns edition, revision, language and text. POST /terms/accept with ask, session and revision records the current edition, revision and server timestamp on that account. Repeating the same acceptance preserves the timestamp. Only the latest receipt is retained. A stale revision yields terms_required. Refusal logs out without creating a receipt.
5. The server checks /realms, /heroes, /name, /heroes/create and /enter. A renewal sends the player back to the reader and then to realm selection. It does not replay a create or enter, expel an active character or revoke tickets already issued. Local test identities are exempt. No public game configuration is changed here.

## Verification

Run the following from the repository root with the documented toolchain and separate, disposable test data.

Run `Tools/Tests/menu_matrix.txt` offline on L_Dev at 1280 × 720, with a new test profile. It switches through all eleven languages, opening the title, help, credits, bundled news, graphics, controls, general settings and pause menu. Expect 88 images, 22 successful language checks and zero lost rows or shortened lines in the final `BSUICuts` report. Compare the highlighted settings tab in each capture. Run `menu_languages.txt` separately to test the picker by clicking it.

For Unreal Editor 5.9 in standalone game mode, the game runner and capture pipeline skip editor-only widget storage and texture authoring tools. Regular editor sessions keep their plugins. The Python name of the item stat enum is `BSItemStatKind` to distinguish it from the `BSItemStat` struct.

```powershell
python -B -m unittest discover -s server/accounts/tests -t server/accounts -p test_terms.py
python -B -m unittest discover -s server/accounts/tests -t server/accounts -p test_news.py
python -B game/Tools/Tests/check_menus.py
python -B game/Tools/Loc/loc.py check --strict
python -B game/Tools/Lang/lang_check.py --strict
python -B docs/visual-review/pipeline.py builds/visual/menus/base --test Tools/Tests/menu_review.txt --revision before --note "Title and guide before"
pwsh -File game/Tools/build.ps1
python -B docs/visual-review/pipeline.py builds/visual/menus/v01 --test Tools/Tests/menu_review.txt --base builds/visual/menus/base --revision after --note "Title and guide after"
```

Capture the baseline before rebuilding. Use the project's offscreen option when required. Inspect all nine views per build and run smoke and lang_switch separately. On a private accounts service, check two new accounts, refusal, retry, acceptance on one device, reconnect on another, a changed edition while reading and a changed edition before entry. Inspect both clients under delay and loss. Verify that only the session owner gains access.

## Integration prompt for the separate gateway

> Trace the direct Odycer /uo/login and world admission paths and manual host travel. Identify their authenticated account IDs and trust boundaries. Design a server-enforced edition check equivalent to the account realm flow, including reconnects, issued tickets, stale editions and refusal. Keep solo usable offline, protect the local admin tools, exercise two clients on isolated data, capture matching screens and report any remaining bypasses. Do not publish or change live accounts.

The separate Zig gateway, active-session revocation, historical consent ledger, in-game publication editor, group matching and media playback are outside this integration.
