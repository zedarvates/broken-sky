"""The game's texts and their translations: gather, check, build (lang-001, 1 Dec 2026).

    python Tools/Loc/loc.py gather           every text of the game, from the code and the data -> Saved/Loc/texts.json
    python Tools/Loc/loc.py todo             what has no translation yet, by area -> Saved/Loc/todo/<culture>/<area>.json
    python Tools/Loc/loc.py check            list every text without a translation in any shipped language (reports only)
    python Tools/Loc/loc.py check --strict   the same, and exit 1 if any
    python Tools/Loc/loc.py build            write the culture files (manifest, archives) and compile them (.locres)
    python Tools/Loc/loc.py build --no-compile   only the manifest and the archives (no editor binaries needed)

Translate new strings in every shipped locale. Check lists what has no translation and ends with exit code 0; the checks of
each language are Tools/Lang/lang_check.py. A text without a translation, or without a mark, is shown in English in
every language. `check --strict` exits 1 on any finding.

How a text gets here
    In code: BSLOC("words") marks a whole text, BSFMT("pattern {Named}", ...) a text put together from pieces
    (Source/BrokenSky/Core/BSText.h). In data: the fields named in DATA below. Add a field there when a data file
    gains a new kind of text.

How to add a translation
    1. python Tools/Loc/loc.py todo                 -> Saved/Loc/todo/<culture>/<area>.json: {"English text": ""}
    2. Fill the translations in and put the entries into Loc/<culture>/<area>.json (one file for each area; the
       glossary of names is Loc/<culture>/glossary.json and is used first). Keep {Named} arguments, {player}-style
       placeholders and |plural(...) forms; a language's plural forms are its own (one, few, many, other).
    3. python Tools/Loc/loc.py build, then check.

Where things are
    Loc/<culture>/*.json                         the translations, by hand: {"English text": "translation"}
    Content/Localization/Game/Game.manifest      every text (written by build; Unreal's format)
    Content/Localization/Game/<culture>/Game.archive, Game.locres    Unreal's culture files (written by build)

A text's identity is the namespace "BS" and a key made from the English text (its MD5), the same in FBSText::KeyOf.
"""
import glob
import hashlib
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GAME = os.path.normpath(os.path.join(HERE, "..", ".."))
SOURCE = os.path.join(GAME, "Source", "BrokenSky")
DATA_DIR = os.path.join(GAME, "Content", "BrokenSky", "Data")
LOC = os.path.join(GAME, "Loc")
TARGET = os.path.join(GAME, "Content", "Localization", "Game")
NATIVE = "en"
# Every language the game ships beside English: the same list as FBSText::Languages (Source/BrokenSky/Core/BSText.cpp)
# and as CulturesToStage in Config/DefaultGame.ini. Its translations are in Loc/<culture>/.
# The four languages of lang-002 (9 Dec 2026) follow the second language: Spanish (Spain), Portuguese (Brazil),
# Chinese (Simplified) and Japanese. lang-003 (19 Dec 2026) adds French, Italian, German, Korean and Arabic.
CULTURES = ["ru", "es-ES", "pt-BR", "zh-Hans", "ja", "fr", "it", "de", "ko", "ar"]
# The plural forms a language's patterns must name (Unreal's, from CLDR).
PLURALS = {"ru": ["one", "few", "many", "other"], "es-ES": ["one", "other"], "pt-BR": ["one", "other"], "zh-Hans": ["other"], "ja": ["other"],
           "fr": ["one", "many", "other"], "it": ["one", "many", "other"], "de": ["one", "other"], "ko": ["other"],
           "ar": ["zero", "one", "two", "few", "many", "other"]}
# The data fields that hold the names of people: each also gets an entry of its own as a name (FBSText::Name), so
# that a name is never mistaken for a word of the interface.
PEOPLE = {"ai_players.json": ["name"], "npcs.json": ["name"], "names.json": ["female", "male", "name", "people"]}
NAMESPACE = "BS"

