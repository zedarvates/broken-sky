"""Make the Korean and Arabic companion font subsets for Broken Sky (lang-003, 19 Dec 2026).

The game draws Korean with Noto Sans KR and Arabic with Noto Sans Arabic (both SIL OFL 1.1), in every interface
family as companions of the Latin faces (Source/BrokenSky/UI/BSUIStyle.cpp: BuildFonts). The subsets keep Hangul and
Arabic with their punctuation and layout tables, in Regular (400) and Bold (700) weights.

Sources (download into --source-dir):
  https://raw.githubusercontent.com/google/fonts/main/ofl/notosanskr/NotoSansKR%5Bwght%5D.ttf
  https://raw.githubusercontent.com/google/fonts/main/ofl/notosansarabic/NotoSansArabic%5Bwdth%2Cwght%5D.ttf
Their licences are beside the subsets as NotoSansKR-OFL.txt and NotoSansArabic-OFL.txt.

Usage:
  python game/Tools/Lang/subset_scripts.py
  python game/Tools/Lang/subset_scripts.py --source-dir path/to/fonts
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GAME = os.path.normpath(os.path.join(HERE, "..", ".."))
DEST = os.path.join(GAME, "SourceArt", "UI", "Fonts")

KOREAN_RANGES = [(0x20, 0x7E), (0xA0, 0xFF), (0x1100, 0x11FF), (0x2000, 0x206F), (0x3000, 0x303F),
                 (0x3130, 0x318F), (0xAC00, 0xD7A3), (0xA960, 0xA97F), (0xD7B0, 0xD7FF), (0xFF00, 0xFFEF)]
ARABIC_RANGES = [(0x20, 0x7E), (0xA0, 0xFF), (0x600, 0x6FF), (0x750, 0x77F), (0x870, 0x89F), (0x8A0, 0x8FF),
                 (0x2000, 0x206F), (0xFB50, 0xFDFF), (0xFE70, 0xFEFF)]


def unicodes(ranges):
    out = set()
    for lo, hi in ranges:
        out.update(range(lo, hi + 1))
    return out


def make(source, axes, ranges, target):
    from fontTools.ttLib import TTFont
    from fontTools.varLib.instancer import instantiateVariableFont
    from fontTools import subset
    font = TTFont(source)
    font = instantiateVariableFont(font, axes, inplace=True)
    options = subset.Options()
    options.layout_features = ["*"]      # Arabic shaping: init/medi/fina/isol, rlig, etc.
    options.name_IDs = ["*"]
    options.name_legacy = True
    options.name_languages = ["*"]
    options.notdef_outline = True
    options.recalc_timestamp = False
    options.drop_tables += ["DSIG"]
    subsetter = subset.Subsetter(options=options)
    subsetter.populate(unicodes=unicodes(ranges))
    subsetter.subset(font)
    font.save(target)
    print(f"{os.path.basename(target)}: {os.path.getsize(target)} bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-dir", default=DEST)
    args = parser.parse_args()
    sources = {
        "kr": os.path.join(args.source_dir, "NotoSansKR-VF.ttf"),
        "ar": os.path.join(args.source_dir, "NotoSansArabic-VF.ttf"),
    }
    for key, path in sources.items():
        if not os.path.exists(path):
            raise SystemExit(f"missing variable font: {path} (see the URLs in this script)")
    make(sources["kr"], {"wght": 400}, KOREAN_RANGES, os.path.join(DEST, "NotoSansKR-Regular-Subset.ttf"))
    make(sources["kr"], {"wght": 700}, KOREAN_RANGES, os.path.join(DEST, "NotoSansKR-Bold-Subset.ttf"))
    make(sources["ar"], {"wdth": 100, "wght": 400}, ARABIC_RANGES, os.path.join(DEST, "NotoSansArabic-Regular-Subset.ttf"))
    make(sources["ar"], {"wdth": 100, "wght": 700}, ARABIC_RANGES, os.path.join(DEST, "NotoSansArabic-Bold-Subset.ttf"))


if __name__ == "__main__":
    main()
