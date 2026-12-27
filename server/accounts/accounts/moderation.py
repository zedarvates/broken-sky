"""Realm-local directory and sanctions. The authenticated realm supplies staff identities, never the player."""
from . import firewall, staff as ranks
from .auth import Refused

SCHEMA = """
CREATE TABLE IF NOT EXISTS realm_discipline (
 id bigserial PRIMARY KEY, realm int NOT NULL REFERENCES realms(id),
 account bigint NOT NULL REFERENCES accounts(id), hero bigint REFERENCES heroes(id),
 actor bigint NOT NULL REFERENCES heroes(id), action text NOT NULL, reason text NOT NULL,
 issued timestamptz NOT NULL DEFAULT clock_timestamp(), until_at timestamptz,
 revoked_at timestamptz, revoked_by bigint REFERENCES heroes(id)
);
CREATE INDEX IF NOT EXISTS discipline_lookup ON realm_discipline(realm,account,id DESC);
"""
ACTIVE = "action='ban' AND revoked_at IS NULL AND (until_at IS NULL OR until_at>clock_timestamp())"
REASONS = ("Spam", "Harassment", "Cheating", "Rules")
DURATIONS = (15, 60, 1440, 10080, 43200, 0)
FILTERS = ("all", "online", "offline", "banned", "staff")


def check_entry(c, realm, account, hero):
    if c.execute(f"SELECT 1 FROM realm_discipline WHERE realm=%s AND account=%s AND "
                 f"(hero IS NULL OR hero=%s) AND {ACTIVE} LIMIT 1", (realm, account, hero)).fetchone():
        raise Refused("realm_banned")


def clean(value):
    return " ".join(str(value).replace("|", " ").split())[:36]


def directory(c, realm, staff, query, mode, page):
    if mode not in FILTERS or not 0 <= page <= 100000:
        raise Refused("bad_request")
    rows = c.execute(f"""
        WITH roster AS (
          SELECT account, min(name) AS label, count(*) AS total,
            bool_or(online_realm IS NOT NULL) AS online, bool_or(id=ANY(%s)) AS protected,
            bool_or(strpos(lower(name), lower(%s))>0) AS found
          FROM heroes WHERE realm=%s GROUP BY account
        )
        SELECT account,label,total,online,protected,EXISTS(
          SELECT 1 FROM realm_discipline d WHERE d.realm=%s AND d.account=r.account AND {ACTIVE}
        ) AS banned FROM roster r
        WHERE protected=%s AND (found OR account::text=%s)
          AND (%s OR online=%s)
          AND (%s OR EXISTS(SELECT 1 FROM realm_discipline d WHERE d.realm=%s AND d.account=r.account AND {ACTIVE}))
        ORDER BY account LIMIT 6 OFFSET %s
        """, (staff, query, realm, realm, mode == "staff", query.lstrip("#"),
              mode not in ("online", "offline"), mode == "online", mode != "banned", realm, page * 5)).fetchall()
    count = c.execute("SELECT count(DISTINCT account) FROM heroes WHERE realm=%s AND id=ANY(%s)",
                      (realm, staff)).fetchone()[0]
    lines = [f"list|{mode}|{page}|{int(len(rows)>5)}|{count}"]
    for account, name, total, online, protected, banned in rows[:5]:
        state = "Staff" if protected else "Sanction" if banned else "Online" if online else "Offline"
        lines.append(f"{account}|{clean(name)}|{total}|{state}")
    return {"panel": "\n".join(lines)}


