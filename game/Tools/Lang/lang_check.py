"""The checks of a language's translation (lang-002, 9 Dec 2026), for the lanes that translate one.

    python Tools/Lang/lang_check.py                  every language the game ships beside English
    python Tools/Lang/lang_check.py ja es-ES         only these
    python Tools/Lang/lang_check.py ja --strict      exit 1 when the language has any finding (a done language has none)

For each language, from Loc/<culture>/*.json against every text of the game today (Tools/Loc/loc.py gather):
  1. untranslated: a text with no translation, or an empty one (0 for a done language);
  2. arguments: every {Named} argument, every |plural(...) block on the same argument with the language's own forms,
     every rich-text tag (<b>, </>) nested as it opens and closes, every line break and every printf mark of the
     English (in order unless numbered) kept in the translation, none invented;
  3. long: a translation much longer than its English, as a whole or line by line (it may not fit where the English
     does): listed in
     Saved/Lang/long_<culture>.txt to look at in the game, not a fault by itself;
  4. glyphs: every character of the language's texts present in the face that will draw it (the interface's Latin
     faces, the Chinese or Japanese face in its regular and bold weights for CJK; Source/BrokenSky/UI/BSUIStyle.cpp,
     BuildFonts), and every letter or mark outside CJK in the display face of titles and buttons; a missing one shows
     as an empty box. Listed with the texts that use it in Saved/Lang/glyphs_<culture>.txt.
  5. fit: every line the toast can show (SBSToast: one line that never wraps, cut with "..." when too wide), as the
     game puts it together (each item, rune, quest, skill, trainer, led creature and safe place in it), measured in
     the faces that draw it (Alegreya Sans Medium for the body type, Cinzel Bold in capitals with its tracking for the
     label type, the Chinese or Japanese face in the CJK ranges) against its box in ui_layout.json. A line that does
     not fit is a finding; listed in Saved/Lang/fit_<culture>.txt. The "long" list (3) only guesses from the count of
     letters, and most of what it lists wraps (chat, speech, tooltips); this one measures the one place that cannot.
  6. labels: every place name the title at the top can show (each place of places.json big enough for a title, with
     its region on the small line) and every region's name on the plate under the minimap, laid out as the game lays
     them out (UI/BSUINews.cpp: BSUILayBanner, BSUILayZone): one row (the title's name drawn smaller down to
     BannerSmallestName), else two rows broken where the wider row is narrowest, at the largest size the settings
     allow down to their smallest (a name of one word, which cannot break, smaller in its one row down to the same). A row still wider than its place would end in "..." in the game: a finding. Listed,
     with each name's rows and size, in Saved/Lang/labels_<culture>.txt (9 Dec 2026: "The Skysteps", "Riftway" and
     "Lamplighters' Camp" were cut in Spanish and Portuguese). Its widths run wider than the game's in the display face
     (measured on 9 Dec 2026 against the game's BSUIZoneCheck and BSUITitleCheck: about 8 percent for the title's name,
     about 15 percent for the minimap's label, whose tracking is wide): in every name measured both ways it was wider,
     so it may lay out in two rows a name the game draws in one. The game's own count is
     Tools/Tests/ui_place_names.txt.

Its output stays in Saved/ and in the console. The translations themselves: Tools/Loc/loc.py (todo, build) and
GLOSSARY.md beside each language's glossary.json.
"""
import json
import math
import os
import re
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
GAME = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(GAME, "Tools", "Loc"))
import loc  # noqa: E402

FONTS = os.path.join(GAME, "SourceArt", "UI", "Fonts")
# The faces that draw a language's text: the Latin faces for every language (the text face and the display face, whose
# companion draws the second alphabet), the CJK face in the CJK ranges for Chinese and Japanese, and the Korean and
# Arabic companions for Hangul and Arabic (BSUIStyle.cpp: BuildFonts).
LATIN = ["AlegreyaSans-Regular.ttf", "AlegreyaSans-Bold.ttf", "Cinzel-Bold.ttf"]
SECOND = ["CormorantSC-Bold.ttf"]
CJK_FACE = {"zh-Hans": ["NotoSansSC-Regular-Subset.otf", "NotoSansSC-Bold-Subset.otf"],
            "ja": ["NotoSansJP-Regular-Subset.otf", "NotoSansJP-Bold-Subset.otf"]}
