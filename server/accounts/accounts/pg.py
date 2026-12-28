"""PostgreSQL and the keys, managed from a private home folder with the standard library.

A home folder holds one database and everything that is not in Git:
  accounts-home.json  the service's mark: only a folder with it (or a new or empty one) is ever changed or started
  restore.unfinished  there only while a restore has begun and not ended; the service does not start then
  keys.json      the database's two passwords, the test login's key and each realm's key (made once and kept; a
                 restore makes the realms' new): for the service and the admin scripts only, this Windows user's alone
  callers/       one file for each caller, holding only its own key: realm-<n>.json for realm n's server, and
                 test-login.json for a test client (the start scripts give a caller its own file's path)
  data/          the database's files
  logs/          postgres.log and service.log
  run/           service.pid (the service's record) and service.ready (written by the service)
  backups/       the copies made by `run.py backup`
The PostgreSQL 18 binaries are shared by every home. The platform adapter locates them.
"""
from ipaddress import IPv4Address
from socket import INADDR_LOOPBACK

LOCAL_IPV4 = str(IPv4Address(INADDR_LOOPBACK))

import base64
import contextlib
import hashlib
import hmac
import json
import os
import secrets
import subprocess
import sys
import threading
import time

from .host import LOCAL, ROOT, clean_env, run_tool as _run, system

VENV_PYTHON = system.VENV_PYTHON
tool, setup_postgres = system.tool, system.setup_postgres
create_private = system.create_private
only_this_user, private_folder = system.only_this_user, system.private_folder
# On Windows, Python 3.13+ treats 0700 specially and adds explicit grants to
# Administrators and SYSTEM. Inherit instead, then restrict and verify the
# empty home before writing anything. Its outbox inherits that private ACL.
PRIVATE_DIR_MODE = 0o755 if os.name == "nt" else 0o700
rights_are_only_this_users, tree_is_private = system.rights_are_only_this_users, system.tree_is_private
this_user = getattr(system, "this_user", system.this_sid)

ADMIN = "bs_admin"      # the database's owner: makes the service's role and database, and copies it
SERVICE = "bs_accounts"  # the service's own role: owns the database "accounts" only
DATABASE = "accounts"
REALMS = 10
SCRAM_ITERATIONS = 4096
# The mark a folder gets when it is made a home: only a folder with it (or a new or empty one) is ever touched.
HOME_MARK = "accounts-home.json"
HOME_MARK_CONTENT = {"made_by": "server/accounts", "about": "A home of the accounts service (server/accounts/README.md)"}


def scram_verifier(password):
    """PostgreSQL's stored form of a SCRAM-SHA-256 password, so that the password itself is never in SQL."""
    salt = secrets.token_bytes(16)
    salted = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, SCRAM_ITERATIONS)
    client_key = hmac.new(salted, b"Client Key", hashlib.sha256).digest()
    stored_key = hashlib.sha256(client_key).digest()
    server_key = hmac.new(salted, b"Server Key", hashlib.sha256).digest()
    b64 = lambda b: base64.b64encode(b).decode("ascii")
    return f"SCRAM-SHA-256${SCRAM_ITERATIONS}:{b64(salt)}${b64(stored_key)}:{b64(server_key)}"


def write_private(path, text):
    """A new file that only this user may read from its first moment, then the (secret) text, on the disk before it
    is closed (a key or a mark that must outlive a power cut)."""
    with create_private(path) as f:
        f.write(text.encode("utf-8"))
        f.flush()
        os.fsync(f.fileno())


def setup_venv(log=print):
    """The service's own Python with psycopg (requirements.txt), outside Git."""
    if not os.path.exists(VENV_PYTHON):
        subprocess.run([sys.executable, "-m", "venv", os.path.join(LOCAL, "venv")], check=True)
    subprocess.run([VENV_PYTHON, "-m", "pip", "install", "-q", "--disable-pip-version-check", "-r",
                    os.path.join(ROOT, "requirements.txt")], check=True)
    log(f"venv: {VENV_PYTHON}")


