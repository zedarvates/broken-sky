"""Published realm terms. Replace the server file atomically to publish an edition."""
import hashlib
import json
import os
from pathlib import Path
import re

from .auth import Refused


def current(language="en"):
    path = Path(os.environ.get("BS_TERMS_FILE", Path(__file__).with_name("terms.json")))
    try:
        with path.open(encoding="utf-8-sig") as file:
            data = json.loads(file.read(131073))
        edition, texts = data["edition"], data["texts"]
        if not re.fullmatch(r"[a-zA-Z0-9._-]{1,32}", edition) or not isinstance(texts, dict) or "en" not in texts:
            raise ValueError
        for key, text in texts.items():
            if (not re.fullmatch(r"[a-zA-Z-]{2,16}", key) or not isinstance(text, str)
                    or not text.strip() or len(text.encode()) > 16384
                    or any(ord(char) < 32 and char != "\n" for char in text)):
                raise ValueError
        canonical = json.dumps([edition, texts], sort_keys=True, separators=(",", ":"))
        revision = hashlib.sha256(canonical.encode()).hexdigest()
    except (OSError, KeyError, TypeError, ValueError):
        raise Refused("unavailable") from None
    lang = language if isinstance(language, str) else "en"
    if lang not in texts:
        lang = lang.split("-")[0]
    if lang not in texts:
        lang = "en"
    return dict(edition=edition, revision=revision, language=lang, text=texts[lang])


def require(accepted):
    if accepted != current()["revision"]:
        raise Refused("terms_required")


def accept(connection, account, revision):
    # Serialize devices accepting for the same account. Read the file after taking the lock.
    connection.execute("SELECT id FROM accounts WHERE id=%s FOR UPDATE", (account,))
    document = current()
    if revision != document["revision"]:
        raise Refused("terms_required")
    connection.execute(
        "UPDATE accounts SET terms_revision=%s, terms_edition=%s, terms_at=clock_timestamp() "
        "WHERE id=%s AND terms_revision IS DISTINCT FROM %s",
        (revision, document["edition"], account, revision))
    return {"revision": revision}
