"""Persistent per-realm account grants. Bootstrap owners remain outside writable grants."""
from .auth import Refused

SCHEMA = """
CREATE TABLE IF NOT EXISTS realm_staff (
 realm int NOT NULL REFERENCES realms(id), account bigint NOT NULL REFERENCES accounts(id),
 grade int NOT NULL CHECK(grade BETWEEN 0 AND 6), PRIMARY KEY(realm,account)
);
CREATE TABLE IF NOT EXISTS realm_staff_history (
 id bigserial PRIMARY KEY, realm int NOT NULL REFERENCES realms(id),
 account bigint NOT NULL REFERENCES accounts(id), actor bigint NOT NULL REFERENCES heroes(id),
 previous int NOT NULL, grade int NOT NULL, issued timestamptz NOT NULL DEFAULT clock_timestamp()
);
"""
NAMES = ("Player", "Counselor", "Game Master", "Seer", "Developer", "Administrator", "Owner")


def grade(c, realm, account):
    row = c.execute("SELECT grade FROM realm_staff WHERE realm=%s AND account=%s", (realm, account)).fetchone()
    return row[0] if row else 0


def members(c, realm):
    return [h for h, in c.execute("SELECT h.id FROM heroes h JOIN realm_staff g USING(realm,account) "
                                  "WHERE h.realm=%s AND g.grade>0", (realm,))]


def change(c, realm, actor, target, words, root, owner, protected):
    current = grade(c, realm, target)
    if not owner or protected or (current == 6 and not root):
        raise Refused("admin_denied")
    if words not in NAMES or current == NAMES.index(words):
        raise Refused("bad_request")
    level = NAMES.index(words)
    c.execute("INSERT INTO realm_staff VALUES (%s,%s,%s) ON CONFLICT(realm,account) "
              "DO UPDATE SET grade=excluded.grade", (realm, target, level))
    c.execute("INSERT INTO realm_staff_history(realm,account,actor,previous,grade) VALUES (%s,%s,%s,%s,%s)",
              (realm, target, actor, current, level))
    return {"panel": f"changed|{level}", "grade": level}


def history(c, realm, target):
    return [f"R|{NAMES[old]} > {NAMES[new]}|#{by} {at:%Y-%m-%d %H:%M} UTC"
            for old, new, by, at in c.execute("SELECT previous,grade,actor,issued FROM realm_staff_history "
                                              "WHERE realm=%s AND account=%s ORDER BY id DESC LIMIT 4",
                                              (realm, target))]
