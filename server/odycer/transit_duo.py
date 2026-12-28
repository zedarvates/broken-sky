"""Private West Field acceptance test. Only use fresh disposable accounts."""
import itertools
import math
import time

from .world import WEST_FIELD
from .zone import _segment


def exercise(call, views, grid, reconnect, *, disposable=False, handoff_at_maera=False):
    """Exercise the route or hand both funded characters to a private UE run.

    On handoff the caller owns the sessions and must close them before
    logging the same heroes into the two clients. No ticket has been bought.
    """
    if not disposable or not __debug__:
        raise ValueError("Requires disposable test accounts and enabled assertions")
    assert len(views) == 2 and views[0]["actor"] != views[1]["actor"]
    assert all(v["zone"] == WEST_FIELD for v in views)
    seq = [0, 0]
    players = range(2)

    def move(n, dx=0, dz=0, **fields):
        seq[n] += 1
        view = call(n, "input", sequence=seq[n], dx=dx, dz=dz, **fields)
        assert view["actor"] == views[n]["actor"] and view["sequence"] == seq[n]
        views[n] = view
        return view["transit"]

    def balances():
        return [int(call(n, "inventory")["silver"]) for n in players]

    def walk_to(x, z):
        left, top = grid["low"]
        width = grid["width"]
        paths = []
        for view in views:
            px, _, pz = view["position"]
            start = (round(pz * 2) - top) * width + round(px * 2) - left
            path = _segment(grid, start, x * 100, z * 100, 0)
            paths.append([((left+i % width)/2, (top+i//width)/2) for i in path[1:]])
        for pair in itertools.zip_longest(*paths):
            time.sleep(.125)
            for n, target in enumerate(pair):
                if target is None:
                    move(n)
                    continue
                for attempt in range(5):
                    px, _, pz = views[n]["position"]
                    dx, dz = round((target[0]-px)*2), round((target[1]-pz)*2)
                    assert abs(dx)+abs(dz) == 1
                    move(n, dx, dz)
                    px, _, pz = views[n]["position"]
                    if max(abs(px-target[0]), abs(pz-target[1])) < .25:
                        break
                    time.sleep(.15)
                else:
                    raise AssertionError("Server refused a ground step")

    def talk(n, role, action, number):
        actor = next(r["actor"] for r in views[n]["npcs"] if r["template"] == "bs_npc_" + role)
        reply = call(n, "quest", sequence=number, action=action, npc=actor)
        assert reply["result"] == "ok"

    for n in players:
        call(n, "presence", action="poll")
        assert move(n)["post"] == 1
        assert move(n, boarding=1, destination=3)["result"] == 4
        assert call(n, "quest", sequence=1, action="journal")["phase"] == "offered"
        talk(n, "hegga", "accept", 2)
    assert balances() == [0, 0]
    walk_to(151, -43)
    for n in players:
        assert move(n)["post"] == 2
        assert move(n, boarding=2, destination=1)["result"] == 5
        talk(n, "maera", "talk", 3)
    if handoff_at_maera:
        before = balances()
        for n in players:
            state = move(n)
            assert state["post"] == 2 and state["known"] & 3 == 3
            assert state["kind"] == 0 and int(state["silver"]) == before[n] >= state["air"]
        return dict(before=before, origin=2, destination=1)

    walk_to(165, -23)
    before = balances()
    assert min(before) >= 3
    for n in players:
        state = move(n)
        assert (state["post"], state["known"], int(state["silver"])) == (3, 7, before[n])
        assert (state["air"], state["road"], state["flight_ms"], state["ride_ms"]) == (2, 1, 14000, 5000)

    # The first rider transfers to the griffon. The second dismounts at Maera.
    started = time.monotonic()
    target = [1, 2]
    totals = [before[0]-3, before[1]-1]
    arrival = [None, None]
    visible = [set(), set()]
    kinds = [set(), set()]
    remaining = [65536, 65536]
    for n in players:
        assert move(n, boarding=3, destination=target[n])["result"] == 1
    while None in arrival:
        assert time.monotonic() - started < 35, "Arrival timed out"
        time.sleep(.12)
        for n in players:
            state = move(n)
            for peer in views[n]["peers"]:
                if peer["actor"] == views[1-n]["actor"]:
                    assert not {"silver", "known", "transit", "target"} & peer.keys()
                    visible[n].add(peer["mount"])
            if state["result"] == 1:
                assert arrival[n] is None and int(state["silver"]) == before[n]
                assert state["target"] == target[n] and 0 < state["left"] <= remaining[n]
                remaining[n] = state["left"]
                kinds[n].add(state["kind"])
            elif state["result"] == 2:
                assert arrival[n] is None and state["post"] == target[n]
                arrival[n] = round(time.monotonic() - started, 2)
                assert arrival[n] >= (18.9, 4.9)[n] and int(state["silver"]) == totals[n]
            else:
                assert arrival[n] is not None and state["result"] == 0
    assert kinds == [{1, 2}, {2}] and 2 in visible[0] and {1, 2} <= visible[1]
    assert balances() == totals
    for n in players:
        call(n, "logout")
    time.sleep(14)
    for n in players:
        views[n] = reconnect(n)
        seq[n] = 0
        state = move(n)
        assert state["post"] == target[n] and state["known"] == 7 and not state["kind"]
        x, _, z = views[n]["position"]
        assert math.dist((x, z), [(0, 0), (151, -43)][n]) < .02
    assert balances() == totals
    for n in players:
        call(n, "logout")
    return dict(before=before, after=totals, arrival_s=arrival, reconnected=True,
                observed_mounts=[sorted(row) for row in visible], charges=[3, 1])
