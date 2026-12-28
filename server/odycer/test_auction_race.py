"""Faults in scripted responses must not produce a successful race report."""
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import Mock

from .auction_race import LOAF, exercise


def fixture(winner=1, fault=None):
    """Fixed transcript, independent of which HTTP worker starts first."""
    wait_for_both = threading.Barrier(2, timeout=3)
    bread = [dict(id=str(n + 11), name=LOAF, quantity=2) for n in range(3)]
    lot = dict(lot="71", name=LOAF, quantity=2, unit=1, mine=False)

    def player(i, fresh):
        balance = [5, 5, 5]
        pile = [bread[i]]
        claimed = fresh
        sequence = 0

        def call(route, **kw):
            nonlocal claimed, sequence
            action = kw.get("action")
            response = dict(result="ok", action=action)
            if route == "market":
                sequence += 1
                assert kw["sequence"] == sequence
                response["sequence"] = sequence
            if action == "browse":
                response.update(listings=[lot] if i and sequence == 3 else [], more=False)
            elif action == "post":
                assert i == 0 and kw["item"] == bread[0]["id"]
                response.update(lot="71")
            elif action == "buy":
                assert kw["lot"] == "71"
                wait_for_both.wait()
                if i != winner and fault != "two winners":
                    response.update(result="conflict")
            elif action == "inbox":
                parcels = []
                if sequence > 2 and not claimed and i in (0, winner):
                    parcels.append(dict(mail=str(91+i), amount="0" if i else "2", quantity=2 if i else 0))
                response.update(parcels=parcels, more=False)
            elif action == "claim":
                if kw["mail"] != str(91+i):
                    if fault != "foreign":
                        response.update(result="conflict")
                else:
                    claimed = True
            if i == 0 and (fresh or sequence >= 3):
                balance[0] = 6 if claimed else 4
                pile.clear()
            if (fresh or sequence >= 4) and (i == winner or (fault == "loser charged" and i != 0)):
                balance[i] = 3
            if i == winner and claimed:
                if not (fault == "lost" and fresh):
                    pile[:] = [bread[i], bread[0]]
                if fresh and action == "claim" and fault == "duplicate":
                    pile.append(bread[0])
            return dict(response, silver=str(balance[i]), items=list(pile))

        return SimpleNamespace(session=f"{fresh}-{i}", call=call)

    def clients(fresh):
        return [player(i, fresh) for i in range(3)]

    return clients(False), lambda: clients(True)


class RaceTests(unittest.TestCase):
    def test_requires_disposable_distinct_sessions(self):
        same = Mock(session="same")
        for players, disposable in (([same]*3, False), ([same]*3, True), ([same], True)):
            with self.assertRaises(ValueError):
                exercise(players, None, disposable=disposable)
        same.call.assert_not_called()

    def test_either_buyer_can_win(self):
        for winner in (1, 2):
            with self.subTest(winner=winner):
                report = exercise(*fixture(winner), disposable=True)
                self.assertEqual(report["winner"], winner)
                self.assertEqual(report["bread"][winner], 4)
                self.assertEqual(report["silver"][3-winner], 5)

    def test_faults_are_detected(self):
        for fault in ("two winners", "loser charged", "foreign", "lost", "duplicate"):
            with self.subTest(fault=fault), self.assertRaises(AssertionError):
                exercise(*fixture(fault=fault), disposable=True)

    def test_reconnect_must_replace_sessions(self):
        players, _ = fixture()
        with self.assertRaises(AssertionError):
            exercise(players, lambda: players, disposable=True)
