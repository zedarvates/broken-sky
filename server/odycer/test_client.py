import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from . import client


class ClientTests(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        exe = Path(root.name) / "Engine/Binaries/Win64/UnrealEditor.exe"
        exe.parent.mkdir(parents=True)
        exe.touch()
        self.args = ["client", "--engine", root.name, "--hero", "Lunoria"]
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        stack.enter_context(patch("builtins.input", return_value="user"))
        stack.enter_context(patch("getpass.getpass", return_value="dummy-password"))
        self.start = stack.enter_context(patch("subprocess.call", return_value=0))
        self.api = stack.enter_context(patch.object(client.LocalAccount, "call"))

    def test_selected_identity_outside_arguments(self):
        self.api.side_effect = [{"session": "opaque-handle"},
                                {"heroes": [{"name": "Lunoria", "id": "9007199254740993"}]}, {}]
        with patch("sys.argv", self.args):
            client.main()
        command = str(self.start.call_args.args[0])
        self.assertIn("BSOdycerMode", command)
        self.assertNotIn("opaque-handle", command)
        self.assertNotIn("dummy-password", command)
        self.assertEqual(self.start.call_args.kwargs["env"]["BS_UO_TEST_HERO"], "9007199254740993")
        self.api.assert_called_with("logout")

    def test_no_implicit_creation_or_legacy_fallback(self):
        self.api.side_effect = [{"session": "test"}, {"heroes": []}, {}]
        with patch("sys.argv", self.args), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            client.main()
        self.start.assert_not_called()
        self.assertEqual([x.args[0] for x in self.api.call_args_list], ["login", "heroes", "logout"])

    def test_explicit_creation(self):
        self.api.side_effect = [{"session": "test"}, {"heroes": []}, {"id": "42"}, {}]
        with patch("sys.argv", self.args + ["--create"]):
            self.assertEqual(client.main(), 0)
        self.assertEqual(self.api.call_args_list[2].kwargs, {"name": "Lunoria"})
        self.assertEqual(self.start.call_args.kwargs["env"]["BS_UO_TEST_HERO"], "42")