# The fields of each data file that hold a text a player can see. "key/*": every string below that key.
DATA = {
    "news.json": ["title", "lines"],  # Bulletin titles and paragraphs. Dates stay as published.
    "quests.json": ["title", "tracker", "offer", "progress", "completion", "log", "say", "text", "name", "shown_as", "ask", "label"],
    "lines.json": ["text", "you", "you_at", "other", "other_at_you"],
    "items.json": ["name", "description", "restores", "effect", "use", "slot"],
    "creatures.json": ["name", "faction", "tell", "does", "answer"],   # the last three: the loading screen's lines about a creature
    "npcs.json": ["name", "title"],   # role and services are matched by the code, never shown
    "places.json": ["name", "text", "kind", "services"],
    "classes.json": ["name", "does", "role", "description", "weapon", "damage_kind"],   # damage_kind: the word in a tooltip ("12 - 15 slashing damage")
    "skill_trees.json": ["name", "does", "damage_kind"],   # the trees' nodes and branches (skills-001); damage_kind as in classes.json
    "races.json": ["name", "plural", "does", "damage_kind"],   # the races' names, abilities and traits (skills-001); damage_kind as in classes.json
    "names.json": ["item", "place", "name", "title", "rank_and_trade_words", "skill", "creature", "quest", "guild", "people", "mount", "class", "places",
                   "races", "faction", "world_words", "female", "male"],
    "ai_players.json": ["name", "motto", "race"],
    "zone_data.json": ["name"],
    "board.json": ["name", "title", "notice", "line", "progress", "say", "thanks/*"],   # the notice boards (board-001)
    "runes.json": ["name", "line"],   # the rune stones' blessings (runes-001); a stone's "what" is for the log only
    "travel.json": ["name"],          # the fast travel destinations (travel-001); a destination's "what" is for the log only
    "draughts.json": ["name", "line", "note"],   # the blessings a drink gives (dreamer-001)
}
# Words the game makes from an id when it draws them (a creature's kind "beast" is written "Beast"): no file holds
# them as written, so they are named here.
EXTRA = ["Beast"]
ID_LIKE = re.compile(r"^[a-z0-9_./\-#:]*$")
MARK = re.compile(r'\b(BSLOC|BSFMT)\s*\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
# A word with a context: BSLOCX("Back", "equipment slot"). Its entry is named "Back||equipment slot" everywhere here.
MARKX = re.compile(r'\bBSLOCX\s*\(\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)')
CONTEXT = "||"
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
ESCAPES = {"n": "\n", "t": "\t", "r": "\r", '"': '"', "\\": "\\", "'": "'"}
# A literal handed straight to the painter without a mark: a text nobody would translate.
UNMARKED = re.compile(r'\b(?:Paint\.Text(?:At)?|WindowHeader)\s*\(\s*TEXT\("((?:[^"\\]|\\.)*[A-Za-z]{2}(?:[^"\\]|\\.)*)"\)|\b(?:BS)?(?:UI)?PaintButton\s*\([^,;]*,[^,;]*,\s*TEXT\("((?:[^"\\]|\\.)*[A-Za-z]{2}(?:[^"\\]|\\.)*)"\)')
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
UNMARKED_FOUND = []


def key_of(text):
    """The key of a text; of a text with a context, the key FBSText::TrContext makes."""
    return hashlib.md5(text.replace(CONTEXT, "\x1f").encode("utf-8")).hexdigest()


def source_of(text):
    """The English words themselves (a context is not part of them)."""
    return text.split(CONTEXT)[0]


def unescape(literal):
    out, i = [], 0
    while i < len(literal):
        c = literal[i]
        if c == "\\" and i + 1 < len(literal):
            n = literal[i + 1]
            if n == "u" and i + 5 < len(literal):
                out.append(chr(int(literal[i + 2:i + 6], 16)))
                i += 6
                continue
            out.append(ESCAPES.get(n, n))
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def gather():
    """-> {text: {"areas": [..], "where": [..]}} in a stable order."""
    texts = {}

    def add(text, area, where):
        if not text or not re.search(r"[A-Za-z]", text):
            return
        entry = texts.setdefault(text, {"areas": [], "where": []})
        if area not in entry["areas"]:
            entry["areas"].append(area)
        if len(entry["where"]) < 3 and where not in entry["where"]:
            entry["where"].append(where)

    for path in sorted(glob.glob(os.path.join(SOURCE, "**", "*.*"), recursive=True)):
        if not path.endswith((".cpp", ".h")) or os.path.basename(path) in ("BSText.h",):
            continue
        rel = os.path.relpath(path, SOURCE).replace("\\", "/")
        area = "code_" + rel.split("/")[0].lower() if "/" in rel else "code_module"
        with open(path, encoding="utf-8", errors="replace") as handle:
            source = handle.read()
        # Comments are not code: a mark inside one is nobody's text. Their lines are kept, so line numbers stay true.
        source = COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), source)
        if "Cheats" not in rel and "DevTools/" not in rel:
            for match in UNMARKED.finditer(source):
                UNMARKED_FOUND.append(f"{rel}:{source.count(chr(10), 0, match.start()) + 1}: {(match.group(1) or match.group(2))[:60]!r}")
        for match in MARK.finditer(source):
            text = "".join(unescape(part) for part in LITERAL.findall(match.group(2)))
            add(text, area, f"{rel}:{source.count(chr(10), 0, match.start()) + 1}")
        for match in MARKX.finditer(source):
            if "define BSLOCX" not in source[max(0, match.start() - 20):match.start()]:
                add(unescape(match.group(1)) + CONTEXT + unescape(match.group(2)), area, f"{rel}:{source.count(chr(10), 0, match.start()) + 1}")

    for text in EXTRA:
        add(text, "code_ui", "Tools/Loc/loc.py:EXTRA")
    for name, fields in sorted(DATA.items()):
        path = os.path.join(DATA_DIR, name)
        if not os.path.exists(path):
            continue
        area = "data_" + name[:-5]
        wanted = set(fields)

        def walk(node, key=None, below=False):
            if isinstance(node, dict):
                for k, v in node.items():
                    walk(v, k, below or (str(k) + "/*") in wanted)
            elif isinstance(node, list):
                for v in node:
                    walk(v, key, below)
            elif isinstance(node, str) and (key in wanted or below) and not (ID_LIKE.match(node) and "_" in node):
                add(node, area, f"{name}:{key}")
                # A villager is also called by the first name alone (in the chat, in a greeting).
                first = node.split(" ")[0] if name == "npcs.json" and key == "name" and " " in node else None
                if first:
                    add(first, area, f"{name}:{key} (the first name)")
                if key in PEOPLE.get(name, []) and len(node) <= 40:
                    for person in [node] + ([first] if first else []):
                        add(person + CONTEXT + "name", area, f"{name}:{key} (as a name)")

        with open(path, encoding="utf-8") as handle:
            walk(json.load(handle))
    return texts


