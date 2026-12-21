"""Read the public bulletin. Only a local operator can publish a replacement."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import tempfile

from .auth import Refused


LANGUAGES = ("en", "ru", "es-ES", "pt-BR", "zh-Hans", "ja", "fr", "it", "de", "ko", "ar")
MAX_FILE = 256 * 1024
MAX_TEXT = 16384


def location():
    return Path(os.environ.get("BS_NEWS_FILE", Path(__file__).with_name("news.json")))


def _unique(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("Duplicate JSON field")
    return result


def read(path):
    with path.open("rb") as stream:
        raw = stream.read(MAX_FILE + 1)
    if len(raw) > MAX_FILE:
        raise ValueError("Bulletin exceeds 256 KiB")
    data = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=_unique)
    if not isinstance(data, dict) or set(data) != {"edition", "texts"}:
        raise ValueError("Expected edition and texts")
    edition, texts = data["edition"], data["texts"]
    if not isinstance(edition, str) or not re.fullmatch(r"[a-zA-Z0-9._-]{1,32}", edition):
        raise ValueError("Invalid edition")
    if not isinstance(texts, dict) or set(texts) != set(LANGUAGES):
        raise ValueError("Expected exactly " + ", ".join(LANGUAGES))
    for language, text in texts.items():
        if (not isinstance(text, str) or not text.strip() or len(text.encode()) > MAX_TEXT
                or text.count("\n") > 255 or any(ord(c) < 32 and c != "\n" for c in text)):
            raise ValueError(f"Invalid text for {language}")
    canonical = json.dumps(data, sort_keys=True, ensure_ascii=False, separators=(",", ":")).encode()
    return data, hashlib.sha256(canonical).hexdigest(), raw


def current(language="en"):
    try:
        data, revision, _ = read(location())
    except (OSError, ValueError, RecursionError):
        raise Refused("unavailable") from None
    tag = language.lower().replace("_", "-") if isinstance(language, str) else "en"
    lang = next((key for key in LANGUAGES if key.lower() == tag), None)
    if not lang:
        base = tag.split("-")[0]
        lang = next((key for key in LANGUAGES if key.split("-")[0] == base), "en")
    return dict(edition=data["edition"], revision=revision, language=lang, text=data["texts"][lang])


def publish(draft):
    """Replace the live file only after checking the exact bytes being installed."""
    data, revision, raw = read(draft)
    target = location()
    if draft.resolve() == target.resolve():
        raise ValueError("Publish a separate draft, not the live file")
    temp = tempfile.NamedTemporaryFile(dir=target.parent, prefix=".news-", delete=False)
    path = Path(temp.name)
    try:
        with temp:
            temp.write(raw)
            temp.flush()
            os.fsync(temp.fileno())
        if target.exists():
            path.chmod(target.stat().st_mode & 0o777)
        path.replace(target)
    finally:
        path.unlink(missing_ok=True)
    return data["edition"], revision


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["check", "publish"])
    parser.add_argument("draft", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "publish":
            edition, revision = publish(args.draft)
        else:
            data, revision, _ = read(args.draft)
            edition = data["edition"]
    except (OSError, ValueError, RecursionError) as error:
        parser.error(str(error))
    print(f"{edition} {revision} ({len(LANGUAGES)} languages)")
