"""Unit tests for persistent multiplayer guilds (Mission M7) in server/accounts."""
import http.client
import json
import os
import tempfile
import uuid
import time
import unittest
from ipaddress import IPv4Address
from socket import INADDR_LOOPBACK

from accounts import pg, proc

LOCAL_IPV4 = str(IPv4Address(INADDR_LOOPBACK))
BASE = int(os.environ.get("BS_GUILDS_TEST_PORT", "7855"))
DB_PORT, PORT = BASE, BASE + 1


def call(path, body):
    conn = http.client.HTTPConnection(LOCAL_IPV4, PORT, timeout=10)
    try:
        conn.request("POST", path, json.dumps(body).encode("utf-8"), {"Content-Type": "application/json"})
        resp = conn.getresponse()
        return resp.status, json.loads(resp.read().decode("utf-8"))
    finally:
        conn.close()


class PersistentGuildsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Never stop or remove the home of another run.
        folder = tempfile.TemporaryDirectory(prefix="guilds-", dir=os.environ.get("BS_TEST_ROOT", pg.LOCAL))
        cls.addClassCleanup(folder.cleanup)
        cls.home = pg.Home(os.path.join(folder.name, "db"), DB_PORT)
        # On Windows 3.13+ mkdir(0700) adds explicit system ACEs. Start with an empty
        # inheriting directory so Home.secure can set and verify the owner-only ACL.
        if os.name == "nt":
            os.mkdir(cls.home.path)
        cls.addClassCleanup(cls.home.stop)
        cls.home.init(log=lambda *a: None)
        if os.name == "nt":
            os.mkdir(os.path.join(cls.home.path, "outbox"))
        cls.keys = cls.home.keys()
        cls.addClassCleanup(proc.stop_service, cls.home)
        proc.start_service(cls.home, PORT, test_logins=True)
        cls.realm_key = cls.keys["realm_keys"]["1"]
        cls.instance = f"{int(time.time() * 1000)}-guildtest01"
        cls.ask = 1
        st, ans = cls.rcall("/realm/hello", {
            "name": "GuildRealm",
            "address": f"{LOCAL_IPV4}:{BASE + 3}",
            "limit": 32,
            "build": "1",
            "ai_names": [],
        })
        assert st == 200 and ans["ok"], ans

        cls.hero_a = cls._make_hero("guild_a", "Saelis")
        cls.hero_b = cls._make_hero("guild_b", "Vaenor")
        cls.hero_c = cls._make_hero("guild_c", "Orin")

    @classmethod
    def next_ask(cls):
        cls.ask += 1
        return cls.ask

    @classmethod
    def rcall(cls, path, extra):
        body = {"ask": cls.next_ask(), "realm": 1, "key": cls.realm_key, "instance": cls.instance, **extra}
        return call(path, body)

    @classmethod
    def _make_hero(cls, login, name):
        st, ans = call("/login", {"ask": cls.next_ask(), "kind": "test", "name": login, "key": cls.keys["test_login_key"]})
        assert st == 200 and ans["ok"], ans
        session = ans["session"]
        st, ans = call("/heroes/create", {
            "ask": cls.next_ask(),
            "session": session,
            "realm": 1,
            "name": name,
            "identity": {"race": "human", "class": "cl_knight", "sex": "male"},
        })
        assert st == 200 and ans["ok"], ans
        return ans["hero"]["id"]

    def test_full_guild_lifecycle_and_persistence(self):
        # Create guild
        create = {"hero": self.hero_a, "name": "Dawn Watch", "operation": uuid.uuid4().hex}
        st, ans = self.rcall("/realm/guild/create", create)
        self.assertEqual(ans.get("guild"), self.rcall("/realm/guild/create", create)[1].get("guild"))
        self.assertEqual(st, 200)
        self.assertTrue(ans["ok"], ans)
        gid = ans["guild"]["id"]
        self.assertEqual(ans["guild"]["name"], "Dawn Watch")
        self.assertEqual(ans["guild"]["leader"], self.hero_a)
        self.assertEqual(len(ans["guild"]["members"]), 1)

        # Duplicate name (case-insensitive) refused
        st, dup = self.rcall("/realm/guild/create", {"hero": self.hero_b, "name": "dawn watch"})
        self.assertFalse(dup["ok"])
        self.assertEqual(dup["why"], "guild_name_taken")

        # Join B and C
        st, ans = self.rcall("/realm/guild/join", {"guild": gid, "hero": self.hero_b})
        self.assertTrue(ans["ok"], ans)
        st, ans = self.rcall("/realm/guild/join", {"guild": gid, "hero": self.hero_c})
        self.assertTrue(ans["ok"], ans)
        self.assertEqual(len(ans["guild"]["members"]), 3)

        # A new realm process must recover the roster, not just the guild name.
        self.__class__.instance = f"{int(time.time() * 1000)}-newrealm01"
        self.assertTrue(self.rcall("/realm/hello", dict(name="GuildRealm", address=f"{LOCAL_IPV4}:{BASE+3}",
                                                        limit=32, build="1", ai_names=[]))[1]["ok"])
        self.assertEqual(self.rcall("/realm/guild/info", {"hero": self.hero_b})[1]["guild"], ans["guild"])

        # Promote B to officer
        st, ans = self.rcall("/realm/guild/rank", {"actor": self.hero_a, "target": self.hero_b, "rank": "officer"})
        self.assertTrue(ans["ok"], ans)
        ranks = {m["hero"]: m["rank"] for m in ans["guild"]["members"]}
        self.assertEqual(ranks[self.hero_b], "officer")

        # Officer B kicks member C
        st, ans = self.rcall("/realm/guild/kick", {"actor": self.hero_b, "target": self.hero_c})
        self.assertTrue(ans["ok"], ans)
        self.assertEqual(len(ans["guild"]["members"]), 2)

        # Officer B cannot kick leader A
        st, ans = self.rcall("/realm/guild/kick", {"actor": self.hero_b, "target": self.hero_a})
        self.assertFalse(ans["ok"])
        self.assertEqual(ans["why"], "no_permission")

        for actor, target in [(self.hero_a, self.hero_b), (self.hero_b, self.hero_a)]:
            answer = self.rcall("/realm/guild/rank", {"actor": actor, "target": target, "rank": "leader"})[1]
            self.assertEqual(answer["guild"]["leader"], target)
        # Leader A leaves -> officer B automatically becomes leader
        st, ans = self.rcall("/realm/guild/leave", {"hero": self.hero_a})
        self.assertTrue(ans["ok"], ans)
        self.assertFalse(ans["disbanded"])
        self.assertEqual(ans["new_leader"], self.hero_b)
        self.assertEqual(ans["guild"]["leader"], self.hero_b)

        # Restart service and verify guild persisted in PostgreSQL
        proc.stop_service(self.home)
        proc.start_service(self.home, PORT, test_logins=True)
        st, ans = self.rcall("/realm/guild/info", {"hero": self.hero_b})
        self.assertTrue(ans["ok"], ans)
        self.assertEqual(ans["guild"]["name"], "Dawn Watch")
        self.assertEqual(ans["guild"]["leader"], self.hero_b)
        self.assertEqual(len(ans["guild"]["members"]), 1)

        # Last member leaves -> guild disbanded
        st, ans = self.rcall("/realm/guild/leave", {"hero": self.hero_b})
        self.assertTrue(ans["ok"], ans)
        self.assertTrue(ans["disbanded"])
        st, ans = self.rcall("/realm/guild/info", {"hero": self.hero_b})
        self.assertTrue(ans["ok"], ans)
        self.assertIsNone(ans["guild"])

    def test_trade_both_records_or_neither_and_lost_reply(self):
        def admit(name, hero):
            login = call("/login", dict(ask=self.next_ask(), kind="test", name=name,
                                        key=self.keys["test_login_key"]))[1]
            ticket = call("/enter", dict(ask=self.next_ask(), session=login["session"], hero=hero))[1]
            return self.rcall("/realm/ticket", {"ticket": ticket["ticket"]})[1]

        heroes = [("guild_a", self.hero_a), ("guild_b", self.hero_b)]
        sides = []
        for i, (name, hero) in enumerate(heroes):
            current = admit(name, hero)
            before = dict(hero=hero, visit=current["visit"], version=current["record"]["version"],
                          level=1, place="yard", sections={"bag": {"silver": 10, "loaves": 1-i}})
            saved = self.rcall("/realm/save", before)[1]
            sides.append(dict(before, version=saved["version"], sections={"bag": {"silver": 12-4*i, "loaves": i}}))
        trade = {"operation": uuid.uuid4().hex, "records": sides}
        # Fail on the second UPDATE. A partial write would make the retry below fail its first version check.
        for bad, why in [({"version": -1}, "version_old"), ({"visit": -1}, "not_here"), ({"level": 0}, "bad_request")]:
            attempt = dict(trade, records=[sides[0], dict(sides[1], **bad)])
            self.assertEqual(self.rcall("/realm/trade", attempt)[1]["why"], why)
        self.assertEqual(self.rcall("/realm/trade", dict(trade, records=[sides[0]]*2))[1]["why"], "bad_request")
        first = self.rcall("/realm/trade", trade)[1]
        self.assertEqual(first["versions"], [s["version"]+1 for s in sides])
        proc.stop_service(self.home)
        proc.start_service(self.home, PORT, test_logins=True)
        self.assertEqual(self.rcall("/realm/trade", trade)[1]["versions"], first["versions"])
        self.assertEqual(self.rcall("/realm/trade", dict(trade, records=sides[::-1]))[1]["why"], "bad_request")
        self.__class__.instance = f"{int(time.time() * 1000)}-tradeend01"
        self.assertTrue(self.rcall("/realm/hello", dict(name="GuildRealm", address=f"{LOCAL_IPV4}:{BASE+3}",
                                                        limit=32, build="1", ai_names=[]))[1]["ok"])
        for i, (name, hero) in enumerate(heroes):
            record = admit(name, hero)["record"]
            self.assertEqual(record["version"], first["versions"][i] + 1)  # admission advances once
            self.assertEqual(record["sections"], sides[i]["sections"])


if __name__ == "__main__":
    unittest.main()