def translations(culture):
    """-> {text: translation} from Loc/<culture>/*.json; the glossary first, a later file never changes an earlier entry."""
    out = {}
    files = sorted(glob.glob(os.path.join(LOC, culture, "*.json")), key=lambda p: (os.path.basename(p) != "glossary.json", p))
    for path in files:
        with open(path, encoding="utf-8") as handle:
            entries = json.load(handle)
        for text, translation in entries.items():
            if translation and text not in out:
                out[text] = translation
    # A name's own entry is the name's translation unless a file gives it another.
    for text in list(out):
        out.setdefault(text + CONTEXT + "name", out[text])
    return out


ARGUMENT = re.compile(r"\{[A-Za-z_][A-Za-z0-9_]*\}")


def problems(text, translation, culture=None):
    """What is wrong with one translation: an argument lost or invented, a plural form missing."""
    found = []
    text = source_of(text)
    if "|plural(" in text:
        forms = re.findall(r"\|plural\(([^)]*)\)", translation)
        if len(forms) != len(re.findall(r"\|plural\(", text)):
            found.append("a plural form of the English is missing")
        for form in forms:
            named = [part.split("=")[0].strip() for part in form.split(",")]
            lacking = [f for f in PLURALS.get(culture, []) if f not in named]
            if lacking:
                found.append(f"the plural lacks {lacking}")
    if sorted(set(ARGUMENT.findall(text))) != sorted(set(ARGUMENT.findall(translation))):
        found.append(f"arguments differ: {sorted(set(ARGUMENT.findall(text)))} against {sorted(set(ARGUMENT.findall(translation)))}")
    if translation.strip() != translation and text.strip() == text:
        found.append("a space at an end")
    return found


def check(texts=None, quiet=False):
    texts = texts or gather()
    bad = len(UNMARKED_FOUND)
    for line in UNMARKED_FOUND:
        print(f"  UNMARKED (write BSLOC in place of TEXT) {line}")
    for culture in CULTURES:
        if not os.path.isdir(os.path.join(LOC, culture)):
            # (A language being translated has no folder until its first files merge: lang-002, 9 Dec 2026.)
            print(f"{culture}: no translations yet (no folder Loc/{culture}): {len(texts)} texts shown in English")
            bad += len(texts)
            continue
        have = translations(culture)
        missing = [t for t in texts if t not in have]
        wrong = [(t, p) for t in texts if t in have for p in problems(t, have[t], culture)]
        bad += len(missing) + len(wrong)
        print(f"{culture}: {len(texts)} texts, {len(texts) - len(missing)} translated, {len(missing)} missing, {len(wrong)} with a fault")
        if not quiet:
            for text in missing[:60]:
                print(f"  MISSING [{', '.join(texts[text]['where'])}] {text[:110]!r}")
            if len(missing) > 60:
                print(f"  ... and {len(missing) - 60} more: python Tools/Loc/loc.py todo")
            for text, fault in wrong[:40]:
                print(f"  FAULT {fault}: {text[:90]!r}")
    return bad


