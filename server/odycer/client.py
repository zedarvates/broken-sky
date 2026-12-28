"""Launch one isolated Unreal movement client against the local accounts service."""
import argparse
import getpass
import hashlib
import http.client
import json
import os
from pathlib import Path
import subprocess

from .kits import CLASSES


ZONE_MAP_SHA256 = "8a4348e9a17406c0e8d8db1d057ae413a93ca77e79d2122a9e6f74221be921d3"


def compatible_zone(project):
    try:
        with (project.parent / "Content/BrokenSky/Maps/L_Zone.umap").open("rb") as file:
            return hashlib.file_digest(file, "sha256").hexdigest() == ZONE_MAP_SHA256
    except OSError:
        return False


class LocalAccount:
    def __init__(self, port):
        self.port = port
        self.ask = 0
        self.session = ""

    def call(self, route, **fields):
        self.ask += 1
        if self.session:
            fields["session"] = self.session
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=45)
        try:
            conn.request("POST", "/uo/" + route, json.dumps(dict(fields, ask=self.ask)),
                         {"Content-Type": "application/json"})
            reply = conn.getresponse()
            if reply.status != 200:
                raise OSError("Accounts service unavailable")
            data = json.load(reply)
            if data.get("ask") != self.ask or data.get("ok") is not True:
                raise OSError("Accounts service refused " + route)
            return data
        finally:
            conn.close()


def launch_zone(command, env, account):
    # A cold L_Zone load can exceed the gateway idle lease. Read only the
    # character list until selection. This route closes once in the world.
    with subprocess.Popen(command, env=env) as game:
        for _ in range(8):
            try:
                return game.wait(timeout=15)
            except subprocess.TimeoutExpired:
                try:
                    account.call("heroes")
                except (OSError, ValueError):
                    break
        return game.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True, help="UE 5.9 installation directory")
    parser.add_argument("--port", type=int, default=7700)
    parser.add_argument("--hero", required=True, help="Existing UO character name")
    parser.add_argument("--create", action="store_true", help="Create this character if missing")
    parser.add_argument("--class", dest="hero_class", choices=CLASSES, help="Starting kit for a new hero")
    parser.add_argument("--welcome", action="store_true", help="Use the installed welcome quest fixture")
    parser.add_argument("--zone", action="store_true", help="Load L_Zone with a grid-enabled private server")
    region = parser.add_mutually_exclusive_group()
    region.add_argument("--west-field", action="store_true", help="Select the extended Dawnglade grid")
    region.add_argument("--hewnwood", action="store_true", help="Select the Riftway to Hewnwood")
    parser.add_argument("--shop", action="store_true", help="Show Alder's server-backed stall in West Field")
    args = parser.parse_args()
    if args.shop and not args.west_field:
        parser.error("--shop requires --west-field")
    if args.west_field and not args.zone:
        parser.error("--west-field requires --zone")
    if args.hewnwood and not args.zone:
        parser.error("--hewnwood requires --zone")
    if args.hero_class and not args.create:
        parser.error("--class requires --create")
    editor = args.engine / "Engine/Binaries/Win64/UnrealEditor.exe"
    project = Path(__file__).resolve().parents[2] / "game/BrokenSky.uproject"
    if not editor.is_file() or not project.is_file() or not 1 <= args.port <= 65535:
        parser.error("Check the engine path, game checkout and local port")
    if args.zone and not compatible_zone(project):
        parser.error("Missing or incompatible L_Zone map. Check the asset pack and grid version.")
    account = LocalAccount(args.port)
    try:
        account.session = account.call("login", username=input("UO user: "), password=getpass.getpass())["session"]
        rows = account.call("heroes")["heroes"]
        matches = [r["id"] for r in rows if r["name"] == args.hero]
        if not matches and args.create:
            options = {"class": args.hero_class} if args.hero_class else {}
            matches.append(account.call("create", name=args.hero, **options)["id"])
        if len(matches) != 1:
            parser.error("Expected one owned character with that exact name")
        level = "/Game/BrokenSky/Maps/L_Zone" if args.zone else "/Engine/Maps/Entry"
        command = [editor.resolve(), project, level + "?game=/Script/BrokenSky.BSOdycerMode",
                   "-game", "-BSNoLoading", "-NoLiveCoding", f"-BSAccountsPort={args.port}"]
        if args.welcome:
            command.append("-BSOdycerWelcome")
        if args.west_field:
            command.append("-BSOdycerWestField")
        if args.hewnwood:
            command.append("-BSOdycerHewnwood")
        if args.shop:
            command.append("-BSOdycerShop")
        env = dict(os.environ, BS_UO_TEST_SESSION=account.session, BS_UO_TEST_HERO=matches[0])
        if args.zone:
            return launch_zone(command, env, account)
        return subprocess.call(command, env=env)
    except (OSError, ValueError, KeyError):
        parser.error("Failed to start the UO client. Check the local service, credentials and editor build.")
    finally:
        if account.session:
            try:
                account.call("logout")
            except (OSError, ValueError):
                pass  # The game normally logs out first.


if __name__ == "__main__":
    raise SystemExit(main())