SCRIPT_FACE = {"ko": ["NotoSansKR-Regular-Subset.ttf", "NotoSansKR-Bold-Subset.ttf"],
               "ar": ["NotoSansArabic-Regular-Subset.ttf", "NotoSansArabic-Bold-Subset.ttf"]}
CJK_RANGES = [(0x3000, 0x30FF), (0x31F0, 0x31FF), (0x3400, 0x4DBF), (0x4E00, 0x9FFF), (0xFF00, 0xFFEF)]   # BSUIStyle.cpp's companions
HANGUL_RANGES = [(0x1100, 0x11FF), (0x3130, 0x318F), (0xA960, 0xA97F), (0xAC00, 0xD7A3), (0xD7B0, 0xD7FF)]
ARABIC_RANGES = [(0x0600, 0x06FF), (0x0750, 0x077F), (0x0870, 0x089F), (0x08A0, 0x08FF),
                 (0xFB50, 0xFDFF), (0xFE70, 0xFEFF)]
# A translation longer than its English by this much (in widths of a Latin letter; a CJK character counts as two) is
# listed to look at in the game.
LONG_RATIO, LONG_MORE = 1.4, 12

ARGUMENT = re.compile(r"\{[A-Za-z_][A-Za-z0-9_]*\}|\{\d+\}")
PLURAL = re.compile(r"\|plural\(([^)]*)\)")
PLURAL_OF = re.compile(r"\{([A-Za-z_][A-Za-z0-9_]*|\d+)\}\|plural\(")   # the argument a plural block hangs on
PLURAL_BLOCK = re.compile(r"\{([A-Za-z_][A-Za-z0-9_]*|\d+)\}\|plural\(([^)]*)\)")   # its argument and its forms
TAG = re.compile(r"</?[A-Za-z][A-Za-z0-9_.]*(?:\s[^<>]*)?/?>|</>")
# A printf-like mark. No text of the game is a printf format: every one goes through FText::Format with {Named}
# arguments, and "{Percent}% slower" is a percent sign. So this only keeps a text's shape: the same marks, in order
# unless numbered.
PRINTF = re.compile(r"%(?:\d+\$)?[-+0#]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|j|z|t|L)?[sdifuxXcp]")   # "%dms" is %d; "50% slower" is no mark (no space flag)


def cmap_of(names):
    from fontTools.ttLib import TTFont
    out = set()
    for name in names:
        path = os.path.join(FONTS, name)
        if os.path.exists(path):
            out |= set(TTFont(path, lazy=True).getBestCmap())
    return out


def is_cjk(cp):
    return any(lo <= cp <= hi for lo, hi in CJK_RANGES)


def in_ranges(cp, ranges):
    return any(lo <= cp <= hi for lo, hi in ranges)


def script_face(culture, cp):
    """The companion face files that draw cp for this culture, or None for the Latin faces."""
    if culture in ("zh-Hans", "ja") and is_cjk(cp):
        return CJK_FACE[culture]
    if culture == "ko" and (is_cjk(cp) or in_ranges(cp, HANGUL_RANGES)):
        return SCRIPT_FACE["ko"]
    if culture == "ar" and in_ranges(cp, ARABIC_RANGES):
        return SCRIPT_FACE["ar"]
    return None


def width(text):
    return sum(2 if (is_cjk(ord(c)) or in_ranges(ord(c), HANGUL_RANGES)) else 1 for c in text)


# Leave non-Latin particles outside the literal command (e.g. /accept guildか).
INVITE_COMMAND = re.compile(r"/(?:accept(?: (?:group|guild))?|decline)(?![A-Za-z])")


