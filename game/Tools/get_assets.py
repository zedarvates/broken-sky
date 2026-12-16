"""Download the project's large files (art, sound, maps) and put them in place.

    python game/Tools/get_assets.py            everything that is missing
    python game/Tools/get_assets.py --check    only report what is missing

The repository keeps large files as Git LFS pointers. Their content comes from packs on a separate
file server, so a clone doesn't use up GitHub's LFS traffic. Each pack is a zip of LFS objects named by
their SHA-256. The script checks every file against that name, stores it where Git LFS expects it and
then asks Git LFS to fill the working tree. You can stop it and start it again at any time.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]
LIST = Path(__file__).resolve().parent / "assets.json"
CHUNK = 1 << 20


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, check=True, capture_output=True).stdout.decode("utf-8")


def digest(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(CHUNK), b""):
            h.update(block)
    return h.hexdigest()


def download(url, target, size, sha256):
    """Fetch url into target. A part that is already there is continued."""
    part = target.with_name(target.name + ".part")
    part.parent.mkdir(parents=True, exist_ok=True)
    for attempt in range(8):
        have = part.stat().st_size if part.exists() else 0
        if have > size:
            part.unlink()
            have = 0
        if have < size:
            request = urllib.request.Request(url, headers={"User-Agent": "broken-sky-get-assets"})
            if have:
                request.add_header("Range", f"bytes={have}-")
            try:
                with urllib.request.urlopen(request, timeout=60) as reply:
                    mode = "ab" if have and reply.status == 206 else "wb"
                    done = have if mode == "ab" else 0
                    with open(part, mode) as out:
                        for block in iter(lambda: reply.read(CHUNK), b""):
                            out.write(block)
                            done += len(block)
                            print(f"\r  {target.name}  {done / 1e6:8.0f} of {size / 1e6:.0f} MB", end="", flush=True)
                print()
            except (urllib.error.URLError, OSError) as error:
                print(f"\n  {error}. Trying again.")
                time.sleep(min(30, 2 ** attempt))
                continue
        if part.stat().st_size == size:
            if digest(part) == sha256:
                os.replace(part, target)
                return
            print("  The file arrived damaged. Starting it again.")
            part.unlink()
    raise SystemExit(f"Could not download {url}. Run the script again later.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="report what is missing and stop")
    parser.add_argument("--base", default=os.getenv("BROKEN_SKY_ASSETS"), help="another address or a local folder with the packs")
    args = parser.parse_args()
    data = json.loads(LIST.read_text(encoding="utf-8"))
    base = (args.base or data["base"]).rstrip("/") + "/"
    if not base.startswith("http"):
        base = Path(base).resolve().as_uri() + "/"

    try:
        pointers = git("lfs", "ls-files", "--long")
    except OSError:
        raise SystemExit("Cannot run Git. Check the Git installation and PATH.") from None
    except subprocess.CalledProcessError:
        try:
            git("lfs", "version")
        except (OSError, subprocess.CalledProcessError):
            raise SystemExit("Git LFS is missing. Install it from https://git-lfs.com and run 'git lfs install'.") from None
        raise SystemExit("Git LFS is installed but cannot list assets. Check 'git lfs ls-files --long' "
                         "and verify that this checkout includes the game content and Git objects.") from None
    wanted = {}
    for line in pointers.splitlines():
        oid, _, name = line.split(" ", 2)
        wanted.setdefault(oid, name)
    common = Path(git("rev-parse", "--git-common-dir").strip())
    store = (common if common.is_absolute() else ROOT / common) / "lfs"
    place = lambda oid: store / "objects" / oid[:2] / oid[2:4] / oid
    missing = {oid for oid in wanted if not place(oid).is_file()}
    files = [f for f in data["files"] if not (ROOT / f["path"]).is_file() or (ROOT / f["path"]).stat().st_size != f["size"]]
    print(f"{len(wanted)} large files in this version, {len(missing)} to download.")
    for f in files:
        print(f"{f['path']} is missing ({f['size'] / 1e6:.0f} MB).")
    if args.check:
        return int(bool(missing or files))

    packs = [p for p in data["packs"] if missing & set(p["objects"])]
    need = sum(p["size"] for p in packs) * 2 + sum(f["size"] for f in files) + 2 * 10 ** 9
    if shutil.disk_usage(ROOT).free < need:
        raise SystemExit(f"Please free some disk space first. About {need / 1e9:.0f} GB are needed.")
    for i, pack in enumerate(packs, 1):
        print(f"Pack {i} of {len(packs)}")
        target = store / "packs" / pack["name"]
        if not target.is_file():
            download(base + pack["name"], target, pack["size"], pack["sha256"])
        with zipfile.ZipFile(target) as z:
            for oid in pack["objects"]:
                path = place(oid)
                if path.is_file():
                    continue
                path.parent.mkdir(parents=True, exist_ok=True)
                temporary = path.with_name(oid + ".tmp")
                with z.open(oid) as source, open(temporary, "wb") as out:
                    shutil.copyfileobj(source, out, CHUNK)
                if digest(temporary) != oid:
                    temporary.unlink()
                    raise SystemExit(f"A file in {pack['name']} is damaged. Delete {target} and run the script again.")
                os.replace(temporary, path)
        target.unlink()

    for f in files:
        print(f["path"])
        download(base + f["name"], ROOT / f["path"], f["size"], f["sha256"])

    print("Putting the files in place. This can take a few minutes.")
    subprocess.run(["git", "lfs", "checkout"], cwd=ROOT, check=True)
    left = [oid for oid in wanted if not place(oid).is_file()]
    if left:
        print(f"{len(left)} files are newer than the packs. Fetching them from GitHub.")
        subprocess.run(["git", "-c", "lfs.fetchexclude=", "lfs", "pull"], cwd=ROOT, check=True)
    print("Done. Next: python game/Tools/setup.py")
    return 0


if __name__ == "__main__":
    sys.exit(main())