_LOCKS, _LOCKS_GUARD = {}, threading.Lock()


def copy_is_whole(path):
    """Reads a copy from its first byte to its last, as a restore would, and writes it nowhere."""
    r = subprocess.run([tool("pg_restore"), "-f", "-", path], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, env=clean_env(), timeout=3600)
    return r.returncode == 0


class Home:
    """One database with its keys, on its own port."""

    def __init__(self, path, db_port):
        self.path = os.path.abspath(path)
        self.db_port = int(db_port)
        self.data = os.path.join(self.path, "data")
        self.logs = os.path.join(self.path, "logs")
        self.run = os.path.join(self.path, "run")
        self.backups = os.path.join(self.path, "backups")
        self.keys_file = os.path.join(self.path, "keys.json")
        self.callers = os.path.join(self.path, "callers")
        self.lock_file = os.path.join(self.path, "home.lock")
        self.mark = os.path.join(self.path, HOME_MARK)
        self.restore_mark = os.path.join(self.path, "restore.unfinished")
        self._keys = None
        self._secured = False

    @contextlib.contextmanager
    def lock(self, wait_s=120):
        """One init, start, stop, copy or restore of this home at a time: a second one waits (on this machine, any
        process) at most wait_s in all. The same thread may take it again inside (start inside init); another thread
        of this process waits."""
        end = time.monotonic() + wait_s
        with _LOCKS_GUARD:
            mine = _LOCKS.setdefault(os.path.normcase(self.path), [threading.RLock(), 0])
        if not mine[0].acquire(timeout=wait_s):
            raise SystemExit(f"{self.path}: another start, stop or copy of this home in this program holds its lock")
        try:
            if mine[1]:
                mine[1] += 1
                try:
                    yield
                finally:
                    mine[1] -= 1
                return
            with self._file_lock(end):
                mine[1] = 1
                try:
                    yield
                finally:
                    mine[1] = 0
        finally:
            mine[0].release()

    @contextlib.contextmanager
    def _file_lock(self, end):
        """The lock file, waited for until `end` (one deadline with the thread's lock); the home is audited once it
        is held."""
        self.secure()
        if os.path.lexists(self.lock_file) and system.redirected(self.lock_file):
            raise SystemExit("refusing a redirected home lock")
        fd = os.open(self.lock_file, os.O_RDWR | os.O_CREAT | getattr(os, "O_NOFOLLOW", 0), 0o600)
        try:
            while True:
                try:
                    system.lock(fd)
                    break
                except OSError:
                    if time.monotonic() > end:
                        raise SystemExit(f"{self.path}: another start, stop or copy of this home holds its lock")
                    time.sleep(0.2)
            try:
                self.audit()
                yield
            finally:
                os.lseek(fd, 0, os.SEEK_SET)
                system.unlock(fd)
        finally:
            os.close(fd)

    def is_home(self):
        """The folder holds the service's own mark (written when it was made a home), and nothing else makes it one."""
        try:
            with open(self.mark, encoding="utf-8") as f:
                return json.load(f) == HOME_MARK_CONTENT
        except (OSError, ValueError):
            return False

    def secure(self):
        """The home folder is this user's alone before anything is written in it: what is made inside (keys, the
        database's files, initdb's password file, logs, copies) takes only his rights from it. Only a folder that is
        new, empty or holds the service's mark has its rights changed or its database touched; any other is refused,
        and so is a home that is itself a link or a junction. What is inside is checked by audit()."""
        if os.path.lexists(self.path) and system.redirected(self.path):
            raise SystemExit(f"{self.path} is a link or a junction: give the folder it leads to as the home")
        if os.path.lexists(self.mark) and system.redirected(self.mark):
            raise SystemExit("refusing a redirected home mark")
        if not os.path.exists(self.path) or not os.listdir(self.path):
            os.makedirs(self.path, mode=PRIVATE_DIR_MODE, exist_ok=True)
            only_this_user(self.path, tree=True)
            write_private(self.mark, json.dumps(HOME_MARK_CONTENT))
        elif not self.is_home():
            raise SystemExit(f"{self.path} is not empty and has no mark of the accounts service ({HOME_MARK}): its "
                             "rights are not changed and nothing in it is started or stopped; choose a new or empty "
                             "folder")
        if not private_folder(self.path):
            only_this_user(self.path, tree=True)

    def _tree(self):
        """Every folder and file in the home, at any depth, and every link or junction in it, which is never entered
        (os.walk would enter a junction on this Python)."""
        folders, files, redirected, todo = [], [], [], [self.path]
        while todo:
            with os.scandir(todo.pop()) as entries:
                for e in entries:
                    if system.redirected(e.path):
                        redirected.append(e.path)
                    elif e.is_dir(follow_symlinks=False):
                        folders.append(e.path)
                        todo.append(e.path)
                    else:
                        files.append(e.path)
        return folders, files, redirected

    def audit(self):
        """Everything in the home, at any depth, checked once for this object (under the home's lock): no link or
        junction (a step could be led to another folder or database), every owner this user (or the administrators or
        SYSTEM), every right on every file and folder his (icacls /T, its own rights and the inherited), and every
        folder passing his right down to what is made in it ((OI)(CI)). A right of another's, or a folder that passes
        none down, has its own rights taken off, so it takes the home's; a link or another owner stops everything."""
        if self._secured:
            return
        # PostgreSQL can replace pg_internal.init during a live audit. Restart the entire scan
        # if an entry went away. A present file with a different owner always fails closed.
        for attempt in range(3):
            try:
                self._audit_once()
                self._secured = True
                return
            except FileNotFoundError:
                if attempt == 2:
                    raise
                time.sleep(0.1)

    def _audit_once(self):
        folders, files, redirected = self._tree()
        if redirected:
            os.lstat(redirected[0])
            raise SystemExit(f"{redirected[0]} is a link or a junction inside the home: remove it; nothing is done")
        me = system.this_sid()
        for path in [self.path] + folders + files:
            owner = system.owner_sid(path)
            if owner is None:
                os.lstat(path)
            if owner != me and owner not in system.OWNERS_ALSO:
                raise SystemExit(f"{path} has another owner: nothing is done; look at it")
        system.audit_modes(self.path, folders, files)

    # ------------------------------------------------------------------------------------------- the keys
    def keys(self):
        """The keys, made once and kept: the start scripts give them to the realms and the test clients. The files'
        rights are checked at the first call of this object; later calls give what it read."""
        if self._keys is not None:
            return self._keys
        self.secure()
        self.audit()
        if not os.path.exists(self.keys_file):
            keys = {
                "about": "Made by server/accounts on its first start. Never in Git, never in a report.",
                "db_admin": secrets.token_urlsafe(24),
                "db_service": secrets.token_urlsafe(24),
                "code_key": secrets.token_urlsafe(32),
                "test_login_key": secrets.token_urlsafe(24),
                "realm_keys": {str(i): secrets.token_urlsafe(24) for i in range(1, REALMS + 1)},
            }
            self._write_keys(keys)
        elif not rights_are_only_this_users(self.keys_file):
            only_this_user(self.keys_file)
        with open(self.keys_file, encoding="utf-8") as f:
            keys = json.load(f)
        if "code_key" not in keys:
            keys["code_key"] = secrets.token_urlsafe(32)
            self._write_keys(keys)
        self.write_callers(keys)
        self._keys = keys
        return keys

    def _write_keys(self, keys):
        part = self.keys_file + ".part"
        if os.path.exists(part):
            os.remove(part)
        write_private(part, json.dumps(keys, indent=1))
        os.replace(part, self.keys_file)

    def new_realm_keys(self):
        """Each realm gets a new key (and its caller's file the new one): a realm process started before this can
        make no call any more, whatever it sends. Brought about by a restore."""
        keys = dict(self.keys())
        keys["realm_keys"] = {str(i): secrets.token_urlsafe(24) for i in range(1, REALMS + 1)}
        self._write_keys(keys)
        self._keys = None
        self.keys()

    def caller_file(self, who):
        """The path of one caller's own key file: who is a realm's number, or "test-login"."""
        return os.path.join(self.callers, f"realm-{who}.json" if isinstance(who, int) else f"{who}.json")

    def write_callers(self, keys):
        """Each caller's own file holds its own key and nothing else, and only this user may read it. A file that
        is missing, holds anything else or has other rights is written again."""
        os.makedirs(self.callers, exist_ok=True)
        wanted = {self.caller_file(int(n)): {"realm": int(n), "key": k} for n, k in keys["realm_keys"].items()}
        wanted[self.caller_file("test-login")] = {"test_login_key": keys["test_login_key"]}
        for path, content in wanted.items():
            try:
                with open(path, encoding="utf-8") as f:
                    same = json.load(f) == content
            except (OSError, ValueError):
                same = False
            if same and rights_are_only_this_users(path):
                continue
            part = path + ".part"
            if os.path.exists(part):
                os.remove(part)
            write_private(part, json.dumps(content))
            os.replace(part, path)

    def env(self, who=ADMIN):
        """For psql, pg_dump and pg_restore: none of the environment's PG settings is taken, and every connection goes
        to the IPv4 loopback (PGHOSTADDR is set, so an inherited one cannot send it to another database)."""
        e = clean_env()
        k = self.keys()
        e["PGPASSWORD"] = k["db_admin"] if who == ADMIN else k["db_service"]
        e["PGHOSTADDR"] = LOCAL_IPV4
        return e

    # ------------------------------------------------------------------------------------------- the database
    def made(self):
        return os.path.exists(os.path.join(self.data, "PG_VERSION"))

    def ready(self):
        """Made to its end: the service's role and database exist (init writes the mark last)."""
        return os.path.exists(os.path.join(self.data, "bs_ready"))

    def running(self):
        if not self.made():
            return False
        return _run([tool("pg_ctl"), "-D", self.data, "status"]).returncode == 0

    def holds_tables(self):
        """Whether the database holds the service's tables (the service made them at its first start)."""
        self.start()
        has_db = self.query("SELECT 1 FROM pg_database WHERE datname = 'accounts'", database="postgres").strip()
        if has_db != "1":
            return False
        return self.query("SELECT to_regclass('public.heroes') IS NOT NULL", database=DATABASE).strip() == "t"

    def init(self, log=print):
        """A new database: initdb with the admin's password, the IPv4 loopback only, then the service's role and database."""
        with self.lock():
            self._init(log)

    def _init(self, log):
        if self.ready():
            return
        if self.made():
            # A first start that ended half-way is made again in a new folder; the old one is set aside, never
            # deleted. A database that holds any database of its own (the service's, or another) is left as it is:
            # a mark that is missing there is a fault to look at, not a reason to start empty.
            try:
                self.start()
                held = self.query("SELECT count(*) FROM pg_database WHERE datname NOT IN "
                                  "('postgres', 'template0', 'template1')", database="postgres").strip()
            except Exception as e:
                raise SystemExit(f"{self.data} has no mark bs_ready and could not be read ({type(e).__name__}): "
                                 "it is left as it is; look at it by hand") from None
            if held != "0":
                raise SystemExit(f"{self.data} holds a database but has no mark bs_ready: it is left as it is. If it "
                                 "is whole, put the mark back; otherwise bring a copy back into a new home")
            self.stop("immediate")
            import datetime
            stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d-%H%M%S")
            aside = f"{self.data}-unfinished-{stamp}"
            for _ in range(50):                                   # the stopped database's files may be held a moment
                try:
                    os.replace(self.data, aside)
                    break
                except PermissionError:
                    time.sleep(0.2)
            else:
                raise SystemExit(f"{self.data} could not be set aside; it is left as it is")
            log(f"an unfinished database was set aside, not deleted: {aside}")
        keys = self.keys()
        for d in (self.logs, self.run, self.backups):
            os.makedirs(d, exist_ok=True)
        pw = os.path.join(self.run, "initdb.pw")
        if os.path.exists(pw):
            os.remove(pw)
        write_private(pw, keys["db_admin"] + "\n")
        try:
            subprocess.run([tool("initdb"), "-D", self.data, "-U", ADMIN, "-A", "scram-sha-256", "--pwfile", pw,
                            "-E", "UTF8", "--locale=C", "--no-instructions"], check=True, capture_output=True,
                           text=True, env=clean_env(), timeout=300)
        finally:
            os.remove(pw)
        with open(os.path.join(self.data, "postgresql.conf"), "a", encoding="utf-8") as f:
            f.write(f"\n# server/accounts: {LOCAL_IPV4} only, and no socket file\n"
                    f"listen_addresses = '{LOCAL_IPV4}'\n"
                    f"port = {self.db_port}\n"
                    "unix_socket_directories = ''\n")
        with open(os.path.join(self.data, "pg_hba.conf"), "w", encoding="utf-8") as f:
            f.write(f"# server/accounts: only TCP from {LOCAL_IPV4}, with a password\n"
                    f"host all all {LOCAL_IPV4}/32 scram-sha-256\n")
        self.start()
        sql = (f"CREATE ROLE {SERVICE} LOGIN PASSWORD '{scram_verifier(keys['db_service'])}';\n"
               f"CREATE DATABASE {DATABASE} OWNER {SERVICE} ENCODING 'UTF8';\n"
               f"REVOKE ALL ON DATABASE {DATABASE} FROM PUBLIC;\n")
        self.psql(sql, database="postgres")
        with open(os.path.join(self.data, "bs_ready"), "w", encoding="utf-8") as f:
            f.write("made by server/accounts\n")
        log(f"database made in {self.data} ({LOCAL_IPV4}:{self.db_port})")

    def listening_as(self):
        """The running database's port and first listen address, from its postmaster.pid; None when not running."""
        try:
            with open(os.path.join(self.data, "postmaster.pid"), encoding="utf-8") as f:
                lines = f.read().splitlines()
            return int(lines[3]), lines[5].strip()
        except (OSError, IndexError, ValueError):
            return None

    def start(self):
        with self.lock():
            self._start()
            self.check_identity()

    def _start(self):
        if self.running():
            seen = self.listening_as()
            if seen != (self.db_port, LOCAL_IPV4):
                raise SystemExit(f"the database in {self.data} runs as {seen}, not on {LOCAL_IPV4}:{self.db_port}: "
                                 "stop it first")
            return
        os.makedirs(self.logs, exist_ok=True)
        # No pipes: the database inherits pg_ctl's handles and would hold a pipe open for as long as it runs.
        with open(os.path.join(self.logs, "pg_ctl.log"), "ab") as out:
            subprocess.run([tool("pg_ctl"), "-D", self.data, "-l", os.path.join(self.logs, "postgres.log"), "-w",
                            "-t", "60", "-o", f"-p {self.db_port} -c listen_addresses={LOCAL_IPV4} "
                            "-c log_min_error_statement=panic -c log_error_verbosity=terse "
                            "-c log_parameter_max_length_on_error=0 -c log_statement=none", "start"],
                           check=True, stdin=subprocess.DEVNULL, stdout=out, stderr=out, env=clean_env(), timeout=120)

    def check_identity(self):
        """The database that answers on the IPv4 loopback at the home's port is this home's, and listens on the IPv4 loopback alone
        (its own settings, read by SQL: postmaster.pid names only the first address)."""
        row = self.query("SELECT current_setting('data_directory') || '|' || current_setting('listen_addresses') "
                         "|| '|' || current_setting('port')", database="postgres").strip()
        data, listen, port = (row.split("|") + ["", "", ""])[:3]
        same = os.path.normcase(os.path.realpath(data)) == os.path.normcase(os.path.realpath(self.data))
        if not same or listen.strip() != LOCAL_IPV4 or port.strip() != str(self.db_port):
            raise SystemExit(f"the database on {LOCAL_IPV4}:{self.db_port} is not this home's, or listens beyond "
                             f"{LOCAL_IPV4}: stop it first")

    def stop(self, mode="fast"):
        with self.lock():
            self._stop(mode)

    def _stop(self, mode):
        if self.running():
            subprocess.run([tool("pg_ctl"), "-D", self.data, "-m", mode, "-w", "-t", "60", "stop"], check=True,
                           capture_output=True, text=True, env=clean_env(), timeout=120)

    def psql(self, sql, database=DATABASE, flags=()):
        """Run SQL as the admin, given on stdin (no password on a command line). A failure names no SQL."""
        r = subprocess.run([tool("psql"), "-X", "-q", "-v", "ON_ERROR_STOP=1", *flags, "-h", LOCAL_IPV4, "-p",
                            str(self.db_port), "-U", ADMIN, "-d", database, "-f", "-"], input=sql,
                           capture_output=True, text=True, env=self.env(), timeout=300)
        if r.returncode != 0:
            raise RuntimeError(f"psql failed (exit {r.returncode}); see {self.logs}")
        return r.stdout

    def query(self, sql, database=DATABASE):
        """One value or row as plain text (psql -tA)."""
        return self.psql(sql, database=database, flags=("-t", "-A"))

    def conninfo(self):
        """For the service: its own role, on the IPv4 loopback."""
        return dict(host=LOCAL_IPV4, hostaddr=LOCAL_IPV4, port=self.db_port, user=SERVICE,
                    password=self.keys()["db_service"],
                    dbname=DATABASE, connect_timeout=15, application_name="bs-accounts")

    # ------------------------------------------------------------------------------------------- copies
    def backup(self, to=None):
        """Make a whole, private copy while the service runs. Exclude sessions, tickets and mail codes.
        Create the file with its owner's rights before writing any player data into it."""
        with self.lock():
            return self._backup(to)

    def _backup(self, to):
        os.makedirs(self.backups, exist_ok=True)
        if to is None:
            import datetime
            stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d-%H%M%S")
            to = os.path.join(self.backups, f"accounts-{stamp}.dump")
        folder = os.path.dirname(os.path.abspath(to))
        if not private_folder(folder):
            raise SystemExit(f"{folder}: a copy holds the players' accounts, so it goes only into a folder that this user "
                             "alone can read (the home's backups, or one made so)")
        self.check_identity()                                     # never a copy of another database
        part = to + ".part"
        if os.path.exists(part):
            os.remove(part)
        # pg_dump writes into the handle opened here, on a file that was this user's alone from its first moment; a
        # copy that fails half-way is not left behind.
        try:
            with create_private(part) as f:
                subprocess.run([tool("pg_dump"), "-h", LOCAL_IPV4, "-p", str(self.db_port), "-U", ADMIN, "-d",
                                DATABASE, "-Fc", *system.DUMP_OUTPUT, "--exclude-table-data=public.account_codes",
                                "--exclude-table-data=public.sessions", "--exclude-table-data=public.tickets"],
                               check=True, stdout=f, stderr=subprocess.PIPE, env=self.env(),
                               timeout=3600)
            # (Under its own name only once it has been read whole: what has the name of a copy is one.)
            if not copy_is_whole(part):
                raise RuntimeError("the copy just made cannot be read whole; it was thrown away")
            os.replace(part, to)
        except BaseException:
            with contextlib.suppress(OSError):
                os.remove(part)
            raise
        return to

    def restore(self, path):
        """Bring a copy back: the database becomes the copy (the service must be stopped)."""
        with self.lock():
            return self._restore(path)

    def restore_unfinished(self):
        """A restore began and did not end: the service may not start until a restore ends."""
        return os.path.exists(self.restore_mark)

    def _restore(self, path):
        """Returns the copy of the state it replaced (made first), or None when an earlier restore that was cut short made it."""
        if not os.path.exists(path):
            raise SystemExit(f"no such copy: {path}")
        if not copy_is_whole(path):
            raise SystemExit(f"{path} cannot be read whole: nothing was changed")
        self.check_identity()
        kept = None
        if not self.restore_unfinished():
            import datetime
            kept = self._backup(os.path.join(self.backups, "before-restore-" + datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%d-%H%M%S") + ".dump"))
        # The mark stays until the last step has ended, so a restore cut short (pg_restore commits before the steps
        # after it) never lets the service start on the copy as it was: run restore again.
        if not self.restore_unfinished():
            write_private(self.restore_mark, "a restore began and has not ended: run `run.py restore` again\n")
        # Every realm gets a new key first: a realm process from before the restore (one the copy never knew too)
        # can make no call afterwards, so each realm starts again with its caller's file read anew.
        self.new_realm_keys()
        subprocess.run([tool("pg_restore"), "-h", LOCAL_IPV4, "-p", str(self.db_port), "-U", ADMIN, "-d", DATABASE,
                        "--clean", "--if-exists", "--single-transaction", "--no-owner", "--role", SERVICE, path],
                       check=True, capture_output=True, text=True, env=self.env(), timeout=3600)
        # The copy brings back older realm processes, visit numbers, versions and sessions: every realm process of the
        # copy is retired too, no realm counts as up until its next hello, nobody is in a realm's world, no ticket
        # waits, every session ends (one logged out after the copy was made must not come back: every player logs in
        # again), and visit numbers go on from the clock. The copy's schema may be the first (no instances, no
        # visits; pg_restore leaves a table the copy does not have, such as realm_instances, as it was).
        self.psql("""
DO $$ BEGIN
  IF to_regclass('public.realm_instances') IS NOT NULL AND EXISTS (SELECT 1 FROM information_schema.columns
      WHERE table_name = 'realms' AND column_name = 'instance') THEN
    INSERT INTO realm_instances (realm, instance) SELECT id, instance FROM realms WHERE instance <> ''
      ON CONFLICT DO NOTHING;
  END IF;
  IF to_regclass('public.sessions') IS NOT NULL THEN
    DELETE FROM sessions;
  END IF;
  IF to_regclass('public.account_codes') IS NOT NULL THEN
    DELETE FROM account_codes;
  END IF;
  IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_name='realms' AND column_name='draining') THEN
    UPDATE realms SET draining=false;
  END IF;
  IF EXISTS (SELECT 1 FROM information_schema.columns WHERE table_name = 'realms' AND column_name = 'visits') THEN
    UPDATE realms SET instance = '', visits = greatest(visits, floor(extract(epoch from clock_timestamp()) * 1000)::bigint);
  END IF;
  IF to_regclass('public.realms') IS NOT NULL THEN
    UPDATE realms SET last_beat = to_timestamp(0);
  END IF;
  IF to_regclass('public.heroes') IS NOT NULL THEN
    UPDATE heroes SET online_realm = NULL, online_since = NULL WHERE online_realm IS NOT NULL;
    DELETE FROM tickets WHERE used IS NULL;
  END IF;
END $$;
""")
        # Which copy this database is now, said before anybody can write here again: a way back that was cut short at this
        # very moment (server/realms.py back) must not bring the same copy back over what was written since.
        said = os.path.join(self.path, "restored-from.json")
        with contextlib.suppress(FileNotFoundError):
            os.remove(said + ".new")                      # (one that was cut short here)
        write_private(said + ".new", json.dumps({"copy": os.path.realpath(path), "at": time.time()}))
        os.replace(said + ".new", said)
        os.remove(self.restore_mark)
        return kept
