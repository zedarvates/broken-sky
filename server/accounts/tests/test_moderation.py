"""2C.1 directory and 2C.2 sanctions, isolated local PostgreSQL."""
import os
import secrets
import time
from . import test_service as base


def setUpModule():
    base.HOME = os.path.join(base.pg.LOCAL, "test-2c-" + secrets.token_hex(5))
    os.mkdir(base.HOME, 0o755)
    base.home = base.pg.Home(base.HOME, base.DB_PORT)
    base.home.init(log=lambda *a: None)
    base.keys = base.home.keys()
    try:
        os.mkdir(os.path.join(base.HOME,"outbox"), 0o755)
        base.start_service()
    except BaseException:
        base.home.stop()
        raise


def tearDownModule():
    base.tearDownModule()


class Moderation(base.Case):
    def setUp(self):
        super().setUp()
        self.owner = base.Client().login("modowner")
        self.staff = self.owner.hero(1, "Sylvar")
        self.r1.ticket(self.owner.enter(self.staff)["ticket"])
        self.player = base.Client().login("modplayer")
        self.h = self.player.hero(1, "Bronwen")
        self.other = self.player.hero(1, "Corwin")

    def act(self, command, words="", **kw):
        args = dict(command=command, words=words, operation=secrets.token_hex(16),
                    actor=self.staff, visit=self.r1.visits[self.staff], staff=[self.staff],
                    target=self.player.account, role="admin")
        args.update(kw)
        return self.r1.rcall("/realm/moderation", **args)

    def test_directory(self):
        panel = self.act("directory","all|Bro",target=0)["panel"]
        self.assertIn("Bronwen|2|Offline", panel)
        self.assertNotIn("Sylvar", panel)
        self.assertIn("Corwin",self.act("profile")["panel"])
        self.assertIn("Sylvar",self.act("directory","staff|",target=0)["panel"])
        self.refused(self.act("profile",visit=-1),"admin_denied")
        self.refused(self.act("banaccount","15|Spam|0",target=self.owner.account),"admin_denied")
        self.refused(self.act("banaccount","0|Spam|0",role="gm"),"admin_denied")
        self.refused(self.act("warn","Spam",role="read"),"admin_denied")

    def test_sanctions(self):
        ticket = self.player.enter(self.h)["ticket"]
        op = secrets.token_hex(16)
        answer = self.act("banaccount","0|Spam|0",operation=op)
        self.assertTrue(answer["ok"],answer)
        self.assertEqual(self.act("banaccount","0|Spam|0",operation=op)["panel"],answer["panel"])
        self.refused(self.r1.ticket(ticket),"realm_banned")
        self.refused(self.player.enter(self.other),"realm_banned")
        base.proc.stop_service(base.home)
        base.start_service()
        self.refused(self.player.enter(self.h),"realm_banned")
        event = answer["panel"].split("B|")[1].split("|")[0]
        self.assertIn("lifted",self.act("unban",event)["panel"])
        self.assertTrue(self.player.enter(self.h)["ok"])
        self.assertTrue(self.act("banhero",f"15|Spam|{self.h}")["ok"])
        self.refused(self.player.enter(self.h),"realm_banned")
        self.assertTrue(self.player.enter(self.other)["ok"])
        with base.admin() as c:
            c.execute("UPDATE realm_discipline SET until_at=clock_timestamp()+interval '200 ms' WHERE hero=%s",(self.h,))
        time.sleep(.3)
        self.assertTrue(self.player.enter(self.h)["ok"])

    def test_firewall(self):
        ticket = self.player.enter(self.h)["ticket"]
        for role in ("gm", "read"):
            self.refused(self.act("iplist", role=role), "admin_denied")
            self.refused(self.act("ipblock", "192.0.2.1|15|Spam", role=role), "admin_denied")
        for value in ("0.0.0.0", "224.1.1.1", "192.0.2.0/24", "bad", "fe80::1%12"):
            self.refused(self.act("ipblock", value + "|15|Spam"), "bad_request")
        op = secrets.token_hex(16)
        rule = self.act("ipblock", "::ffff:192.0.2.1|0|Spam", operation=op)["panel"]
        self.assertIn("192.0.2.1|Spam", rule)
        self.assertIn("Permanent", rule)
        self.assertEqual(self.act("ipblock", "::ffff:192.0.2.1|0|Spam", operation=op)["panel"], rule)
        self.refused(self.act("ipblock", "192.0.2.1|15|Spam"), "already_banned")
        base.proc.stop_service(base.home)
        base.start_service()
        self.refused(self.r1.ticket(ticket), "ip_restricted")
        self.refused(self.r1.rcall("/realm/ticket", ticket=ticket, peer="192.0.2.1"), "ip_restricted")
        self.assertTrue(self.r1.rcall("/realm/ticket", ticket=ticket, peer="192.0.2.2")["ok"])
        self.assertIn("192.0.2.1", self.act("iplist", "192.0.2.1", target=0)["panel"])
        rid = int(rule.split("\nI|")[1].split("|")[0])
        self.assertNotIn("192.0.2.1", self.act("ipremove", target=rid)["panel"])
        self.refused(self.act("ipremove", target=rid), "ban_unknown")
        self.assertIn("2001:db8::1", self.act("ipblock", "2001:db8::1|15|Rules")["panel"])
        with base.admin() as c:
            c.execute("UPDATE realm_ip_rules SET until_at=clock_timestamp() WHERE until_at IS NOT NULL")
        self.assertNotIn("2001:db8", self.act("iplist", target=0)["panel"])

    def test_staff(self):
        self.refused(self.act("setgrade", "Player", target=self.owner.account), "admin_denied")
        self.refused(self.act("setgrade", "Owner", role="gm"), "admin_denied")
        self.refused(self.act("setgrade", "Unknown"), "bad_request")
        op = secrets.token_hex(16)
        for _ in range(2):
            self.assertEqual(self.act("setgrade", "Game Master", operation=op)["grade"], 2)
        self.assertIn("Bronwen", self.act("directory", "staff|", target=0)["panel"])
        self.assertNotIn("Bronwen", self.act("directory", "all|", target=0)["panel"])
        base.proc.stop_service(base.home)
        base.start_service()
        self.assertEqual(self.r1.ticket(self.player.enter(self.other)["ticket"])["grade"], 2)
        gm = dict(actor=self.other, visit=self.r1.visits[self.other])
        self.refused(self.act("setgrade", "Owner", **gm), "admin_denied")
        self.refused(self.act("iplist", **gm), "admin_denied")
        self.refused(self.act("banaccount", "15|Rules|0"), "admin_denied")
        self.assertEqual(self.act("setgrade", "Player")["grade"], 0)
        self.refused(self.act("directory", "all|", **gm), "admin_denied")
        self.assertIn("Game Master > Player", self.act("profile")["panel"])
        for grade in ("Counselor", "Seer", "Developer", "Administrator", "Owner"):
            self.assertTrue(self.act("setgrade", grade)["ok"])
        self.refused(self.act("setgrade", "Player", **gm), "admin_denied")
        self.assertEqual(self.act("setgrade", "Player")["grade"], 0)