def argument_faults(english, translation, culture):
    found = []
    commands = sorted(INVITE_COMMAND.findall(english))
    if commands != sorted(INVITE_COMMAND.findall(translation)):
        found.append(f"invitation commands must match {commands}")
    if sorted(ARGUMENT.findall(english)) != sorted(ARGUMENT.findall(translation)):
        lost = sorted(set(ARGUMENT.findall(english)) - set(ARGUMENT.findall(translation)))
        new = sorted(set(ARGUMENT.findall(translation)) - set(ARGUMENT.findall(english)))
        found.append(f"arguments: lost {lost}, invented {new}" if lost or new else "arguments: a different count of the same ones")
    plurals_en, plurals_tr = PLURAL.findall(english), PLURAL.findall(translation)
    if len(plurals_en) != len(plurals_tr):
        found.append(f"plural blocks: {len(plurals_en)} in the English, {len(plurals_tr)} in the translation")
    wanted = loc.PLURALS.get(culture, ["other"])
    for block in plurals_tr:
        named = [part.split("=")[0].strip() for part in block.split(",") if "=" in part]
        if "other" not in named:
            found.append("a plural block without 'other'")
        lacking = [form for form in wanted if form not in named]
        if lacking:
            found.append(f"a plural block lacks {lacking}")
        stray = [form for form in named if form not in wanted and form not in ("zero", "one", "two", "few", "many", "other")]
        if stray:
            found.append(f"a plural block names {stray}")
    if sorted(PLURAL_OF.findall(english)) != sorted(PLURAL_OF.findall(translation)):
        found.append(f"plural blocks hang on {sorted(PLURAL_OF.findall(translation))}, in the English on {sorted(PLURAL_OF.findall(english))}")
    else:
        # Each block keeps the arguments of its own forms: two blocks may move, not swap what they hold.
        def holds(text):
            return sorted((of, tuple(sorted(set(ARGUMENT.findall(forms))))) for of, forms in PLURAL_BLOCK.findall(text))
        if holds(english) != holds(translation):
            found.append(f"plural blocks hold other arguments: {holds(translation)} against {holds(english)}")
    if sorted(TAG.findall(english)) != sorted(TAG.findall(translation)):
        found.append(f"tags: {sorted(TAG.findall(english))} against {sorted(TAG.findall(translation))}")
    elif nested(english) and not nested(translation):
        found.append("tags: a closing tag before its opening one, or one left open")
    if english.count("\n") != translation.count("\n"):
        found.append(f"line breaks: {english.count(chr(10))} in the English, {translation.count(chr(10))} in the translation")
    marks_en, marks_tr = PRINTF.findall(english.replace("%%", "")), PRINTF.findall(translation.replace("%%", ""))
    numbered = [("$" in mark) for mark in marks_en + marks_tr]
    if any(numbered) and not all(numbered):
        found.append(f"%-marks: numbered and unnumbered mixed: {marks_tr}")
    elif (sorted(marks_en) != sorted(marks_tr)) if any(numbered) else (marks_en != marks_tr):
        found.append(f"%-marks differ: {marks_en} against {marks_tr} (without n$ they must keep their order)")
    if translation.strip() != translation and english.strip() == english:
        found.append("a space at an end")
    return found


def nested(text):
    """Every closing tag closes the last one opened (</> closes whichever it is, </b> only a <b>), none left open; a
    self-closing tag stands alone."""
    opened = []
    for tag in TAG.findall(text):
        if tag.endswith("/>") and not tag.startswith("</"):
            continue
        if tag.startswith("</"):
            name = tag[2:-1].strip()
            if not opened or (name and opened[-1] != name):
                return False
            opened.pop()
        else:
            opened.append(re.match(r"<([A-Za-z][A-Za-z0-9_.]*)", tag).group(1))
    return not opened


def too_long(english, translation):
    """Much longer than the English: the whole text, or one of its lines against the same line of the English."""
    pairs = [(english, translation)]
    if english.count("\n") == translation.count("\n") and "\n" in english:
        pairs += list(zip(english.split("\n"), translation.split("\n")))
    worst = None
    for en, tr in pairs:
        w_en, w_tr = width(en), width(tr)
        if w_tr > w_en * LONG_RATIO and w_tr - w_en >= LONG_MORE:
            ratio = w_tr / max(w_en, 1)
            worst = ratio if worst is None else max(worst, ratio)
    return worst


class Face:
    """One font file's advances, in ems (fontTools; the game's layout sizes are pixels, BSUIStyle.cpp)."""
    def __init__(self, name):
        from fontTools.ttLib import TTFont
        font = TTFont(os.path.join(FONTS, name), lazy=True)
        self.cmap, self.hmtx, self.upm = font.getBestCmap(), font["hmtx"], font["head"].unitsPerEm

    def em(self, ch):
        glyph = self.cmap.get(ord(ch))
        return self.hmtx[glyph][0] / self.upm if glyph else 0.5


_faces = {}


def face(name):
    if name not in _faces:
        _faces[name] = Face(name)
    return _faces[name]


