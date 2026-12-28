"""Broken Sky evening transport. Protocol validation only, no game simulation."""
import json
import struct
import threading
import time
import unittest
from unittest.mock import Mock

from accounts.odycer_market import Gateway
from odycer.gateway import Link
from odycer.world import ProtocolError, WEST_FIELD, World


class Evening(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway.__new__(Gateway)
        self.gateway.lock = threading.Lock()
        self.world = Mock(runtime=42, nonce=123, zone=WEST_FIELD)
        self.link = Link(self.world)
        self.key = "T" * 43
        self.gateway.links = {self.key: self.link}
        self.header = struct.pack("!BBI", 1, 0, self.world.nonce)
        self.reply(close=False)

    def reply(self, **fields):
        data = dict(target=2**60, afk=False, combat=False, kick=False, close=False)
        self.world.receive.return_value = self.header + json.dumps(dict(data, **fields)).encode()

    def call(self, path="presence", **fields):
        return self.gateway.call("/uo/" + path, dict(session=self.key, ask=1, **fields), lambda _: None)

    def test_logout_before_poll_retires_bearer_and_waits_only_for_owner(self):
        self.world.account_id = 17
        self.assertEqual(self.call("logout"), {})
        self.assertEqual(self.world.send.call_args.args[1][6:], b"leave")
        self.world.close.assert_not_called()
        with self.assertRaises(KeyError):
            self.call("inventory")
        self.link.departed.wait = Mock(return_value=False)
        self.gateway.before_admission(18)
        self.link.departed.wait.assert_not_called()
        with self.assertRaises(OSError):
            self.gateway.before_admission(17)
        self.link.departed.wait.assert_called_once_with(13)
        self.assertIn(self.key, self.gateway.links)

    def test_wait_does_not_hold_registry_and_requires_peer_close(self):
        self.world.account_id = 17
        self.call("logout")
        self.reply(close=True)

        def finish(timeout):
            self.assertFalse(self.gateway.lock.locked())
            self.gateway._maintain(self.key, self.link)
            return self.link.departed.is_set()

        self.world.close.return_value = True
        self.link.departed.wait = finish
        self.gateway.before_admission(17)
        self.world.close.assert_called_once_with(wait_for_peer=True)
        self.assertNotIn(self.key, self.gateway.links)
        self.assertTrue(self.link.closed_by_peer)

    def test_unconfirmed_departure_is_not_success(self):
        self.world.account_id = 17
        self.call("logout")
        self.link.departed.set()
        with self.assertRaises(OSError):
            self.gateway.before_admission(17)

    def test_live_link_and_kick_never_grant_a_voluntary_handoff(self):
        self.world.account_id = 17
        self.link.departed.wait = Mock()
        self.gateway.before_admission(17)
        self.reply(kick=True)
        self.call(action="poll")
        self.gateway.before_admission(17)
        self.link.departed.wait.assert_not_called()
        self.world.close.assert_not_called()

    def test_disconnect_drains_snapshots_to_eof_or_timeout(self):
        for end, confirmed in ((b"", True), (TimeoutError(), False)):
            stream = Mock()
            stream.recv.side_effect = [b"update", end]
            world = World(stream)
            world.runtime = 1
            self.assertIs(world.close(wait_for_peer=True), confirmed)
            stream.sendall.assert_called_once_with(struct.pack("!IH", 2, 3))
            self.assertEqual(stream.recv.call_count, 2)
            self.assertLessEqual(stream.settimeout.call_args.args[0], 2)
            stream.close.assert_called_once()

    def test_personal_help_only_accepts_self_and_a_confirmed_boolean(self):
        for action in ("help_on", "help_off"):
            with self.assertRaises(ValueError):
                self.call(action=action, actor=43)
            with self.assertRaises(ValueError):
                self.call(action=action+" 43")
            self.reply(help_enabled=action == "help_on")
            self.assertIs(self.call(action=action)["help_enabled"], action == "help_on")
        self.reply(help_enabled=1)
        with self.assertRaises(ProtocolError):
            self.call(action="help_on")

    def test_scoped_f1(self):
        scope = dict(context="raid", boss=4, difficulty=100)
        patch = dict(evening=1, scope=scope, revision=2, key="damage", value=None)
        result = dict(evening=1, revision=3, rows=[dict(key="damage")])
        self.world.receive.return_value = self.header + json.dumps(result).encode()
        raw = json.dumps(patch)
        self.assertEqual(json.loads(self.call("rules", template=raw)["template"]), result)
        self.world.send.assert_called_once_with(512, b"\x01\x02" + self.header[2:] + raw.encode())
        for change in (dict(role="admin"), dict(value=True), dict(revision=-1),
                       dict(scope=dict(scope, difficulty=0)), dict(scope=dict(scope, actor=1))):
            with self.assertRaises(ValueError):
                self.call("rules", template=json.dumps(dict(patch, **change)))

    def test_no_client_authority(self):
        for action in ("lost", "leave", "rejoin", "reward", "kick", "vote 2", "vote 2 x\n", 1):
            with self.assertRaises(ValueError):
                self.call(action=action)
        with self.assertRaises(ValueError):
            self.call(action="poll", actor=3)
        self.world.send.assert_not_called()

    def test_disconnect_resume_preserves_transport_and_sequences(self):
        self.assertEqual(self.call(action="poll")["target"], str(2**60))
        self.link.input_id = 20
        self.link.last -= 5
        before = self.link.last
        self.gateway._maintain(self.key, self.link)
        self.assertTrue(self.link.detached)
        self.assertEqual(before, self.link.last)
        self.call(action="afk")
        self.assertFalse(self.link.detached)
        self.assertEqual(self.link.input_id, 20)
        self.assertEqual([x.args[1][6:] for x in self.world.send.call_args_list],
                         [b"poll", b"lost", b"rejoin", b"afk"])
        self.world.close.assert_not_called()

    def test_retired_handle_never_resumes_even_if_combat_continues(self):
        self.call(action="poll")
        self.assertEqual(self.call("logout"), {})
        self.world.close.assert_not_called()
        for path in ("presence", "inventory", "rules"):
            with self.assertRaises(KeyError):
                self.call(path, action="poll")
        self.reply(close=True)
        self.gateway._maintain(self.key, self.link)
        self.world.close.assert_called_once()
        self.assertNotIn(self.key, self.gateway.links)

    def test_long_absence_does_not_extend_bearer(self):
        self.call(action="poll")
        self.link.last = time.monotonic() - 61
        self.gateway._maintain(self.key, self.link)
        with self.assertRaises(KeyError):
            self.call(action="poll")

    def test_bad_nonce_closes_session(self):
        self.world.receive.return_value = self.header[:2] + bytes(4) + b"{}"
        with self.assertRaises(ProtocolError):
            self.call(action="poll")
        self.world.close.assert_called_once()

    def test_kick_retains_combat_presence(self):
        self.reply(kick=True)
        self.assertTrue(self.call(action="poll")["kick"])
        self.assertTrue(self.link.retired)
        self.world.close.assert_not_called()

    def test_safe_exit(self):
        self.reply(close=True)
        self.assertTrue(self.call(action="poll")["close"])
        self.world.close.assert_called_once()


def exercise_private_pair(request, sessions, views, mark, *, disposable=False):
    """Run on a fresh isolated fixture only, after admission of admin and player."""
    if not disposable or not __debug__:
        raise RuntimeError("Requires disposable test realm and enabled assertions")
    if len(set(sessions)) != 2 or len(views) != 2 or views[0]["actor"] == views[1]["actor"]:
        raise ValueError("Expected distinct sessions and actors")

    def call(n, path, **body):
        return request(path, session=sessions[n], **body)

    def pulse(n, action="poll"):
        return call(n, "presence", action=action)

    def config(n, context="outdoor", **change):
        scope = dict(context=context, boss=0, difficulty=0)
        reply = call(n, "rules", template=json.dumps(dict(evening=1, scope=scope, **change)))
        return json.loads(reply["template"]) if "template" in reply else reply

    mark("F1")
    assert config(1).get("denied") is True
    cat = config(0)
    assert cat["revision"] == 0 and len(cat["rows"]) == 115
    scopes = ("general", "outdoor", "dungeon", "raid", "pvp")
    connections = {ctx: sum(row["connected"] for row in config(0, ctx)["rows"]) for ctx in scopes}
    saved = config(0, key="leader_s", value=4, revision=0)
    assert saved["revision"] == 1
    try:
        assert config(0, key="leader_s", value=3, revision=0).get("denied") is True
        assert config(1, key="leader_s", value=3, revision=1).get("denied") is True
        mark("party")
        for n in (0, 1):
            assert pulse(n)["safe"]
        assert pulse(1, "afk")["afk"]
        assert not pulse(1, "back")["afk"]
        assert pulse(1, "safe")["remaining"] in (9, 10)
        assert pulse(1, "cancel")["remaining"] == -1
        call(0, "party/invite", sequence=1, target=views[1]["actor"])
        time.sleep(.5)
        call(1, "party/accept", sequence=1)
        party = call(0, "party", sequence=2)
        assert len(party["members"]) == 2 and party["leader"] == views[0]["actor"]
        before = [call(n, "inventory") for n in (0, 1)]
        assert all(bag["items"] and int(bag["silver"]) >= 0 for bag in before)
        mark("leader-offline")
        for _ in range(10):
            time.sleep(.9)
            pulse(1)
        offline = call(1, "party", sequence=3)
        assert offline["leader"] == views[1]["actor"]
        assert not next(m for m in offline["members"] if m["id"] == views[0]["actor"])["online"]
        mark("rejoin")
        assert not pulse(0)["close"]
        restored = call(0, "party", sequence=4)
        assert restored["leader"] == views[0]["actor"] and restored["party"] == party["party"]
        assert all(m["online"] for m in restored["members"])
        assert [call(n, "inventory") for n in (0, 1)] == before
    finally:
        reset = config(0, key="leader_s", value=None, revision=saved["revision"])
        assert reset["revision"] == 2
        assert next(row for row in reset["rows"] if row["key"] == "leader_s")["value"] == 60
    mark("collective")
    time.sleep(6)
    for n in (1, 0):
        assert not pulse(n)["close"]
    assert call(1, "party", sequence=5)["party"] == party["party"]
    assert [call(n, "inventory") for n in (0, 1)] == before
    for n in (1, 0):
        call(n, "logout")
    return party, before, dict(settings=len(cat["rows"]), connections=connections,
                               two_bags=True, two_silver=True, leader_restored=True,
                               temporary_leader=True, collective=True)


if __name__ == "__main__":
    unittest.main()
