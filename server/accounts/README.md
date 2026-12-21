# Accounts

See the [local server instructions](../README.md) for setup, isolated tests, ports and backups.
Run the tests from the repository root with `python server/accounts/run.py test`.

The server reads races, classes and sample names from [the game data](../../game/Content/BrokenSky/Data).
The [name rules](accounts/names.py) use the [denylist](accounts/denylist.txt) and a
[character equivalence table](accounts/lookalikes.json). The [name tests](tests/test_names.py)
compare them against a separate implementation and run without PostgreSQL.

To run just the name tests, change to this directory and run `python -m unittest tests.test_names`.

## Player screens

The [account walkthrough](../../wiki/pages/title.html#terms-of-use) shows the first agreement, a replacement edition and realm selection. The screens below use a private test service. Publishing a bulletin and renewing an agreement are independent operations.

| Terms of use | News |
| --- | --- |
| ![Sample French agreement before login](../../wiki/media/interface/agreement.webp) | ![French bulletin with a Back button](../../wiki/media/interface/news_fr.webp) |
| [Publish terms](../../docs/MENU_INVENTORY.md#publish-and-renew-on-a-test-realm) when the agreement changes. | [Publish a bulletin](#publishing-multilingual-news) for announcements. The reader has no acceptance step. |

## Publishing multilingual news

Install the updated accounts service and game client once. Set the client's `AccountsOrigin` to this service and allow `POST /news` through the same HTTPS proxy as `/terms`. The two documents have independent revisions. Publishing news never asks players to accept terms.

The default bulletin is [accounts/news.json](accounts/news.json). For a persistent publication outside the checkout, set `BS_NEWS_FILE` to the same absolute path for the service and publisher before startup. Use an existing directory and grant the service read access to the published file. Only a trusted local operator should have write access. For the first installation, publish a copy of the bundled example to that location.

Run these commands from `server/accounts` in the server's Python environment. Start with a separate copy of the current file, then edit the draft in UTF-8.

```powershell
$live = if ($env:BS_NEWS_FILE) { $env:BS_NEWS_FILE } else { 'accounts/news.json' }
Copy-Item -LiteralPath $live -Destination news-draft.json -Confirm
# Edit news-draft.json, then validate and publish.
python -m accounts.news check news-draft.json
python -m accounts.news publish news-draft.json
```

Give each issue an `edition` of 1–32 ASCII letters, digits, dots, underscores or hyphens. Put the complete plain text for each language in `texts`. Use `\n\n` between paragraphs. Supply all eleven keys, `en`, `fr`, `de`, `es-ES`, `it`, `pt-BR`, `ru`, `ja`, `zh-Hans`, `ko` and `ar`. Each translation must be nonempty and fit in 16 KiB of UTF-8 and 256 lines. The whole file must fit in 256 KiB. Check the translations for accuracy before publishing.

`publish` validates the draft again and atomically replaces the live file. Save the previous edition as a separate draft to roll back. The next request sees the new file without restarting the service or rebuilding the game. A revision covers the edition and every translation, independent of JSON formatting.

Players can only read. A request such as `POST /news` with `{"ask":1,"language":"fr"}` returns `ok`, `ask`, `edition`, `revision`, `language` and `text`. Language selection tries the full tag, its base language and finally English. An unreadable bulletin returns `unavailable`. Run `python -m unittest tests.test_news` to exercise publication and the player endpoint with an isolated file.
