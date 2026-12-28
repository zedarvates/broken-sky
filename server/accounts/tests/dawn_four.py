"""Opt-in rehearsal with four freshly admitted disposable West Field heroes."""
import time


def exercise(request, sessions, views, mark, *, disposable=False):
    if (not disposable or not __debug__ or len(sessions) != 4 or len(set(sessions)) != 4
            or len(views) != 4 or len({v["actor"] for v in views}) != 4):
        raise ValueError("Four isolated test characters required")

    def call(i, path, **kwargs):
        return request(path, session=sessions[i], **kwargs)

    def state(i, seq):
        bag = call(i, "inventory")
        view = call(i, "quest", sequence=seq, action="journal")
        return len(bag["items"]), int(view["silver"]), int(view["xp"])

    mark("four-party")
    before = [state(i, 1) for i in range(4)]
    for i in range(1, 4):
        call(0, "party/invite", sequence=i, target=views[i]["actor"])
        time.sleep(.35)
        call(i, "party/accept", sequence=1)
    time.sleep(.4)
    for i in range(4):
        assert len(call(i, "party", sequence=4)["members"]) == 4

    sequences = [0]*4
    copies = ["0"]*4

    def send(i, action="poll", **args):
        sequences[i] += 1
        view = call(i, "crypt", action=action, sequence=sequences[i],
                    copy="0" if action == "enter" else copies[i], **args)
        assert view["status"] in ("inside", "cleared", "outside"), (action, i, view["status"])
        if action == "enter":
            copies[i] = view["instance"]
        if view["status"] != "outside":
            assert view["instance"] == copies[i]
        return view

    mark("vestibule")
    slots = [send(i, "enter")["slot"] for i in range(4)]
    assert sorted(slots) == list(range(4))
    left, right, *attackers = sorted(range(4), key=slots.__getitem__)
    assert len(set(copies)) == 1 and send(0)["phase"] == "watch"
    for target in ("watch1", "watch2"):
        for i in range(4):
            send(i, "attack", target=target)
        time.sleep(1.05)
    assert send(1)["phase"] == "gate"
    mark("sanctuary")
    assert send(0, "use")["phase"] == "keeper"
    for _ in range(3):
        for i in range(4):
            send(i, "attack", target="keeper")
        time.sleep(1.05)
    assert send(1)["phase"] == "shield"
    assert send(2, "attack", target="keeper")["actors"][-1]["hp"] == 420
    for _ in range(2):
        send(left, "move", direction=2)
        send(right, "move", direction=3)
        time.sleep(.2)
    mark("two-braziers")
    for _ in range(85):
        send(left, "use")
        view = send(right, "use")
        if view["phase"] != "shield":
            break
        for i in attackers:
            guard = next((r["actor"] for r in view["actors"] if r["kind"] == 1), None)
            send(i, "attack", target=guard) if guard else send(i)
        time.sleep(.24)
    assert view["phase"] == "keeper"
    mark("frenzy")
    seen = set()
    for _ in range(12):
        time.sleep(1.05)
        for i in range(4):
            view = send(i, "attack", target="keeper")
            seen.add(view["phase"])
        if "chest" in seen:
            break
    assert {"frenzy", "chest"} <= seen
    mark("chest")
    for i in range(4):
        assert send(i)["eligible"] == 1
        if i != 3:
            send(i, "use")  # ignore the first reply
            view = send(i, "use")
            assert (view["paid"], view["gold"], view["xp"]) == (1, 5, 20)
        assert send(i, "leave")["status"] == "outside"
        assert send(i, "leave")["status"] == "outside"
    mark("return")
    after = [state(i, 2) for i in range(4)]
    for i, (items, gold, xp) in enumerate(before):
        assert after[i] == (items+1, gold+5, xp+20), (i, before[i], after[i])
        reply = call(i, "input", sequence=1, dx=0, dz=0)
        assert int(reply["vitals"]["xp"]) == xp+20
    return {"before": before, "after": after, "cleared": 4}
