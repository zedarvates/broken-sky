import unittest

from .zone import MAP, validate


class ZoneTests(unittest.TestCase):
    def setUp(self):
        self.anchors = [[-153125, 56750], [-152825, 56750]]
        self.grid = dict(map=MAP, version=1, step=50, sha256="a"*64, anchors=self.anchors,
                         width=7, height=2, low=[0, 0],
                         floors=[920, 930, 940, 950, 960, 970, 980] + [None]*7,
                         edges=[0, 1, 1, 1, 1, 1, 1] + [0]*7)

    def route(self):
        return validate(self.grid, self.anchors, "a"*64)

    def test_transform(self):
        self.assertEqual(self.route(), [(0, 0, 0), (.5, .1, 0), (1, .2, 0)])

    def test_disconnect(self):
        self.grid["edges"][1] = 0
        with self.assertRaisesRegex(ValueError, "No supported"):
            self.route()

    def test_detour_preserves_origin_height_and_return_path(self):
        route = validate(self.grid, self.anchors, "a"*64, via=[-152825, 56750])
        self.assertEqual([x for x, _, _ in route], [0, .5, 1, 1.5, 2, 2.5])
        self.anchors[1] = [-153125, 56750]
        route = validate(self.grid, self.anchors, "a"*64, via=[-152825, 56750])
        self.assertEqual(route[-2:], [(2.5, .5, 0), (2, .4, 0)])

    def test_unreachable_waypoint_fails_even_when_destination_reachable(self):
        self.grid["edges"][4] = 0
        self.assertTrue(self.route())
        for via in ([-152825, 56750], [-152725, 56750], [float("nan"), 56750]):
            with self.assertRaises(ValueError):
                validate(self.grid, self.anchors, "a"*64, via=via)

    def test_negative_coordinates_and_reverse_edges(self):
        self.grid["low"] = [-6, -1]
        self.grid["floors"].reverse()
        self.grid["edges"] = [0]*8 + [1]*6
        self.anchors[1] = [-153425, 56700]
        self.assertEqual(self.route()[-1], (-1.5, .3, 0))

    def test_bad_grid(self):
        for key, value in [("map", ""), ("version", True), ("step", 100), ("width", 8),
                           ("low", [1, 1]), ("anchors", []), ("sha256", "0"*64),
                           ("floors", [0]*14), ("edges", [0]*13)]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate(dict(self.grid, **{key: value}), self.anchors, "a"*64)

    def test_invalid_edges_and_heights(self):
        for key, index, value in [("edges", 0, 1), ("edges", 7, 2), ("edges", 1, 4),
                                  ("edges", 1, True), ("floors", 2, 1000),
                                  ("floors", 1, None), ("floors", 1, float("nan"))]:
            with self.subTest(key=key, index=index, value=value), self.assertRaises(ValueError):
                doc = {**self.grid, key: self.grid[key].copy()}
                doc[key][index] = value
                validate(doc, self.anchors, "a"*64)
