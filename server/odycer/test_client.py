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

    def test_wrong_map_prevents_login(self):
        with patch("sys.argv", self.args + ["--zone"]), patch.object(client, "compatible_zone", return_value=False), \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            client.main()
        self.api.assert_not_called()
        self.start.assert_not_called()

    def test_west_field_requires_zone_before_login(self):
        with patch("sys.argv", self.args + ["--west-field"]), contextlib.redirect_stderr(io.StringIO()), \
                self.assertRaises(SystemExit):
            client.main()
        self.api.assert_not_called()

    def test_west_field_does_not_require_quest(self):
        self.api.side_effect = [{"session": "opaque-handle"},
                                {"heroes": [{"name": "Lunoria", "id": "42"}]}, {}]
        with patch("sys.argv", self.args + ["--zone", "--west-field"]), \
                patch.object(client, "compatible_zone", return_value=True), \
                patch.object(client, "launch_zone", return_value=0) as launch:
            self.assertEqual(client.main(), 0)
        command = launch.call_args.args[0]
        self.assertIn("-BSOdycerWestField", command)
        self.assertNotIn("-BSOdycerShop", command)
        self.assertNotIn("-BSOdycerWelcome", command)

    def test_hewnwood_uses_a_dedicated_profile(self):
        self.api.side_effect = [{"session": "opaque-handle"},
                                {"heroes": [{"name": "Lunoria", "id": "42"}]}, {}]
        with patch("sys.argv", self.args + ["--zone", "--hewnwood"]), \
                patch.object(client, "compatible_zone", return_value=True), \
                patch.object(client, "launch_zone", return_value=0) as launch:
            self.assertEqual(client.main(), 0)
        command = launch.call_args.args[0]
        self.assertIn("-BSOdycerHewnwood", command)
        self.assertNotIn("-BSOdycerWestField", command)

    def test_invalid_hewnwood_combinations_before_login(self):
        for flags in ([], ["--zone", "--west-field"], ["--zone", "--shop"]):
            with self.subTest(flags=flags), patch("sys.argv", self.args + ["--hewnwood"] + flags), \
                    contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                client.main()
        self.api.assert_not_called()

    def test_shop_requires_west_field(self):
        with patch("sys.argv", self.args + ["--zone", "--shop"]), contextlib.redirect_stderr(io.StringIO()), \
                self.assertRaises(SystemExit):
            client.main()
        self.api.assert_not_called()

    def test_launch_market_without_quest(self):
        self.api.side_effect = [{"session": "opaque-handle"},
                                {"heroes": [{"name": "Lunoria", "id": "42"}]}, {}]
        with patch("sys.argv", self.args + ["--zone", "--west-field", "--shop"]), \
                patch.object(client, "compatible_zone", return_value=True), \
                patch.object(client, "launch_zone", return_value=0) as launch:
            self.assertEqual(client.main(), 0)
        self.assertIn("-BSOdycerShop", launch.call_args.args[0])

    def test_local_map_digest(self):
        with tempfile.TemporaryDirectory() as root:
            project = Path(root) / "BrokenSky.uproject"
            level = project.parent / "Content/BrokenSky/Maps/L_Zone.umap"
            self.assertFalse(client.compatible_zone(project))
            level.parent.mkdir(parents=True)
            level.write_bytes(b"fixture")
            self.assertFalse(client.compatible_zone(project))
            with patch.object(client, "ZONE_MAP_SHA256", client.hashlib.sha256(b"fixture").hexdigest()):
                self.assertTrue(client.compatible_zone(project))

    @patch.object(client, "compatible_zone", return_value=True)
    def test_zone_launch_and_loading_lease(self, check):
        self.addCleanup(check.assert_called_once)
        self.api.side_effect = [{"session": "opaque-handle"}, {"heroes": [{"name": "Lunoria", "id": "42"}]},
                                {"heroes": []}, OSError("selected"), {}]
        with patch("sys.argv", self.args + ["--zone", "--welcome"]), patch("subprocess.Popen") as start:
            game = start.return_value.__enter__.return_value
            game.wait.side_effect = [client.subprocess.TimeoutExpired("ue", 15),
                                     client.subprocess.TimeoutExpired("ue", 15), 0]
            self.assertEqual(client.main(), 0)
        command = start.call_args.args[0]
        self.assertIn("/Game/BrokenSky/Maps/L_Zone?game=/Script/BrokenSky.BSOdycerMode", command)
        self.assertIn("-BSOdycerWelcome", command)
        self.assertNotIn("-BSOdycerWestField", command)
        self.assertNotIn("opaque-handle", str(command))
        self.assertEqual([x.args[0] for x in self.api.call_args_list],
                         ["login", "heroes", "heroes", "heroes", "logout"])
        self.start.assert_not_called()
