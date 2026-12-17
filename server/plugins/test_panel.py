"""Invoke Tk buttons without showing dialogs or touching a live instance."""
import json
from pathlib import Path
import tempfile
import tkinter as tk
import unittest
from unittest.mock import patch

import panel


class PanelTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.path = self.folder / "instance #1.sqlite"
        self.package = Path(__file__).with_name("compact.json")
        self.data = json.loads(self.package.read_text(encoding="utf-8"))
        self.key = self.data["id"]
        root = tk.Tk()
        root.withdraw()
        self.addCleanup(root.destroy)
        self.errors = self.enterContext(patch.object(panel.messagebox, "showerror"))
        self.confirm = self.enterContext(patch.object(panel.messagebox, "askokcancel", return_value=True))
        self.select = self.enterContext(patch.object(panel.filedialog, "askopenfilename",
                                                    return_value=str(self.package)))
        self.view = panel.Panel(root)
        self.assertEqual(self.view.install["state"], "disabled")
        self.view.open(self.path, create=True)
        self.view.install.invoke()
        self.assertIn(self.key, self.view.rows)

    def choose(self, **changes):
        path = self.folder / "new.json"
        path.write_text(json.dumps(self.data | changes), encoding="utf-8")
        self.select.return_value = str(path)

    def test_lifecycle_and_confirmation(self):
        actions = self.view.actions
        self.assertFalse(self.view.rows[self.key][0])
        self.assertEqual(actions["rollback"]["state"], "disabled")
        actions["enable"].invoke()
        self.assertTrue(panel.transact(self.path)[self.key][0])
        self.assertEqual(actions["enable"]["text"], "Disable")
        self.choose(version="1.1.0", settings={"max_quests": 2, "gap": 1})
        actions["update"].invoke()
        self.assertIn("1.0.0", actions["rollback"]["text"])
        self.assertEqual(panel.transact(self.path)[self.key][1]["version"], "1.1.0")
        actions["rollback"].invoke()
        self.assertEqual(panel.transact(self.path)[self.key], (True, self.data, None))
        actions["enable"].invoke()
        self.assertFalse(panel.transact(self.path)[self.key][0])
        self.confirm.return_value = False
        actions["uninstall"].invoke()
        self.assertIn(self.key, panel.transact(self.path))
        self.confirm.return_value = True
        actions["uninstall"].invoke()
        self.assertEqual(panel.transact(self.path), {})
        self.assertEqual(actions["enable"]["state"], "disabled")
        self.errors.assert_not_called()

    def test_conflict_and_wrong_update(self):
        self.view.actions["enable"].invoke()
        self.choose(id="another")
        self.view.install.invoke()
        self.assertEqual(self.view.key(), "another")
        self.view.actions["enable"].invoke()
        self.assertIn("disable compact-tracker", self.errors.call_args.args[1])
        self.choose(version="1.2.0")
        self.view.actions["update"].invoke()
        self.assertIn("selected plugin", self.errors.call_args.args[1])
        rows = panel.transact(self.path)
        self.assertEqual(rows[self.key], (True, self.data, None))
        self.assertFalse(rows["another"][0])

    def test_concurrent_update_requires_refresh(self):
        panel.transact(self.path, "update", package=self.data | {"version": "2.0.0"}, key=self.key)
        self.view.actions["uninstall"].invoke()
        self.assertIn("Refresh", self.errors.call_args.args[1])
        self.view.refresh.invoke()
        self.assertEqual(self.view.rows[self.key][1]["version"], "2.0.0")

    def test_open_create_and_missing_file(self):
        other = self.folder / "other.sqlite"
        self.view.open(other, create=True)
        self.assertEqual(self.view.rows, {})
        self.view.open(self.path, create=True)
        self.errors.assert_called_once()
        self.assertEqual(self.view.path, other)
        self.view.open(self.path)
        self.assertIn(self.key, self.view.rows)
        self.path.unlink()
        self.view.actions["enable"].invoke()
        self.assertFalse(self.path.exists())
        self.assertEqual(self.errors.call_count, 2)

    def test_bad_manifest_or_cancel_does_not_change_registry(self):
        before = self.view.rows
        self.select.return_value = ""
        self.view.actions["update"].invoke()
        self.errors.assert_not_called()
        self.choose(api=">=2.0.0 <3.0.0", version="2.1.0")
        self.view.actions["update"].invoke()
        self.assertIn("incompatible", self.errors.call_args.args[1])
        self.assertEqual(panel.transact(self.path), before)
