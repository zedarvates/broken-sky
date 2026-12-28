"""One verified TLS connection per message, or private mail for a keeper to read in the home."""
import json
import os
import secrets
import smtplib
import ssl
from email import policy
from email.message import EmailMessage
from email.utils import formatdate, make_msgid

from . import limits, pg

TITLE = "The Broken Sky"


def settings(home):
    path = os.path.join(home.path, "mail.json")
    if not os.path.exists(path):
        pg.write_private(path, json.dumps({"mode": "folder"}))
    if not pg.rights_are_only_this_users(path):
        pg.only_this_user(path)
    return validate(path)


def validate(path):
    """Also used by the installer before it changes a host."""
    try:
        with open(path, encoding="utf-8") as f:
            cfg = json.load(f)
        if cfg == {"mode": "folder"}:
            return cfg
        if (cfg["mode"] == "smtp" and cfg["tls"] in ("starttls", "implicit")
                and type(cfg["port"]) is int and 0 < cfg["port"] <= 65535
                and all(isinstance(cfg[k], str) and cfg[k] and "\n" not in cfg[k] and "\r" not in cfg[k]
                        for k in ("host", "sender", "username", "password"))
                and set(cfg) <= {"mode", "host", "port", "tls", "sender", "username", "password", "ca_file"}):
            return cfg
    except (KeyError, TypeError, ValueError, OSError):
        pass
    raise SystemExit("invalid private mail.json, see the accounts README")


def message(recipient, purpose, code, sender=None):
    if purpose == "confirm":
        text = f"Your code to confirm your email is {code}."
    elif purpose == "reset":
        text = f"Your code to reset your password is {code}."
    elif purpose == "registered":
        text = ("Someone asked to register this email again. Your account is already confirmed. "
                "Log in or choose Forgot password in the game.")
    else:
        text = ("Someone asked for an account code. There is no matching account ready for this step. "
                "Register or finish confirming your email in the game.")
    if code:
        text += "\nEnter it in the game within 15 minutes. Never share it with another player."
    msg = EmailMessage(policy=policy.SMTP)
    msg["To"] = recipient
    msg["Subject"] = TITLE
    msg["Date"] = formatdate(localtime=False)
    if sender is not None:
        msg["From"] = sender
        addresses = msg["From"].addresses
        if len(addresses) != 1 or not addresses[0].domain:
            raise ValueError("expected a single sender with a domain")
        domain = addresses[0].domain
    else:
        domain = "mail.invalid"
    msg["Message-ID"] = make_msgid(domain=domain)
    msg.set_content(f"{TITLE}\n\n{text}\n\nIf you did not ask for this, ignore this message.")
    return msg


class Mailer:
    def __init__(self, home):
        self.cfg = settings(home)
        self.mode = self.cfg["mode"]
        if self.mode == "folder":
            self.folder = os.path.join(home.path, "outbox")
            os.makedirs(self.folder, mode=pg.PRIVATE_DIR_MODE, exist_ok=True)
            if not pg.private_folder(self.folder):
                raise SystemExit("outbox must be private")
        else:
            self.context = ssl.create_default_context(cafile=self.cfg.get("ca_file"))

    def send(self, recipient, purpose, code=None):
        cfg = self.cfg
        msg = message(recipient, purpose, code, cfg.get("sender"))
        if self.mode == "folder":
            name = os.path.join(self.folder, secrets.token_hex(16) + ".eml")
            part = name + ".part"
            try:
                pg.write_private(part, msg.as_string(policy=policy.SMTPUTF8))
                os.replace(part, name)
            finally:
                if os.path.exists(part):
                    os.remove(part)
            return
        args = (cfg["host"], cfg["port"])
        if cfg["tls"] == "implicit":
            client = smtplib.SMTP_SSL(*args, timeout=limits.SMTP_TIMEOUT, context=self.context)
        else:
            client = smtplib.SMTP(*args, timeout=limits.SMTP_TIMEOUT)
        try:
            if cfg["tls"] == "starttls":
                client.starttls(context=self.context)
            client.login(cfg["username"], cfg["password"])
            client.send_message(msg, from_addr=msg["From"].addresses[0].addr_spec, to_addrs=[recipient])
        finally:
            # A broken QUIT after the server accepted DATA must not undo a delivered code.
            client.close()
