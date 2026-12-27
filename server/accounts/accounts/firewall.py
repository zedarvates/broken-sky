"""Exact address rules for new realm visits. No operating system firewall access."""
from ipaddress import ip_address

from .auth import Refused

SCHEMA = """
CREATE TABLE IF NOT EXISTS realm_ip_rules (
    id serial PRIMARY KEY, realm int NOT NULL REFERENCES realms(id),
    peer inet NOT NULL, actor bigint NOT NULL REFERENCES heroes(id),
    reason text NOT NULL, issued timestamptz NOT NULL DEFAULT clock_timestamp(),
    until_at timestamptz, revoked_at timestamptz, revoked_by bigint REFERENCES heroes(id)
);
CREATE INDEX IF NOT EXISTS ip_rule_lookup ON realm_ip_rules(realm, peer, id DESC);
"""
ACTIVE = "revoked_at IS NULL AND (until_at IS NULL OR until_at > clock_timestamp())"


def canonical(text):
    if not isinstance(text, str) or "%" in text or len(text) > 45:
        raise Refused("bad_request")
    try:
        addr = ip_address(text.strip())
    except ValueError:
        raise Refused("bad_request") from None
    addr = getattr(addr, "ipv4_mapped", None) or addr
    if addr.is_unspecified or addr.is_multicast or str(addr) == "255.255.255.255":
        raise Refused("bad_request")
    return str(addr)


def check(c, body, realm, hero):
    # Only the authenticated realm can supply the transport peer and the staff grants.
    if "peer" not in body:
        if c.execute(f"SELECT 1 FROM realm_ip_rules WHERE realm=%s AND {ACTIVE} LIMIT 1", (realm,)).fetchone():
            raise Refused("ip_restricted")
        return
    peer = canonical(body["peer"])
    grants = body.get("ip_exempt", [])
    if not isinstance(grants, list) or not all(type(x) is int and x > 0 for x in grants):
        raise Refused("bad_request")
    if hero not in grants and c.execute(
            f"SELECT 1 FROM realm_ip_rules WHERE realm=%s AND peer=%s::inet AND {ACTIVE} LIMIT 1",
            (realm, peer)).fetchone():
        raise Refused("ip_restricted")


def manage(c, realm, actor, role, command, target, words):
    if role != "admin":
        raise Refused("admin_denied")
    page = 0
    query = None
    if command == "ippreview":
        return {"panel": "preview|" + canonical(words)}
    if command == "ipblock":
        parts = words.split("|")
        if len(parts) != 3 or parts[1] not in ("15", "60", "1440", "10080", "43200", "0") or parts[2] not in (
                "Spam", "Harassment", "Cheating", "Rules"):
            raise Refused("bad_request")
        peer = canonical(parts[0])
        # realm_operation locks this realm exclusively through the check and insert.
        if c.execute(f"SELECT 1 FROM realm_ip_rules WHERE realm=%s AND peer=%s::inet AND {ACTIVE}",
                     (realm, peer)).fetchone():
            raise Refused("already_banned")
        c.execute("INSERT INTO realm_ip_rules(realm,peer,actor,reason,until_at) VALUES "
                  "(%s,%s::inet,%s,%s,clock_timestamp()+make_interval(mins=>NULLIF(%s,0)))",
                  (realm, peer, actor, parts[2], int(parts[1])))
    elif command == "ipremove":
        if not c.execute(f"UPDATE realm_ip_rules SET revoked_by=%s, revoked_at=clock_timestamp() "
                         f"WHERE realm=%s AND id=%s AND {ACTIVE} RETURNING id",
                         (actor, realm, target)).fetchone():
            raise Refused("ban_unknown")
    elif command == "iplist":
        query = canonical(words) if words else None
        page = target
        if page > 100000:
            raise Refused("bad_request")
    else:
        raise Refused("bad_request")
    rows = c.execute(f"""SELECT id,host(peer),reason,actor,until_at FROM realm_ip_rules
                        WHERE realm=%s AND {ACTIVE} AND (%s::inet IS NULL OR peer=%s::inet)
                        ORDER BY id DESC LIMIT 6 OFFSET %s""", (realm, query, query, page * 5)).fetchall()
    lines = [f"firewall|{page}|{int(len(rows)>5)}|{query or '-'}|active"]
    for rule, peer, reason, by, until in rows[:5]:
        expiry = until.strftime("%Y-%m-%d %H:%M UTC") if until else "Permanent"
        lines.append(f"I|{rule}|{peer}|{reason} / #{by} / {expiry}")
    return {"panel": "\n".join(lines)}
