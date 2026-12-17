import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from . import zone
from .zone import MAP, market_route, validate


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

    def test_market_uses_south_approach_and_original_floor(self):
        doc = dict(self.grid, height=4, floors=self.grid["floors"][:7]+[1000]*21,
                   edges=self.grid["edges"][:7]+[2]*21)
        route = self.route()
        self.assertEqual(market_route(doc, route, self.anchors[1])[-3:],
                         [(3, .8, .5), (3, .8, 1), (3, .8, 1.5)])
        doc["edges"][13] = 0
        with self.assertRaisesRegex(ValueError, "Blocked market"):
            market_route(doc, route, self.anchors[1])

    def test_market_probe_export_pauses_only_at_turn_in(self):
        x, z = self.anchors[0]
        # A six-metre path along the first row and a three-edge market aisle.
        width = 13
        doc = dict(self.grid, width=width, height=4, anchors=[[x, z], [x+600, z]],
                   sha256=hashlib.sha256(b"map").hexdigest(),
                   floors=[920]*width + ([None]*12+[920])*3,
                   edges=[0]+[1]*12 + ([0]*12+[2])*3)
        catalog = dict(npc_spots=dict(npc_hegga=dict(cm=[x, z]), npc_maera=dict(cm=[x+600, z]),
                                       npc_alder=dict(cm=[x+600, z])),
                       creatures=dict(cr_driftstone=dict(spawns=[
                           dict(place="pl_west_field", cm=[x+250, z])])))
        with tempfile.TemporaryDirectory() as root:
            root = Path(root)
            (root/"Maps").mkdir()
            (root/"Maps/L_Zone.umap").write_bytes(b"map")
            grid = root/"grid.json"
            grid.write_text(json.dumps(doc))
            steps = root/"market.txt"
            with patch.object(zone, "DATA", root/"Data"), patch.object(zone, "read_catalog", return_value=catalog):
                with self.assertRaises(ValueError):
                    zone.audit(grid, steps, shop=True)
                result = zone.audit(grid, steps, west_field=True, shop=True)
                self.assertEqual(steps.read_text(), "EEEEEEEE|EEEESSS")
                self.assertEqual(result["steps"], 15)
                with self.assertRaises(FileExistsError):
                    zone.audit(grid, steps, west_field=True)
                plain = root/"ordinary.txt"
                zone.audit(grid, plain, west_field=True)
                self.assertEqual(plain.read_text(), "EEEEEEEE")

    def test_invalid_market_point(self):
        for point in (self.anchors[1], [float("nan"), 0], [1, 1]):
            with self.assertRaises(ValueError):
                market_route(self.grid, self.route(), point)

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
