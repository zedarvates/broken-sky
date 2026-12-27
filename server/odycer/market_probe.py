"""Assertions for an isolated HTTP fixture. Never use live player sessions."""
from collections import Counter
import secrets


def snapshot(bag):
    rows = {item["id"]: item for item in bag["items"]}
    if len(rows) != len(bag["items"]) or any(item["quantity"] <= 0 for item in rows.values()):
        raise AssertionError("Invalid item instances")
    return int(bag["silver"]), rows


def check_delta(before, after, price, name, change):
    gold, items = snapshot(before)
    balance, current = snapshot(after)
    if balance != gold - price:
        raise AssertionError("Wrong silver delta")
    added, removed = (current, items) if change == 1 else (items, current)
    if any(added.get(uid) != item for uid, item in removed.items()):
        raise AssertionError("Unrelated inventory change")
    delta = [item for uid, item in added.items() if uid not in removed]
    if len(delta) != 1 or delta[0]["name"] != name or delta[0]["quantity"] != 1 or delta[0]["equipped"]:
        raise AssertionError("Wrong item delta")
    return delta[0]["id"]


def exercise(request, sessions):
    """Use a fresh shop sequence per session. First hero at Alder, others at spawn."""
    if len(set(sessions)) != len(sessions) or len(sessions) not in (2, 4):
        raise ValueError("Expected distinct test sessions")
    buyer = sessions[0]
    counters = Counter()

    def trade(session, action, **kwargs):
        counters[session] += 1
        seq = counters[session]
        reply = request("shop", session=session, sequence=seq, action=action, **kwargs)
        assert (reply["sequence"], reply["action"]) == (seq, action)
        for key, value in kwargs.items():
            assert reply[key] == value
        return reply

    initial = [request("inventory", session=s) for s in sessions]
    menu = trade(buyer, "browse")
    assert menu["result"] == "ok" and len(menu["offers"]) == 3
    vendor = menu["vendor"]
    _, drink, snack = menu["offers"]
    purchase = dict(vendor=vendor, offer=drink["offer"], operation=secrets.token_hex(16))
    for other, bag in zip(sessions[1:], initial[1:]):
        denied = trade(other, "buy", **purchase)
        assert denied["result"] == "distant" and snapshot(denied) == snapshot(bag)
    bought = trade(buyer, "buy", **purchase)
    assert bought["result"] == "ok"
    uid = check_delta(initial[0], bought, drink["price"], drink["name"], 1)
    replay = trade(buyer, "buy", **purchase)
    assert replay["result"] == "replayed" and snapshot(replay) == snapshot(bought)
    conflict = trade(buyer, "buy", **{**purchase, "offer": snack["offer"]})
    assert conflict["result"] == "conflict" and snapshot(conflict) == snapshot(bought)
    sale = dict(vendor=vendor, item=uid, operation=secrets.token_hex(16))
    sold = trade(buyer, "sell", **sale)
    assert sold["result"] == "ok"
    assert check_delta(bought, sold, -max(1, drink["price"] // 2), drink["name"], -1) == uid
    repeated = trade(buyer, "sell", **sale)
    assert repeated["result"] == "replayed" and snapshot(repeated) == snapshot(sold)
    keep = dict(vendor=vendor, offer=snack["offer"], operation=secrets.token_hex(16))
    final = trade(buyer, "buy", **keep)
    assert final["result"] == "ok"
    check_delta(sold, final, snack["price"], snack["name"], 1)
    expected = [snapshot(final), *map(snapshot, initial[1:])]
    assert [snapshot(request("inventory", session=s)) for s in sessions] == expected
    return expected, keep


def verify_return(request, sessions, expected, keep):
    """All sessions have been replaced. Resolve the transient vendor ID again."""
    assert [snapshot(request("inventory", session=s)) for s in sessions] == expected
    menu = request("shop", session=sessions[0], sequence=1, action="browse")
    replay = request("shop", session=sessions[0], sequence=2, action="buy",
                     **{**keep, "vendor": menu["vendor"]})
    assert replay["result"] == "replayed" and snapshot(replay) == expected[0]
    assert snapshot(request("inventory", session=sessions[0])) == expected[0]
