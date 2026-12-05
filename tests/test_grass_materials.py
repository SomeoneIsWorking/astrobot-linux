"""tools/grass_materials.py turns the gdb records into one row per material.

Run: uv run --frozen python -m unittest tests.test_grass_materials
"""

from __future__ import annotations

import importlib.util
import struct
import unittest
from pathlib import Path

from astrobot_probe import grass_density

SPEC = importlib.util.spec_from_file_location(
    "grass_materials", Path(__file__).resolve().parent.parent / "tools" / "grass_materials.py")
grass_materials = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(grass_materials)


def record(bucket: str, model: int, name: str, material: int, extent: float) -> dict:
    return {"bucket": grass_density.bucket_hash(bucket), "model": model, "binding": 1, "id": material,
            "name": name, "bounds": struct.pack("<8f", 0, 0, 0, 0.5, extent, extent / 2, 0, 0.5).hex()}


class GrassMaterials(unittest.TestCase):
    def test_one_row_per_material_largest_first(self):
        canopy = grass_density.exempt_ids()[0]
        records = [record("OpaqueGrass", 7, "AA_AA_JsA_Grass1", canopy, 4.74)] * 13 + [
            record("OpaqueGrass", 1, "grass_alpha", 0xA, 0.5), record("GrassZPrepass", 1, "grass_alpha", 0xA, 0.5),
            record("OpaqueGrass", 2, "grass_alpha", 0xA, 0.59)]
        self.assertEqual(grass_materials.table(records), [
            "material | id | passes | objects | parts | max half-extent (m) | kept as canopy",
            f"AA_AA_JsA_Grass1 | 0x{canopy:016x} | OpaqueGrass | 1 | 13 | 4.74 | yes",
            "grass_alpha | 0x000000000000000a | GrassZPrepass, OpaqueGrass | 2 | 3 | 0.59 | "])


if __name__ == "__main__":
    unittest.main()
