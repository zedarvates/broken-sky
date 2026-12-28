import unittest
from unittest.mock import patch

from .hewnwood import directions, walk_pair
from .zone import MAP, validate


class HewnwoodTests(unittest.TestCase):
    def setUp(self):
        self.anchors = [[-153125, 56750], [-152875, 56750]]
        self.grid = dict(map=MAP, version=2, step=50, sha256="a"*64, anchors=self.anchors,
                         width=6, height=2, low=[0, -1],
                         floors=[None]*5+[910]+[920]*6,
                         edges=[0]*7+[1]*4+[3])

    def path(self):
        return directions(self.grid, self.anchors, "a"*64, [-152878, 56698])

    def test_arrives_on_rounded_cell(self):
        self.assertEqual(self.path(), "EEEEEN")

    def test_supported_but_isolated(self):
        self.grid["edges"][-1] = 1
        with self.assertRaisesRegex(ValueError, "No supported"):
            self.path()

    def test_unknown_terrain_cannot_be_crossed(self):
        self.grid["edges"][1] = 1
        with self.assertRaisesRegex(ValueError, "Edge"):
            self.path()

    def test_profile_separation(self):
        with self.assertRaises(ValueError):
            validate(self.grid, self.anchors, "a"*64)
        self.grid["version"] = 1
        with self.assertRaises(ValueError):
            self.path()

    def test_oversized(self):
        self.grid["width"] = 1750001
        with self.assertRaisesRegex(ValueError, "Invalid grid"):
            self.path()

    def test_refuse_eastern_handoff_before_probing(self):
        self.grid["width"] = 2002
        with self.assertRaisesRegex(ValueError, "shard boundary"):
            self.path()

    @patch("server.odycer.hewnwood.time.sleep")
    def test_pair_needs_both_peer_positions(self, _sleep):
        initial = [dict(actor=str(n), position=[0, 0, 0]) for n in range(2)]
        pos = [0., 0.]

        def send(n, dx, dz):
            pos[n] += dx/2
            peer = dict(actor=str(1-n), position=[pos[1-n], pos[1-n]/5, 0])
            return dict(actor=str(n), position=[pos[n], pos[n]/5, 0],
                        peers=[peer], blocked=False)

        self.grid["floors"][6:] = [920, 930, 940, 950, 960, 970]
        samples = []
        walk_pair(self.grid, "EEE", initial, send, samples.append)
        self.assertEqual(samples[-1]["positions"], [[1.5, .3, 0], [1., .2, 0]])
        self.assertEqual([s["step"] for s in samples], [0, 3])
        pos[:] = [0., 0.]

        def one_way(n, dx, dz):
            view = send(n, dx, dz)
            if n and pos[0]:
                view["peers"] = []
            return view

        with self.assertRaisesRegex(RuntimeError, "reciprocal"):
            walk_pair(self.grid, "EEE", initial, one_way, samples.append)