def manage(c, b):
    realm, actor, visit = b["realm"], b.get("actor"), b.get("visit")
    staff, role = b.get("staff"), b.get("role")
    target, command, words = b.get("target"), b.get("command"), b.get("words", "")
    if (not isinstance(staff, list) or not all(type(x) is int and 0 < x < 2**63 for x in staff)
            or type(actor) is not int or type(visit) is not int
            or role not in ("read", "gm", "admin") or type(target) is not int or not 0 <= target < 2**31
            or not isinstance(words, str) or len(words) > 120):
        raise Refused("admin_denied")
    who = c.execute("SELECT account FROM heroes WHERE id=%s AND online_realm=%s AND visit=%s FOR SHARE",
                    (actor, realm, visit)).fetchone()
    if not who:
        raise Refused("admin_denied")
    root = actor in staff
    level = 6 if root else ranks.grade(c, realm, who[0])
    if not level:
        raise Refused("admin_denied")
    if not root:
        role = "admin" if level >= 5 else "gm" if level == 2 else "read"
    owner = level == 6 and role == "admin"
    bootstrap = set(staff)
    staff = staff + ranks.members(c, realm)
    if command in ("iplist", "ippreview", "ipblock", "ipremove"):
        return firewall.manage(c, realm, actor, role, command, target, words)
    if command == "directory":
        mode, _, query = words.partition("|")
        return directory(c, realm, staff, query.strip(), mode, target)
    data = c.execute("SELECT created FROM accounts WHERE id=%s FOR UPDATE", (target,)).fetchone()
    heroes = c.execute("SELECT id,name,level,identity->>'class',online_realm,last_played FROM heroes "
                       "WHERE realm=%s AND account=%s ORDER BY id", (realm, target)).fetchall()
    if not data or not heroes:
        raise Refused("account_unknown")
    locked = target == who[0] or any(h[0] in bootstrap for h in heroes)
    rank = ranks.grade(c, realm, target)
    changed = {}
    if command == "setgrade":
        changed = ranks.change(c, realm, actor, target, words, root, owner, locked)
        rank = changed["grade"]
        command = "profile"
    protected = locked or rank > 0
    if command != "profile":
        if protected or role == "read":
            raise Refused("admin_denied")
        if command in ("banaccount", "banhero"):
            parts = words.split("|")
            if len(parts) != 3 or parts[0] not in map(str, DURATIONS) or parts[1] not in REASONS:
                raise Refused("bad_request")
            mins, reason, hero = int(parts[0]), parts[1], None
            if role == "gm" and not 0 < mins <= 1440:
                raise Refused("admin_denied")
            if command == "banhero":
                hero = next((h[0] for h in heroes if str(h[0]) == parts[2]), None)
                if not hero:
                    raise Refused("hero_unknown")
            if c.execute(f"SELECT 1 FROM realm_discipline WHERE realm=%s AND account=%s AND {ACTIVE} "
                         "AND (hero IS NULL OR hero=%s)", (realm, target, hero)).fetchone():
                raise Refused("already_banned")
            c.execute("INSERT INTO realm_discipline(realm,account,hero,actor,action,reason,until_at) "
                      "VALUES(%s,%s,%s,%s,'ban',%s,clock_timestamp()+make_interval(mins=>NULLIF(%s,0)))",
                      (realm,target,hero,actor,reason,mins))
        elif command == "unban":
            if role != "admin" or not words.isascii() or not words.isdigit() or len(words)>18:
                raise Refused("admin_denied")
            if not c.execute(f"UPDATE realm_discipline SET revoked_at=clock_timestamp(),revoked_by=%s "
                             f"WHERE realm=%s AND account=%s AND id=%s AND {ACTIVE} RETURNING id",
                             (actor, realm, target, int(words))).fetchone():
                raise Refused("ban_unknown")
        elif command in ("note", "warn", "disconnect"):
            if command != "disconnect" and not clean(words):
                raise Refused("bad_request")
            c.execute("INSERT INTO realm_discipline(realm,account,actor,action,reason) VALUES(%s,%s,%s,%s,%s)",
                      (realm,target,actor,command,clean(words)))
        else:
            raise Refused("bad_request")
    last = max((h[5] for h in heroes if h[5]), default=None)
    state = "Online" if any(h[4] for h in heroes) else "Offline"
    lines = [f"profile|{target}|{state}|{data[0]:%Y-%m-%d}|{str(last)[:16] if last else 'Never'}|{'read' if protected else role}"]
    if any(h[0] in bootstrap for h in heroes):
        rank = 6
    lines.append(f"G|{ranks.NAMES[rank]}|{int(owner and not locked and (rank < 6 or root))}")
    if owner:
        lines.extend(ranks.history(c, realm, target))
    for hid,name,level,cls,online,_ in heroes[:6]:
        lines.append(f"H|{hid}|{clean(name)}|{level}|{clean(cls)}|{'Online' if online else 'Offline'}")
    for row in c.execute(f"""SELECT id,action,reason,actor,hero,issued,until_at,revoked_by,({ACTIVE}) AS active
        FROM realm_discipline WHERE realm=%s AND account=%s ORDER BY active DESC,id DESC LIMIT 8""",
                         (realm,target)).fetchall():
        event,action,reason,by,hid,issued,until,revoked,active = row
        status = f"lifted by #{revoked}" if revoked else ("expired" if not active and action=="ban" else "")
        expiry = str(until)[:16] if until else ("Permanent" if action=="ban" else "")
        scope = f"Hero #{hid}" if hid else "Account"
        line = f"{'B' if active else 'E'}|{event}|{scope} {action} / {reason}|#{by} {str(issued)[:16]} {expiry} {status}"
        if len(("\n".join(lines)+"\n"+line).encode()) <= 2000:
            lines.append(line)
    return {**changed, "panel":"\n".join(lines)}