def measure(text, culture, type_style):
    """The width in pixels the game gives a one-line text in a type of ui_tokens.json (FBSUIPaint::Text: capitals when
    the type says so, its tracking after every letter)."""
    display, bold = type_style.get("font") == "display", type_style.get("weight", 400) >= 700
    size, tracking = type_style["size"], type_style.get("tracking", 0.0)
    if type_style.get("case") == "upper":
        text = text.upper()
    main = face("Cinzel-Bold.ttf" if display else ("AlegreyaSans-Bold.ttf" if bold else "AlegreyaSans-Medium.ttf"))
    total = 0.0
    for ch in text:
        cp = ord(ch)
        companion = script_face(culture, cp)
        if companion:
            drawn = face(companion[1] if bold else companion[0])
        elif display and 0x0400 <= cp <= 0x052F:
            drawn = face(SECOND[0])
        else:
            drawn = main
        total += (drawn.em(ch) + tracking) * size
    return total


def source_value(header, pattern, name, kind=str):
    """A setting's default in a header of Source/BrokenSky, as kind. A setting that cannot be read stops the check (its
    rows would be missing in silence), and so does one that a Config/*.ini sets: the game would run with the config's
    value, which this check does not read (none is set there on 9 Dec 2026; read it here when one is)."""
    config = os.path.join(GAME, "Config")
    for ini in sorted(os.listdir(config)) if os.path.isdir(config) else []:
        if ini.endswith(".ini"):
            with open(os.path.join(config, ini), encoding="utf-8", errors="replace") as handle:
                if re.search(r"^\s*[-+.!]?" + name + r"\s*=", handle.read(), re.M):
                    raise SystemExit(f"lang_check: Config/{ini} sets {name}; the fit check reads only its default in {header}")
    with open(os.path.join(GAME, "Source", "BrokenSky", header), encoding="utf-8") as handle:
        found = re.search(r"\b" + name + r"\s*=\s*" + pattern, handle.read())
    if not found:
        raise SystemExit(f"lang_check: cannot read the setting {name} in Source/BrokenSky/{header}; the fit check needs it")
    try:
        return kind(found.group(1))
    except ValueError:
        raise SystemExit(f"lang_check: the setting {name} in Source/BrokenSky/{header} is not a {kind.__name__}: {found.group(1)!r}")


def setting(header, name):
    """A setting's English words, BSLOC("...") in a settings header."""
    return source_value(header, r'BSLOC\("((?:[^"\\]|\\.)*)"\)', name).replace('\\"', '"')


def plural_form(culture, count, forms):
    """The form of a |plural(...) block Unreal picks for a count in a language (CLDR's cardinal rules)."""
    named = dict((f.split("=", 1)[0].strip(), f.split("=", 1)[1]) for f in forms.split(",") if "=" in f)
    if culture == "ru":
        last, last2 = count % 10, count % 100
        want = "one" if last == 1 and last2 != 11 else ("few" if 2 <= last <= 4 and not 12 <= last2 <= 14 else "many")
    elif culture in ("zh-Hans", "ja", "ko"):
        want = "other"
    elif culture == "pt-BR":
        want = "one" if count in (0, 1) else "other"
    elif culture == "fr":
        want = "one" if count in (0, 1) else "other"
    elif culture == "ar":
        last2 = count % 100
        if count == 0:
            want = "zero"
        elif count == 1:
            want = "one"
        elif count == 2:
            want = "two"
        elif 3 <= last2 <= 10:
            want = "few"
        elif 11 <= last2 <= 99:
            want = "many"
        else:
            want = "other"
    else:
        want = "one" if count == 1 else "other"
    return named.get(want, named.get("other", ""))


