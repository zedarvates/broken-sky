import unittest

from soak_budget import next_move_at


class PacingTest(unittest.TestCase):
    def test_normal(self):
        for i in range(20):
            sent = 100 + i / 80
            self.assertAlmostEqual(next_move_at(100, i, 20, sent, sent + .060), sent + .250)

    def test_no_burst_after_stall(self):
        for delay in (.18, .24, .33, .495, .51, 2.101):
            for i in range(20):
                due = next_move_at(100, i, 20, 100, 100 + delay)
                self.assertGreaterEqual(due - 100 - delay, .09999)
                self.assertLess(due - 100 - delay, .35001)

    def test_distinct_slots(self):
        self.assertEqual(len({next_move_at(100, i, 20, 100, 100.05) for i in range(20)}), 20)

    def test_invalid_clock(self):
        with self.assertRaises(ValueError):
            next_move_at(0, 0, 1, 2, 1)