def todo():
    texts = gather()
    for culture in CULTURES:
        if culture == NATIVE:
            continue
        have = translations(culture)
        by_area = {}
        for text, entry in texts.items():
            if text not in have:
                by_area.setdefault(entry["areas"][0], {})[text] = ""
        folder = os.path.join(GAME, "Saved", "Loc", "todo", culture)
        os.makedirs(folder, exist_ok=True)
        for old in glob.glob(os.path.join(folder, "*.json")):
            os.remove(old)
        for area, entries in sorted(by_area.items()):
            with open(os.path.join(folder, area + ".json"), "w", encoding="utf-8", newline="\n") as handle:
                json.dump(entries, handle, ensure_ascii=False, indent=1)
                handle.write("\n")
            print(f"{culture}: {area}: {len(entries)} to translate")
        print(f"{culture}: {sum(len(e) for e in by_area.values())} in all -> {folder}")


def write_json(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-16", newline="\r\n") as handle:   # Unreal reads and writes these as UTF-16
        json.dump(data, handle, ensure_ascii=False, indent="\t")
        handle.write("\n")


def build(compile_too=True):
    texts = gather()
    ordered = sorted(texts)
    manifest = {"FormatVersion": 1, "Namespace": "", "Children": [], "Subnamespaces": [{"Namespace": NAMESPACE, "Children": [
        {"Source": {"Text": source_of(text)}, "Keys": [{"Key": key_of(text), "Path": "; ".join(texts[text]["where"])}]} for text in ordered]}]}
    write_json(os.path.join(TARGET, "Game.manifest"), manifest)
    for culture in [NATIVE] + [c for c in CULTURES if c != NATIVE]:
        have = {} if culture == NATIVE else translations(culture)
        children = [{"Source": {"Text": source_of(text)}, "Translation": {"Text": source_of(text) if culture == NATIVE else have[text]}, "Key": key_of(text)}
                    for text in ordered if culture == NATIVE or text in have]
        write_json(os.path.join(TARGET, culture, "Game.archive"), {"FormatVersion": 2, "Namespace": "", "Subnamespaces": [{"Namespace": NAMESPACE, "Children": children}]})
        print(f"{culture}: {len(children)} of {len(ordered)} texts in its archive")
    if not compile_too:
        return 0
    config = os.path.join(GAME, "Config", "Localization", "Game_Compile.ini")
    engine = os.environ["BROKEN_SKY_ENGINE"]
    command = [os.path.join(engine, "Engine", "Binaries", "Win64", "UnrealEditor-Cmd.exe"), os.path.join(GAME, "BrokenSky.uproject"), "-run=GatherText",
               f"-config={config}", "-unattended", "-nosplash", "-NullRHI", "-nop4", "-stdout", "-log=Loc_Compile.log"]
    began = __import__("time").time() - 2
    result = subprocess.run(command, capture_output=True, text=True, errors="replace")
    tail = [line for line in result.stdout.splitlines() if "Error" in line or "LocRes" in line or "locres" in line or "GenerateTextLocalizationResource" in line][-12:]
    for line in tail:
        print("  " + line[-220:])
    made = [p for p in (os.path.join(TARGET, c, "Game.locres") for c in [NATIVE] + CULTURES) if os.path.exists(p) and os.path.getmtime(p) >= began]
    print(f"compile: exit {result.returncode}; {len(made)} .locres written: " + ", ".join(f"{os.path.basename(os.path.dirname(p))} {os.path.getsize(p)} bytes" for p in made))
    # The commandlet rewrites a .locres only when what it holds changes (a moved line of code changes the manifest's
    # paths, not the .locres): the build is good when the commandlet ended with 0 and no error line, and every culture
    # has its .locres.
    errors = [line for line in result.stdout.splitlines() if "Error:" in line]
    missing = [c for c in [NATIVE] + CULTURES if not os.path.exists(os.path.join(TARGET, c, "Game.locres"))]
    print(f"compile: {len(errors)} error line(s)" + (f"; no .locres: {', '.join(missing)}" if missing else "; every culture has its .locres"))
    return 0 if result.returncode == 0 and not errors and not missing else 1


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else "check"
    if what == "gather":
        texts = gather()
        out = os.path.join(GAME, "Saved", "Loc", "texts.json")
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(texts, handle, ensure_ascii=False, indent=1)
        areas = {}
        for entry in texts.values():
            areas[entry["areas"][0]] = areas.get(entry["areas"][0], 0) + 1
        print(f"{len(texts)} texts -> {out}")
        for area, count in sorted(areas.items()):
            print(f"  {area}: {count}")
        return 0
    if what == "todo":
        todo()
        return 0
    if what == "check":
        bad = check()
        strict = "--strict" in sys.argv
        print("check: " + ("every text has its translation" if not bad else f"{bad} texts lack a translation or have a fault"))
        if bad and not strict:
            # The check reports only (lang-002: Tools/Lang/lang_check.py checks each language); such texts show in English.
            print("check: reported only; these texts are shown in English (each language: python Tools/Lang/lang_check.py)")
        return 1 if bad and strict else 0
    if what == "build":
        return build("--no-compile" not in sys.argv)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