def toast_lines():
    """Every title and line the toast can show, as (part, English template, {argument: English value}, plain), where
    plain names the arguments the game puts in untranslated (FBSArg::Plain). From the code that calls ShowToast and
    QueueToast, and the data and settings those take their words and numbers from. Every one of these toasts carries
    an icon (the item's or the bag's, the rune's, the quests' ToastIcon, the trainer's, the skill's or the default
    skill icon, the inn's, the follower's from CreatureIcons), so the room is the part's width beside the icon."""
    data = os.path.join(GAME, "Content", "BrokenSky", "Data")

    def load(name):
        with open(os.path.join(data, name), encoding="utf-8") as handle:
            return json.load(handle)
    out = []
    items, runes, quests = load("items.json")["items"], load("runes.json")["blessings"], load("quests.json")["quests"]
    places = {p["id"]: p for p in load("places.json")["places"] if isinstance(p, dict) and p.get("id")}
    creatures = {c["id"]: c for c in load("creatures.json")["creatures"] if c.get("id")}
    classes = load("skill_trees.json")["classes"]
    npcs = load("npcs.json")["npcs"]
    # The loot toast (BSUIWindows.cpp): "You receive", and a thing received with its count, at most a full stack.
    stack = source_value("UI/BSUISettings.h", r"(\d+)\s*;", "BagStack", int)
    out.append(("title", "You receive", {}, ()))
    for item in items:
        if item.get("name"):
            out += [("line", "{Item} x{Count}", {"Item": item["name"], "Count": str(count)}, ()) for count in range(2, stack + 1)]
    for rune in runes:                                   # BSRuneSubsystem.cpp
        out += [("title", rune["name"], {}, ()), ("line", rune["line"], {}, ())]
    for quest in quests:                                 # BSQuestOnline.cpp
        if quest.get("title"):
            out.append(("line", quest["title"], {}, ()))
    out += [("title", t, {}, ()) for t in ("Quest accepted", "Quest completed", "A new skill waits", "You have learned", "You have died")]
    for cls in classes:                                  # BSUITrade.cpp: learned, and waiting at the trainer
        skills = [n["name"] for n in cls.get("nodes", []) if n.get("kind") == "skill" and n.get("name")]
        out += [("line", s, {}, ()) for s in skills]
        for npc in npcs:
            if npc.get("teaches") in (cls["id"], cls["id"].replace("cl_", "")) and npc.get("name"):
                out += [("line", "{Skill}: see {Trainer}", {"Skill": s, "Trainer": npc["name"]}, ("Trainer",)) for s in skills]
    out.append(("line", "Visit your class trainer", {}, ()))
    head, line = setting("Quests/BSQuestSettings.h", "RiftReturnHead"), setting("Quests/BSQuestSettings.h", "RiftReturnLine")
    out += [("title", head, {}, ()), ("line", line, {}, ())]   # BSQuestGlide.cpp
    # The creatures a hero leads (an escort's target): the follower's news (BSCreatureSubsystem.cpp, its name over "is
    # with you again"), and the toast when it is lost (BSQuestThings.cpp): its name, and the place of the objective on
    # it in the first step of the quest that names it (or "where you found it").
    head, line = setting("Quests/BSQuestSettings.h", "LedLostHead"), setting("Quests/BSQuestSettings.h", "LedLostLine")
    out.append(("line", "is with you again", {}, ()))
    escorted = {o["target"]["id"] for q in quests for s in q.get("steps", []) for o in s.get("objectives", [])
                if o.get("type") == "escort" and isinstance(o.get("target"), dict)}
    led = {creature_id: set() for creature_id in escorted}
    for quest in quests:
        steps = quest.get("steps", [])
        for creature_id in escorted:
            on_it = [[o for o in s.get("objectives", []) if isinstance(o.get("target"), dict) and o["target"].get("id") == creature_id] for s in steps]
            first = next((objectives for objectives in on_it if objectives), [])
            led[creature_id].update(places[o["where"]]["name"] for o in first if places.get(o.get("where"), {}).get("name"))
    for creature_id, found_at in sorted(led.items()):
        name = creatures.get(creature_id, {}).get("name", creature_id)
        out += [("title", name, {}, ()), ("title", head, {"name": name}, ())]
        for place in sorted(found_at) + ["where you found it"]:
            out.append(("line", line, {"name": name, "place": place}, ()))
    # BSUICombat.cpp, the death toast: the safe places (BSCombatSettings.h SafePlaceKinds) and "where you set out", with
    # the seconds it counts down from (PlayerReviveSeconds, rounded up).
    kinds = re.findall(r'TEXT\("([^"]+)"\)', source_value("Combat/BSCombatSettings.h", r"\{([^}]*)\}", "SafePlaceKinds"))
    if not kinds:
        raise SystemExit("lang_check: SafePlaceKinds names no kind of place; the fit check needs them")
    revive = source_value("Combat/BSCombatSettings.h", r"([\d.]+)f?\s*;", "PlayerReviveSeconds", float)
    for seconds in [str(n) for n in range(1, math.ceil(revive) + 1)]:
        for place in places.values():
            if place.get("kind") in kinds and place.get("name"):
                out.append(("line", "You stand again at {Place} in {Seconds} s", {"Place": place["name"], "Seconds": seconds}, ()))
        out.append(("line", "You stand again {Place} in {Seconds} s", {"Place": "where you set out", "Seconds": seconds}, ()))
    return [row for row in out if row[1]]


# A row this close under its box is listed to see in the game (the measure leaves out kerning and pixel rounding).
NEAR = 0.96


