"""Unit tests for persistent multiplayer guilds (Mission M7) in server/accounts."""
import http.client
import json
import os
import shutil
import time
import unittest
from ipaddress import IPv4Address
from socket import INADDR_LOOPBACK

from accounts import pg, proc

LOCAL_IPV4 = str(IPv4Address(INADDR_LOOPBACK))
HOME = os.path.join(pg.LOCAL, "test_guilds")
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
        old = pg.Home(HOME, DB_PORT)
        if os.path.exists(HOME):
            proc.stop_service(old)
            old.stop("immediate")
            shutil.rmtree(HOME)
        cls.home = pg.Home(HOME, DB_PORT)
        cls.home.init(log=lambda *a: None)
        cls.keys = cls.home.keys()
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
    def tearDownClass(cls):
        proc.stop_service(cls.home)
        cls.home.stop()
        shutil.rmtree(HOME, ignore_errors=True)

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
        st, ans = call("/login", {"ask": cls.next_ask(), "kind": "test", "login": login, "key": cls.keys["test_login_key"]})
        assert st == 200 and ans["ok"], ans
        session = ans["session"]
        st, ans = call("/heroes/create", {
            "ask": cls.next_ask(),
            "session": session,
            "realm": 1,
            "name": name,
            "race": "human",
            "class": "knight",
            "female": False,
        })
        assert st == 200 and ans["ok"], ans
        return ans["hero"]["id"]

    def test_full_guild_lifecycle_and_persistence(self):
        # Create guild
        st, ans = self.rcall("/realm/guild/create", {"hero": self.hero_a, "name": "Dawn Watch"})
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


if __name__ == "__main__":
    unittest.main()
