"""F1 guild limits are checked in the account transaction, before insertion."""
from contextlib import nullcontext
import unittest
from unittest.mock import Mock

from accounts.service import App, Refused


class GuildRules(unittest.TestCase):
    def join(self, count, **changes):
        body = {"guild": 9, "hero": 8, "realm": "test", **changes}
        app = Mock()
        db = self.db = Mock()
        app._guild_connection.return_value = nullcontext(db)
        db.execute.return_value.fetchone.side_effect = [("Group",), ("test",), None, (count,)]
        app._guild_payload.return_value = "updated"
        return App.realm_guild_join(app, body, "local")

    def test_capacity(self):
        self.assertEqual(self.join(3, member_limit=4), {"guild": "updated"})
        self.assertIn("FOR UPDATE", self.db.execute.call_args_list[0].args[0])
        for count, options in [(4, {"member_limit": 4}), (50, {})]:
            with self.assertRaises(Refused):
                self.join(count, **options)
            self.assertEqual(self.db.execute.call_count, 4)

    def test_bad_limit(self):
        for limit in [True, -1, 0, 51, 1.5, "12", None]:
            with self.assertRaises(Refused):
                self.join(0, member_limit=limit)
            self.db.execute.assert_not_called()
