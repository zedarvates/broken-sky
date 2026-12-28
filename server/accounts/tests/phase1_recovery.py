"""Integration checks for an isolated West Field fixture with two disposable accounts.

The caller supplies admitted characters and owns the private server's lifecycle.
Never pass production handles. This scenario interrupts the first TLS stream.
"""
import math
import socket
import time


def exercise(request, gateway, sessions, heroes, views, login_as, zone, mark, *, disposable=False):
    if not disposable or not __debug__:
        raise RuntimeError("Requires disposable test realm and enabled assertions")
    if len(sessions) != 2 or len(set(sessions)) != 2 or len(set(heroes)) != 2:
        raise ValueError("Expected distinct sessions and characters")

    def call(n, path, **body):
        return request(path, session=sessions[n], **body)

    def pulse(n):
        return call(n, "presence", action="poll")

    def read(n, sequence):
        journal = call(n, "quest", sequence=sequence, action="journal")
        bag = call(n, "inventory")
        assert journal["result"] == "ok" and bag["silver"] == journal["silver"] and bag["items"]
        return bag, journal["level"], journal["xp"], journal["badges"], journal["loaves"]

    mark("party")
    for n in (0, 1):
        assert pulse(n)["safe"]
    call(0, "party/invite", sequence=1, target=views[1]["actor"])
    time.sleep(.5)
    call(1, "party/accept", sequence=1)
    party = call(0, "party", sequence=2)
    assert len(party["members"]) == 2 and party["leader"] == views[0]["actor"]
    before = [read(n, 1) for n in (0, 1)]

    mark("gateway-zig")
    link = gateway.links[sessions[0]]
    with link.lock:
        # Drop TCP without asking the TLS wrapper to send a close notification.
        # The gateway still owns the descriptor and retires it on the next poll.
        socket.socket.shutdown(link.world.stream, socket.SHUT_RDWR)
    observed = []
    for i in range(14):
        time.sleep(1)
        pulse(1)
        group = call(1, "party", sequence=i+2)
        member = next(m for m in group["members"] if m["id"] == views[0]["actor"])
        observed.append([member["online"], member["hp"]])
    assert not observed[3][0] and observed[3][1] > 0
    mark("new-stream")
    old = sessions[0]
    sessions[0] = login_as(0)
    assert old != sessions[0]
    views[0] = call(0, "enter", hero=heroes[0], zone=zone)
    assert not pulse(0)["close"]
    restored = call(0, "party", sequence=1)
    assert restored["leader"] == views[0]["actor"] and restored["party"] == party["party"]
    assert {m["id"] for m in restored["members"]} == {v["actor"] for v in views}
    assert all(m["online"] for m in restored["members"])
    assert [read(0, 1), read(1, 2)] == before

    mark("friends")

    def social(n, action="poll", **extra):
        return call(n, "friends", action=action, **extra)

    def act(n, action, state):
        row = next(r for r in social(n)["rows"] if r["state"] == state)
        return social(n, action, ticket=row["ticket"])["result"]

    host = call(1, "input", sequence=1, dx=1, dz=0)["position"]
    origin = call(0, "input", sequence=1, dx=0, dz=0)["position"]
    assert act(0, "add", "nearby") == "sent"
    assert act(1, "accept", "incoming_add") == "accepted"
    assert act(0, "visit", "friend") == "sent"
    assert act(1, "accept", "incoming_visit") == "arrived"
    arrived = call(0, "input", sequence=2, dx=0, dz=0)["position"]
    assert origin != arrived and math.isclose(math.dist(host[::2], arrived[::2]), 1, abs_tol=.01)
    assert 1790 <= social(0)["remaining"] <= 1800 and social(1)["remaining"] == 0
    assert [read(0, 2), read(1, 3)] == before
    for n in (0, 1):
        call(n, "logout")
    return dict(tls_loss=True, wire=observed, returned=True, roles=True, inventory=True,
                level_xp=True, balances=True, friends=True, visit_position=arrived,
                gems_seen=[s[0].get("gems") for s in before],
                totals=[[len(s[0]["items"]), s[0]["silver"], *s[1:]] for s in before])
