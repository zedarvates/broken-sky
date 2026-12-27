import unittest

from .market_probe import check_delta, exercise, snapshot


class MarketProbeTests(unittest.TestCase):
    def setUp(self):
        self.item = dict(id="14", quantity=1, name="Cider", equipped=False)
        self.old = dict(id="9", quantity=2, name="Loaf", equipped=False)
        self.before = dict(silver="5", items=[self.old])
        self.after = dict(silver="3", items=[self.item, self.old])

    def test_purchase_then_sale(self):
        self.assertEqual(check_delta(self.before, self.after, 2, "Cider", 1), "14")
        self.assertEqual(check_delta(self.after, dict(self.before, silver="4"), -1, "Cider", -1), "14")

    def test_wrong_debit_loss_and_duplication(self):
        for changed in (dict(self.after, silver="1"), dict(self.after, items=[self.item]),
                        dict(self.after, items=[self.item, self.item, self.old]),
                        dict(self.after, items=[dict(self.item, quantity=2), self.old]),
                        dict(self.after, items=[self.item, dict(self.old, quantity=1)])):
            with self.subTest(changed=changed), self.assertRaises(AssertionError):
                check_delta(self.before, changed, 2, "Cider", 1)

    def test_empty_and_reordered_inventory(self):
        self.assertEqual(snapshot(dict(silver="0", items=[])), (0, {}))
        self.assertEqual(snapshot(self.after), snapshot(dict(self.after, items=[self.old, self.item])))

    def test_duplicate_sessions_never_send_intents(self):
        with self.assertRaises(ValueError):
            exercise(None, ["A", "A"])