def fit_faults(culture, have):
    """The toast's titles and lines that do not fit their box in this language (check 5), and those near its edge:
    two lists of (width, room, part, shown)."""
    with open(os.path.join(GAME, "Content", "BrokenSky", "Data", "ui_layout.json"), encoding="utf-8") as handle:
        group = json.load(handle)["groups"]["hud.toast"]
    with open(os.path.join(GAME, "Content", "BrokenSky", "Data", "ui_tokens.json"), encoding="utf-8") as handle:
        types = json.load(handle)["type"]
    tr = (lambda text: have.get(text, "").strip() and have[text] or text) if culture != "en" else (lambda text: text)
    found, near, seen = [], [], set()
    for part, template, args, plain in toast_lines():
        shown = tr(template)
        # A plural block prints only the form its count picks (Unreal's |plural), then the arguments go in.
        shown = PLURAL_BLOCK.sub(lambda m: plural_form(culture, int(args.get(m.group(1), "0")) if str(args.get(m.group(1), "0")).isdigit() else 0,
                                                       m.group(2)), shown)
        for key, value in args.items():
            shown = shown.replace("{" + key + "}", value if key in plain or value.isdigit() else tr(value))
        if (part, shown) in seen:
            continue
        seen.add((part, shown))
        room = group["parts"][part][2]
        wide = measure(shown, culture, types[group["type"][part]])
        if wide > room:
            found.append((wide, room, part, shown))
        elif wide >= room * NEAR:
            near.append((wide, room, part, shown))
    return sorted(found, reverse=True), sorted(near, reverse=True)


CJK_PIECE = re.compile(r"[\u2E80-\u9FFF\uAC00-\uD7AF\uF900-\uFAFF\uFE30-\uFE4F\uFF00-\uFFEF]")


def two_rows(shown, culture, type_style):
    """The break of shown into two rows where the wider row is narrowest (FBSUIPaint::BreakPieces: between words, and
    between Chinese or Japanese characters): (first, second, the wider row's width at the type's size), or None when
    it is one piece."""
    pieces = []   # (piece, a space stood before it)
    for word_index, word in enumerate(shown.split()):
        start = len(pieces)
        current = ""
        for ch in word:
            if CJK_PIECE.match(ch):
                if current:
                    pieces.append([current, False])
                pieces.append([ch, False])
                current = ""
            else:
                current += ch
        if current:
            pieces.append([current, False])
        if word_index and len(pieces) > start:
            pieces[start][1] = True
    best = None
    for cut in range(1, len(pieces)):
        rows = ["", ""]
        for index, (piece, spaced) in enumerate(pieces):
            row = 0 if index < cut else 1
            rows[row] += (" " if rows[row] and spaced else "") + piece
        wider = max(measure(rows[0], culture, type_style), measure(rows[1], culture, type_style))
        if best is None or wider < best[2]:
            best = (rows[0], rows[1], wider)
    return best


def scaled(type_style, share):
    return dict(type_style, size=type_style["size"] * share)


def lay_label(shown, culture, type_style, room, one_smallest, two_largest, two_smallest):
    """A name laid out in room as the game does: (rows, share, the widest row at that share, cut)."""
    full = measure(shown, culture, type_style)
    share = 1.0 if full <= room else max(room / full, one_smallest)
    if not over(full * share, room):
        return [shown], share, full * share, False
    split = two_rows(shown, culture, type_style)
    if split is None:
        # One word, which cannot break: smaller in its one row, down to the two rows' smallest.
        share = max(room / full, two_smallest)
        return [shown], share, full * share, over(full * share, room)
    first, second, wider = split
    share = min(max(room / wider, two_smallest), two_largest)
    return [first, second], share, wider * share, over(wider * share, room)


def over(width, room):
    """Wider than room, as the painter cuts: strictly, less the rounding of room / width * width."""
    return width > room * (1 + 1e-9)


