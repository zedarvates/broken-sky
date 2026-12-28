"""One contested fixed-price buyout on fresh private West Field accounts."""
from concurrent.futures import ThreadPoolExecutor
from secrets import token_hex
from threading import Barrier

from .market_probe import snapshot

LOAF = "Millwheel Loaf"


def exercise(clients, reconnect, *, disposable=False):
    """Clients are newly connected at Alder. reconnect must replace all sessions."""
    if not disposable or not __debug__ or len(clients) != 3:
        raise ValueError("Requires assertions and three disposable accounts")
    if len({c.session for c in clients if c.session}) != 3:
        raise ValueError("Expected distinct sessions")
    seq = [0] * 3

    def market(i, action, **fields):
        seq[i] += 1
        if action not in ("browse", "inbox"):
            fields["operation"] = token_hex(16)
        reply = clients[i].call("market", sequence=seq[i], action=action, **fields)
        assert reply["sequence"] == seq[i] and reply["action"] == action
        return reply

    def read_all():
        return [snapshot(c.call("inventory")) for c in clients]

    initial = read_all()
    for i, (balance, items) in enumerate(initial):
        assert balance == 5
        assert sum(r["quantity"] for r in items.values() if r["name"] == LOAF) == 2
        for action, key in (("browse", "listings"), ("inbox", "parcels")):
            reply = market(i, action)
            assert reply["result"] == "ok" and not reply[key] and not reply["more"]
    item, = (r for r in initial[0][1].values() if r["name"] == LOAF)
    assert all(item["id"] not in bag for _, bag in initial[1:])
    price = dict(unit=1, quantity=2)
    post = market(0, "post", item=item["id"], **price)
    assert post["result"] == "ok" and int(post["lot"]) > 0
    lot = post["lot"]
    seller = initial[0][1].copy()
    del seller[item["id"]]
    assert snapshot(post) == (4, seller)
    for i in (1, 2):
        view = market(i, "browse")
        listing, = view["listings"]
        assert view["result"] == "ok" and not view["more"] and not listing["mine"]
        assert listing["lot"] == lot and listing["name"] == LOAF
        assert listing["unit"] == 1 and listing["quantity"] == 2

    ready = Barrier(2, timeout=10)

    def buy(i):
        ready.wait()
        return market(i, "buy", lot=lot, **price)

    with ThreadPoolExecutor(max_workers=2) as pool:
        replies = list(pool.map(buy, (1, 2)))
    results = [r["result"] for r in replies]
    assert sorted(results) == ["conflict", "ok"], results
    winner = results.index("ok") + 1
    loser = 3 - winner
    pending = initial.copy()
    pending[0] = (4, seller)
    pending[winner] = (3, initial[winner][1])
    assert [snapshot(r) for r in replies] == pending[1:]
    assert read_all() == pending
    mails = {}
    for i in range(3):
        page = market(i, "browse")
        assert page["result"] == "ok" and not page["listings"]
        inbox = market(i, "inbox")
        assert inbox["result"] == "ok" and not inbox["more"]
        if i == loser:
            assert not inbox["parcels"]
            continue
        parcel, = inbox["parcels"]
        assert (int(parcel["amount"]), parcel["quantity"]) == ((2, 0) if i == 0 else (0, 2))
        mails[i] = parcel["mail"]
    assert len(set(mails.values())) == 2
    for mail in mails.values():
        assert market(loser, "claim", mail=mail)["result"] == "conflict"
    assert read_all() == pending
    for i, mail in mails.items():
        assert market(i, "claim", mail=mail)["result"] == "ok"
    expected = pending.copy()
    expected[0] = (6, seller)
    expected[winner] = (3, {**initial[winner][1], item["id"]: item})
    assert read_all() == expected
    old_sessions = {c.session for c in clients}
    clients = reconnect()
    assert len(clients) == 3 and len({c.session for c in clients} - old_sessions - {""}) == 3
    seq = [0] * 3
    assert read_all() == expected
    for i, mail in mails.items():
        repeat = market(i, "claim", mail=mail)
        assert repeat["result"] == "ok" and snapshot(repeat) == expected[i]
    for i in range(3):
        inbox = market(i, "inbox")
        assert inbox["result"] == "ok" and not inbox["parcels"]
    assert read_all() == expected
    return dict(lot=lot, results=results, winner=winner, silver=[v for v, _ in expected],
                bread=[sum(r["quantity"] for r in rows.values() if r["name"] == LOAF)
                       for _, rows in expected], mail_claims=2, foreign_denials=2, replay_checks=2)
