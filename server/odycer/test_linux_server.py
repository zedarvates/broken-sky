import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from . import linux_server as tool


class LinuxServerTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "game project"
        self.engine = Path(temp.name) / "engine"
        self.output = Path(temp.name) / "new archive"
        self.args = ["package", "--engine", str(self.engine), "--output", str(self.output)]

    def invoke(self, *args):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = tool.main(args)
        report = json.loads(out.getvalue())
        self.assertFalse(report["deployment_verified"])
        return code, report

    @patch.object(tool.subprocess, "run")
    @patch.object(tool, "check_inputs", return_value=[])
    def test_preview_has_no_side_effects(self, check, run):
        code, report = self.invoke(*self.args)
        self.assertEqual(code, 0)
        for arg in ("-server", "-noclient", "-target=BrokenSkyServer", "-serverplatform=Linux",
                    "-serverconfig=Shipping", "-map=/Game/BrokenSky/Maps/L_Zone"):
            self.assertIn(arg, report["argv"])
        run.assert_not_called()
        self.assertFalse(self.output.exists())

    @patch.object(tool.subprocess, "run")
    @patch.object(tool, "check_inputs", return_value=["missing map"])
    def test_failure_blocks_execution(self, check, run):
        self.assertEqual(self.invoke(*self.args, "--execute")[0], 1)
        run.assert_not_called()
        self.assertFalse(self.output.exists())

    @patch.object(tool.subprocess, "run")
    @patch.object(tool, "check_inputs", return_value=[])
    def test_explicit_build_preserves_uat_exit_status(self, check, run):
        run.return_value.returncode = 9
        code, report = self.invoke(*self.args, "--execute")
        self.assertEqual(code, 9)
        run.assert_called_once_with(report["argv"], cwd=self.engine.resolve())
        self.assertTrue(self.output.is_dir())

    def put(self, path, data=b"x"):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    @patch.object(tool.shutil, "which", return_value="/usr/bin/bash")
    @patch.object(tool.platform, "machine", return_value="x86_64")
    @patch.object(tool.platform, "system", return_value="Linux")
    @patch.object(tool.subprocess, "check_output")
    def test_source_map_sparse_and_lfs_checks(self, git, system, machine, which):
        for f in ("Build/BatchFiles/RunUAT.sh", "Binaries/Linux/UnrealEditor-Cmd"):
            self.put(self.engine / "Engine" / f)
        self.put(self.engine / "Engine/Build/Build.version", b'{"MajorVersion":5,"MinorVersion":9}')
        self.put(self.root / "game/BrokenSky.uproject", b'{"EngineAssociation":"5.9"}')
        self.put(self.root / "game/Source/BrokenSkyServer.Target.cs")
        name = "game/Content/BrokenSky/Maps/L_Zone.umap"
        zone = self.put(self.root / name)
        row = dict(path=name, size=1, sha256=hashlib.sha256(b"x").hexdigest())
        self.put(self.root / "game/Tools/assets.json", json.dumps({"files": [row]}).encode())
        asset = self.put(self.root / "game/test.uasset")
        git.side_effect = [b"H game/test.uasset\0", b"game/test.uasset\n"]
        self.assertEqual(tool.check_inputs(self.root, self.engine, self.output), [])
        self.put(self.engine / "Engine/Build/InstalledBuild.txt")
        zone.write_bytes(b"y")
        asset.write_bytes(b"version https://git-lfs.github.com/spec/v1")
        git.side_effect = [b"S game/other\0", b"game/test.uasset\n"]
        errors = tool.check_inputs(self.root, self.engine, self.root / "archive")
        for fragment in ("installed engine", "checksum", "Sparse checkout", "pointers", "outside"):
            self.assertTrue(any(fragment in error for error in errors), errors)
        git.side_effect = subprocess.CalledProcessError(1, ["git"])
        self.assertIn("Cannot list game assets", tool.check_inputs(self.root, self.engine, self.output)[-1])

    @patch.dict(os.environ, {"BS_ODYCER_HOST": "private.invalid", "BS_ODYCER_PORT": "invalid"})
    def test_host_does_not_connect_or_print_environment(self):
        with patch("socket.create_connection") as connect:
            code, report = self.invoke("host", "--launcher", str(self.root / "absent"))
        connect.assert_not_called()
        self.assertEqual(code, 1)
        self.assertNotIn("private.invalid", json.dumps(report))
        self.assertIn("BS_ODYCER_PORT", str(report))
        self.assertIn("launcher", str(report))

    @patch.dict(os.environ, {"BS_ODYCER_HOST": "localhost", "BS_ODYCER_PORT": "9001",
                             "BS_ODYCER_ISSUER": "test", "BS_ODYCER_CA": "", "BS_ODYCER_GAME_PORT": "0"})
    def test_host_with_staged_files(self):
        pg = self.root / "pg"
        for name in ("postgres", "pg_ctl", "psql", "initdb", "pg_dump", "pg_restore"):
            self.put(pg / name).chmod(0o755)
        launcher = self.put(self.root / "server.sh")
        launcher.chmod(0o755)
        for name in ("server/accounts/run.py", "server/accounts/requirements.txt",
                     "game/Content/BrokenSky/Data/classes.json", "game/Content/BrokenSky/Data/races.json"):
            self.put(self.root / name)
        with patch.object(tool, "PG", pg), patch.object(os, "geteuid", create=True, return_value=1000), \
                patch.object(tool.platform, "system", return_value="Linux"), \
                patch.object(tool.platform, "machine", return_value="x86_64"), \
                patch.object(tool.shutil, "which", return_value="/usr/bin/git"), \
                patch.object(tool.importlib.util, "find_spec", return_value=True):
            self.assertEqual(tool.inspect_host(self.root, launcher), [])
            (pg / "pg_restore").unlink()
            self.assertIn("pg_restore", str(tool.inspect_host(self.root, launcher)))