def label_faults(culture, have):
    """The title's place names and small lines, and the minimap's zone names, as laid out in this language (check 6):
    (rows, findings), each row (what, English, rows, share, width, room, cut)."""
    data = os.path.join(GAME, "Content", "BrokenSky", "Data")
    with open(os.path.join(data, "ui_layout.json"), encoding="utf-8") as handle:
        groups = json.load(handle)["groups"]
    with open(os.path.join(data, "ui_tokens.json"), encoding="utf-8") as handle:
        types = json.load(handle)["type"]
    with open(os.path.join(data, "places.json"), encoding="utf-8") as handle:
        design = json.load(handle)
    settings = "UI/BSUISettings.h"
    number = r"([0-9.]+)f?\s*;"
    one_smallest = source_value(settings, number, "BannerSmallestName", float)
    two_largest = source_value(settings, number, "BannerTwoRowsLargest", float)
    two_smallest = source_value(settings, number, "BannerTwoRowsSmallest", float)
    zone_smallest = source_value(settings, number, "ZoneNameSmallest", float)
    smallest_place = source_value(settings, number, "PlaceBannerMinRadius", float)
    tr = (lambda text: have.get(text, "").strip() and have[text] or text) if culture != "en" else (lambda text: text)
    capital = lambda text: text[:1].upper() + text[1:]      # UBSUISubsystem::RegionDisplayName ("the Riftway")
    regions = [capital(r["name"]) for r in design.get("regions", []) if r.get("name")]
    places = sorted({p["name"] for p in design.get("places", []) if isinstance(p, dict) and p.get("name") and p.get("radius_cm", 0) >= smallest_place})
    name_room = groups["hud.banner"]["parts"]["name"][2]
    sub_room = groups["hud.banner"]["parts"]["sub"][2]
    zone_room = groups["hud.minimap"]["parts"]["zone"][2] - 16      # 8 px at each end (BSUILayZone)
    rows = []
    for place in places:
        shown = tr(place).upper()
        lay = lay_label(shown, culture, types["banner.top.name"], name_room, one_smallest, two_largest, two_smallest)
        rows.append(("title", place) + lay[:3] + (name_room, lay[3]))
    for region in regions:
        shown = tr(region).upper()
        # The small line is one row, drawn smaller down to BannerSmallestName (BSUILayBanner).
        full = measure(shown, culture, types["banner.top.sub"])
        share = 1.0 if full <= sub_room else max(sub_room / full, one_smallest)
        rows.append(("title's small line", region, [shown], share, full * share, sub_room, over(full * share, sub_room)))
        lay = lay_label(shown, culture, types["label"], zone_room, 1.0, 1.0, zone_smallest)
        rows.append(("minimap", region) + lay[:3] + (zone_room, lay[3]))
    return rows, [row for row in rows if row[6]]


def check(culture, texts, latin, faces):
    have = loc.translations(culture)
    missing = [t for t in texts if not have.get(t, "").strip()]
    faults, long_rows, glyphs = [], [], {}
    face = faces.get(culture)
    for text in texts:
        translation = have.get(text, "")
        if not translation.strip():
            continue
        english = loc.source_of(text)
        for fault in argument_faults(english, translation, culture):
            faults.append((text, fault))
        ratio = too_long(english, translation)
        if ratio is not None:
            long_rows.append((ratio, english, translation))
        for ch in set(translation):
            cp = ord(ch)
            if cp < 0x20 or ch in "\n\t":
                continue
            drawn_by = face if (face is not None and script_face(culture, cp)) else latin
            if cp not in drawn_by:
                glyphs.setdefault(ch, []).append(english)
    out_dir = os.path.join(GAME, "Saved", "Lang")
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, f"long_{culture}.txt"), "w", encoding="utf-8", newline="\n") as handle:
        for ratio, english, translation in sorted(long_rows, reverse=True):
            handle.write(f"{ratio:.2f}\t{english}\t{translation}\n")
    with open(os.path.join(out_dir, f"glyphs_{culture}.txt"), "w", encoding="utf-8", newline="\n") as handle:
        for ch, where in sorted(glyphs.items()):
            handle.write(f"U+{ord(ch):04X} {ch}\t{len(where)} text(s)\t{where[0][:80]}\n")
    with open(os.path.join(out_dir, f"untranslated_{culture}.txt"), "w", encoding="utf-8", newline="\n") as handle:
        for text in missing:
            handle.write(text + "\n")
    fit, near = fit_faults(culture, have)
    with open(os.path.join(out_dir, f"fit_{culture}.txt"), "w", encoding="utf-8", newline="\n") as handle:
        for wide, room, part, shown in fit:
            handle.write(f"{wide:.0f}/{room}\ttoast {part}\t{shown}\n")
        for wide, room, part, shown in near:
            handle.write(f"{wide:.0f}/{room}\tnear the edge (fits; see it in the game)\ttoast {part}\t{shown}\n")
    labels, cut = label_faults(culture, have)
    with open(os.path.join(out_dir, f"labels_{culture}.txt"), "w", encoding="utf-8", newline="\n") as handle:
        for what, english, rows, share, wide, room, is_cut in labels:
            handle.write(f"{'CUT' if is_cut else 'fits'}\t{what}\t{english}\t{len(rows)} row(s) at {share * 100:.0f}%, "
                         f"{wide:.0f}/{room} px\t{' / '.join(rows)}\n")
    return dict(texts=len(texts), translated=len(texts) - len(missing), missing=missing, faults=faults, long=long_rows, glyphs=glyphs,
                fit=fit, near=near, labels=labels, cut=cut)


