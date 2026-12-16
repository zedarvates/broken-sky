# Local multiplayer

This fork offers [optional Ultimate Odycer login](odycer/README.md). Local play remains the default.

The authoritative game runs in Unreal. [Network code](../game/Source/BrokenSky/Net) handles player requests and replication. The [two-client tests](../game/Tools/Tests) use their own server. They can run without creating an account.

## Accounts

[The service](accounts) is a separate Python project with PostgreSQL. It handles registration and password resets with a code by mail, local test logins, realm lists, hero names, one-use entry tickets and versioned saves. Its tests use a separate database. This repository contains the program and its tests. The scripts that run a public host and the address of any live realm are outside it.

The title screen offers an account only when `AccountsOrigin` in `game/Config/DefaultGame.ini` names a service. It is empty here, so the game starts in single player.

Run these commands from the repository root. Setup downloads portable PostgreSQL and installs [the Python packages](accounts/requirements.txt) into a private environment. Use an ordinary Windows user.

```powershell
python server/accounts/run.py setup
python server/accounts/run.py test
python server/accounts/run.py start --test-logins
python server/accounts/run.py status
python server/accounts/run.py stop
```

The service and database listen on the local IPv4 loopback interface on ports 7700 and 7701. Mail goes to a private `outbox` folder inside the service’s own files until a mail server is set there. Keep test logins on your machine. Tests need ports 7835 through 7839 by default.

The service creates its own files under `server/accounts/local/`. Keep that directory private. Never contribute its contents or a database copy. Use `python server/accounts/run.py backup` to save a copy. Restoring replaces the database. Stop the service and read `python server/accounts/run.py restore --help` before using it.
