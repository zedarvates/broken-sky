"""Two synthetic accounts on a disposable West Field realm, with a real game crash.

The isolated fixture owns the process and supplies the stop/start callbacks.
No production endpoints, process selection or credentials belong in this test.
"""

import math
import time


def exercise(req, sessions, heroes, login_as, zone, mark, evidence, *,
             crash, restart, deadlines, saved_position, disposable=False):
    if not disposable or not __debug__:
        raise RuntimeError("Requires a disposable two-player fixture and enabled assertions")
    assert len(set(sessions)) == len(set(heroes)) == len(sessions) == len(heroes) == 2

    def call(n, path, **fields):
        return req(path, session=sessions[n], **fields)

    def poll(n):
        return call(n, "friends", action="poll")

    def act(n, action, state):
        row, = [r for r in poll(n)["rows"] if r["state"] == state]
        return call(n, "friends", action=action, ticket=row["ticket"])["result"]

    def friends(books):
        labels = []
        for book in books:
            row, = book["rows"]
            assert row["state"] == "friend" and row["zone"] == "West Field"
            labels.append(row["name"])
        return labels

    mark("friends")
    host = call(1, "input", sequence=1, dx=0, dz=0)["position"]
    origin = call(0, "input", sequence=1, dx=0, dz=0)["position"]
    assert act(0, "add", "nearby") == "sent"
    assert act(1, "accept", "incoming_add") == "accepted"
    assert deadlines() == [0, 0]
    assert act(0, "visit", "friend") == "sent"
    assert deadlines() == [0, 0]
    mark("visit")
    requested = time.time_ns() // 1_000_000
    assert act(1, "accept", "incoming_visit") == "arrived"
    accepted = time.time_ns() // 1_000_000
    arrived = call(0, "input", sequence=2, dx=0, dz=0)["position"]
    books = [poll(0), poll(1)]
    before = deadlines()
    # No logout, clean shutdown, manual checkpoint or autosave wait here.
    crash()
    stopped = time.time_ns() // 1_000_000
    cold = deadlines()
    evidence.update(origin=origin, host=host, arrived=arrived, accepted_ms=accepted,
                    request_ms=requested, crash_ms=stopped, deadline_before=before,
                    deadline_cold=cold, remaining_before=[b["remaining"] for b in books])
    assert origin != arrived and math.isclose(math.dist(host[::2], arrived[::2]), 1, abs_tol=.01)
    assert requested <= before[0] - 1_800_000 <= accepted
    assert before[1] == 0 and cold == before
    assert 1790 <= books[0]["remaining"] <= 1800 and books[1]["remaining"] == 0
    labels = friends(books)

    mark("restart")
    restart()
    mark("relogin")
    restored = []
    for n in (0, 1):
        old = sessions[n]
        sessions[n] = login_as(n)
        assert sessions[n] != old
        view = call(n, "enter", hero=heroes[n], zone=zone)
        assert view["zone"] == zone
        restored.append(view["position"])
    evidence.update(restored=restored, postgres=saved_position())
    for actual in (restored[0], evidence["postgres"]):
        assert math.dist(actual, arrived) <= .01

    mark("cooldown")
    start = time.time_ns() // 1_000_000
    books = [poll(0), poll(1)]
    end = time.time_ns() // 1_000_000
    assert friends(books) == labels
    remaining = [b["remaining"] for b in books]
    evidence.update(poll_ms=[start, end], remaining_after=remaining,
                    retry=act(0, "visit", "friend"), deadline_after=deadlines())
    assert evidence["deadline_after"] == before and evidence["retry"] == "cooldown"
    assert 0 < remaining[0] < evidence["remaining_before"][0] and remaining[1] == 0
    assert math.ceil((before[0] - end) / 1000) <= remaining[0] <= math.ceil((before[0] - start) / 1000)
    # The host can still initiate a visit. Decline so no second trip is charged.
    assert act(1, "visit", "friend") == "sent"
    assert act(0, "decline", "incoming_visit") == "declined"
    assert deadlines() == before
    evidence.update(host_can_visit=True, reconnection_persistent=True)
    for n in (0, 1):
        call(n, "logout")