def main():
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    strict = "--strict" in sys.argv
    cultures = args or loc.CULTURES
    texts = loc.gather()
    latin = cmap_of(LATIN[:1]) & cmap_of(LATIN[1:2])   # the text face, regular and bold (the display face is checked below)
    # The display face, and its companion only in the range it is given (BSUIStyle.cpp: the second alphabet, U+0400-U+052F).
    display = cmap_of(LATIN[2:]) | {cp for cp in cmap_of(SECOND) if 0x0400 <= cp <= 0x052F}
    faces = {c: cmap_of(files[:1]) & cmap_of(files[1:]) for c, files in {**CJK_FACE, **SCRIPT_FACE}.items()}   # regular and bold
    bad = 0
    for culture in cultures:
        if culture not in loc.CULTURES:
            print(f"{culture}: the game ships no such language (Tools/Loc/loc.py CULTURES: {loc.CULTURES})")
            bad += 1
            continue
        r = check(culture, texts, latin, faces)
        # The display face (titles, buttons) must have the language's letters and marks too, outside the script
        # ranges (those are drawn by the companion faces checked above).
        # Only the texts the game has now, and only letters and punctuation (what titles and buttons are made of; a symbol
        # such as an arrow is drawn by the text face, which the glyph check above reads; a space or control draws nothing).
        have = loc.translations(culture)
        no_display = sorted({ch for text in texts for ch in have.get(text, "") + have.get(text, "").upper()
                             if not script_face(culture, ord(ch)) and unicodedata.category(ch)[0] in "LP" and ord(ch) not in display})
        findings = len(r["missing"]) + len(r["faults"]) + len(r["glyphs"]) + len(no_display) + len(r["fit"]) + len(r["cut"])
        bad += findings
        print(f"{culture}: {r['texts']} texts, {r['translated']} translated, {len(r['missing'])} untranslated, {len(r['faults'])} argument "
              f"fault(s), {len(r['long'])} much longer than the English, {len(r['glyphs'])} character(s) no face draws, "
              f"{len(r['fit'])} toast line(s) too wide for their box, {len(r['cut'])} place name(s) cut "
              f"({sum(1 for row in r['labels'] if len(row[2]) > 1)} of {len(r['labels'])} in two rows)"
              + (f", {len(no_display)} letter(s) the display face lacks: {''.join(no_display[:20])}" if no_display else ""))
        for text, fault in r["faults"][:25]:
            print(f"  FAULT {fault}: {loc.source_of(text)[:90]!r}")
        if len(r["faults"]) > 25:
            print(f"  ... and {len(r['faults']) - 25} more faults")
        for ch, where in list(r["glyphs"].items())[:15]:
            print(f"  GLYPH U+{ord(ch):04X} {ch} in {len(where)} text(s), e.g. {where[0][:70]!r}")
        for wide, room, part, shown in r["fit"][:10]:
            print(f"  FIT toast {part} {wide:.0f} px in {room}: see Saved/Lang/fit_{culture}.txt")
        for what, english, rows, share, wide, room, is_cut in r["cut"][:10]:
            print(f"  CUT {what} {english!r}: {wide:.0f} px in {room}: see Saved/Lang/labels_{culture}.txt")
        if r["near"]:
            print(f"  {len(r['near'])} toast line(s) fit within {100 - NEAR * 100:.0f}% of their box: listed in Saved/Lang/fit_{culture}.txt to see in the game")
        print(f"  lists: Saved/Lang/untranslated_{culture}.txt, long_{culture}.txt, glyphs_{culture}.txt, fit_{culture}.txt, labels_{culture}.txt")
    print("lang_check: " + ("clean" if not bad else f"{bad} finding(s)"))
    return 1 if strict and bad else 0


if __name__ == "__main__":
    sys.exit(main())
