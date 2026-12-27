"""Audit two private Zig trees without installing, starting or exporting either."""
import argparse
import ast
import hashlib
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
REPORT = ROOT / "docs/ODYCER_MATRIX.md"
MARKER = "<!-- protocol-index -->"
FILES = ("core/core_types.zig", "login_server.zig", "networking/protocol.zig",
         "networking/handlers/broken_sky.zig")


def inspect(root):
    sources = [(root / "src" / name).read_text(encoding="utf-8-sig") for name in FILES]
    types, login, protocol, sky = sources
    block = types.split("pub const MessageType = enum(u16) {", 1)[1].split("};", 1)[0]
    messages = {}
    for line in block.splitlines():
        field = line.split("//")[0].strip()
        if field in ("", "_,"):
            continue
        name, code = re.fullmatch(r"(\w+)\s*=\s*(\d+),", field).groups()
        if int(code) in messages or name in messages.values():
            raise ValueError(f"Duplicate MessageType {field}")
        messages[int(code)] = name

    def cases(text, start, end):
        offset = text.index(start) + len(start)
        region = text[offset:text.index(end, offset)]
        branches = {}
        for match in re.finditer(r"(?m)^        (\.\w+(?:,\s*\.\w+)*)\s*=>", region):
            for name in re.findall(r"\.(\w+)", match[1]):
                if name in messages.values():
                    branches[name] = text[:offset + match.start()].count("\n") + 1
        return branches

    game = cases(protocol, "\n    switch (msg_type) {", "\n        else =>")
    gate = cases(sky, "switch (message) {", "else => return true,")
    if not gate.keys() <= game.keys() | {"character_create", "character_select", "inventory_request",
                                         "movement_request", "interact_request", "attack_request"}:
        raise ValueError("Check new Sky branch")
    auth = {m[1]: login.count("\n", 0, m.start()) + 1
            for m in re.finditer(r"(?m)^        \.(\w+) =>", login) if m[1] in messages.values()}
    if not {"handshake_request", "inventory_request", "attack_request"} <= gate.keys():
        raise ValueError("Review Sky interceptor syntax")
    signature = hashlib.sha256("\0".join(sources).encode()).hexdigest()
    return messages, auth, game, gate, signature


def family_map(body):
    groups = {}
    for row in body.splitlines():
        if not re.match(r"^\| \d", row):
            continue
        codes, label = (v.strip() for v in row.split("|")[1:3])
        for span in codes.split(","):
            pair = list(map(int, span.split("-")))
            for code in range(pair[0], pair[-1] + 1):
                if code in groups:
                    raise ValueError(f"Ambiguous family for {code}")
                groups[code] = label
    return groups


def routes():
    tree = ast.parse(Path(__file__).with_name("gateway.py").read_text(encoding="utf8"))
    cls = next(node for node in tree.body if isinstance(node, ast.ClassDef) and node.name == "Gateway")
    paths = ast.literal_eval(next(node.value for node in cls.body if isinstance(node, ast.Assign)
                                  and node.targets[0].id == "paths"))
    mode = (ROOT / "game/Source/BrokenSky/Net/BSOdycerMode.cpp").read_text(encoding="utf8")
    used = set(re.findall(r'"(/uo/[\w/-]+)"', mode))
    if used - set(paths):
        raise ValueError("Client refers to unknown routes")
    return [f"| {path} | {'Mode' if path in used else 'Gateway only'} |" for path in paths]


def systems(root):
    src = root / "src"
    fields = re.findall(r"^    (\w+_(?:system|service)):", (src / "networking/server.zig")
                        .read_text(encoding="utf8"), re.M)
    return {f.name.removesuffix("_system.zig") for f in (src / "game").glob("*_system.zig")}, set(fields)


def service_index(body, reference, working):
    modules, fields = systems(reference)
    if (modules, fields) != systems(working):
        raise ValueError("The trees differ. Review system and service ownership separately.")
    grouped = re.findall(r"^\| S\d+ \| ([^|]+) \|", body, re.M)
    inventory = [name for row in grouped for name in row.split()]
    if len(set(inventory)) != len(inventory) or set(inventory) != modules:
        raise ValueError(f"Check system groups: {set(inventory) ^ modules}")
    return ["## Server dependencies", "",
            f"Both trees contain {len(modules)} named game systems in the table above and "
            f"{len(fields)} distinct *_system or *_service fields in src/networking/server.zig. "
            "These are field declarations including optional dependencies. A file alone does "
            "not establish an active service, a packet or Sky access.", "",
            ", ".join(f"`{field}`" for field in sorted(fields)), ""]


def render(body, reference, working):
    families = family_map(body)
    trees = inspect(reference), inspect(working)
    codes = sorted(trees[0][0].keys() | trees[1][0].keys())
    lines = [body.rstrip(), "", MARKER, "", *service_index(body, reference, working), "## HTTP inventory", "",
             "Literal calls in BSOdycerMode.cpp. Presence alone does not prove execution.", "",
             "| Gateway.paths | Development client |", "|---|---|", *routes(), "",
             "## Wire index", "",
             f"{len(codes)} distinct numbers. Each column gives source line references. "
             "L = LoginServer case, G = general GameServer case, S = Sky input branch. "
             "A dash means no case found here (including replies, pushes and reserved fields). "
             "Absent means the enum has no such value. G alone never grants Sky access.", "",
             "Source fingerprints (SHA-256 of UTF-8 text with LF, joined by NUL in FILES order)", ""]
    for label, (messages, auth, game, gate, digest) in zip(("Recipe", "Working"), trees):
        lines.append(f"- {label} — {len(messages)} names, {len(auth)} L, {len(game)} G, "
                     f"{len(gate)} S. `{digest}`")
    lines += ["", "| ID | MessageType | Family | Recipe | Working |", "|---:|---|---|---|---|"]
    for code in codes:
        name, = {tree[0][code] for tree in trees if code in tree[0]}
        cells = []
        for messages, auth, game, gate, _ in trees:
            refs = " ".join(tag + str(table[name]) for tag, table in zip("LGS", (auth, game, gate))
                            if name in table)
            cells.append((refs or "—") if code in messages else "absent")
        lines.append(f"| {code} | `{name}` | {families[code]} | {cells[0]} | {cells[1]} |")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("working", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    prior = REPORT.read_text(encoding="utf8")
    result = render(prior.split(MARKER)[0], args.reference, args.working)
    if args.check:
        if prior != result:
            raise SystemExit("Matrix drift. Review the handlers and update the family table.")
        print("MRV_PASS matrix")
    else:
        REPORT.write_text(result, encoding="utf8", newline="\n")
