"""astrobot_probe.gpu_time reads the renderer's GPU op captures and sums them per pass class.

Run: uv run --frozen python -m unittest tests.test_gpu_time
"""

from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

from astrobot_probe import gpu_time

HEADER = ("seq,cb,tick,kind,category,site,scope,caller,delta_ns,cb_offset_ns,pipeline,shaders,vertex_count,"
          "index_count,instance_count,draw_count,groups_x,groups_y,groups_z,bytes,texels,regions,src_stages,"
          "dst_stages,mem_barriers,buf_barriers,img_barriers,layout_transitions,rt_pass,rt_width,rt_height,"
          "rt_layers,rt_view_mask,rt_colors,rt_color0_format,rt_depth_format,rt_clear_mask")
GBUFFER = "1920,1080,1,0x0,5,R8G8B8A8Srgb,D32SfloatS8Uint,0x0"
SHADOW = "2048,2048,1,0x0,0,,D32Sfloat,0x0"


def row(kind: str, category: str, site: str, delta: str, shaders: str = "", indices: str = "", instances: str = "",
        rt_pass: str = "", target: str = ",,,,,,,") -> str:
    return (f"0,0,1,{kind},{category},{site},{site},exe+0x1,{delta},0,0x1,{shaders},,{indices},{instances},,,,,,,,,,,,,,"
            f"{rt_pass},{target}")


# A pass-stamp frame: compute segment, G-buffer pass (two draws, timed by its end), shadow pass.
PASS_ROWS = [
    "0,0,1,cb_begin,cb,,,,,0" + "," * 27,
    row("dispatch", "dispatch", "dispatch", "", "cs:0x1"),
    row("segment", "segment", "segment.compute", "1500000"),
    row("begin_rendering", "render_pass", "draw.execute", "", rt_pass="0", target=GBUFFER),
    row("draw_indexed", "draw", "draw.execute", "", "vs:0xa|ps:0xb", "300", "2", "0", GBUFFER),
    row("draw_indexed", "draw", "draw.execute", "", "vs:0xa|ps:0xb", "300", "1", "0", GBUFFER),
    row("end_rendering", "render_pass", "draw.execute", "9000000", rt_pass="0", target=GBUFFER),
    row("begin_rendering", "render_pass", "draw.execute", "", rt_pass="1", target=SHADOW),
    row("end_rendering", "render_pass", "draw.execute", "2000000", rt_pass="1", target=SHADOW),
]
SUMMARY = ("capture,flip,section,key,count,gpu_ns,share_pct,extra\n"
           "1,42,totals,pass_stamps,1,,,\n1,42,totals,cb_span_gpu_ns,12600000,,,\n"
           "1,42,totals,cb_gap_gpu_ns,400000,,,\n1,42,totals,command_buffers,1,,,\n")


class GpuTime(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.folder = Path(self.dir.name)
        (self.folder / "gpuops-42.csv").write_text("\n".join([HEADER, *PASS_ROWS]) + "\n")
        (self.folder / "gpuops-summary.csv").write_text(SUMMARY)

    def tearDown(self):
        self.dir.cleanup()

    def frame(self) -> dict:
        totals = gpu_time.capture_totals(self.folder / "gpuops-summary.csv")
        return gpu_time.read_capture(self.folder / "gpuops-42.csv", totals[42])

    def test_capture_passes_and_outside_work(self):
        frame = self.frame()
        self.assertTrue(frame["pass_stamps"])
        self.assertEqual((frame["busy_ns"], frame["gap_ns"]), (12600000, 400000))
        self.assertEqual([p["ns"] for p in frame["passes"]], [9000000, 2000000])
        self.assertEqual(frame["passes"][0]["pipelines"], {"vs:0xa|ps:0xb": [2, 0, 900]})
        self.assertEqual(frame["outside"], {"compute": 1500000})

    def test_classes(self):
        self.assertEqual(dict(gpu_time.frame_classes(self.frame())),
                         {"G-buffer": 9000000, "shadow 2048": 2000000, "outside passes: compute": 1500000})

    def test_window_gives_its_clock(self):
        window = {"seconds": 10.0, "frames": 300.0}
        lines = gpu_time.window_report("garden", window, [self.frame()], [2025.0, 2343.0, 2343.0])
        self.assertIn("at 2343 MHz (2025 to 2343)", lines[1])
        self.assertIn("an unknown clock", gpu_time.window_report("garden", window, [self.frame()], [])[1])

    def test_report_of_a_batch(self):
        batch = self.folder / "b"
        batch.mkdir()
        for run in (1, 2):
            data = {"window": {"seconds": 10.0, "frames": 300.0}, "captures": [self.frame()]}
            (batch / f"b-arm-{run}-gpu.json").write_text(json.dumps(data))
        text = gpu_time.report(batch)
        self.assertIn("## arm: 2 frames with pass stamps from 2 runs", text)
        self.assertIn("| G-buffer | 9.00 | 9.00 | 9.00 | 71.4% | 27.0% | 0% |", text)


if __name__ == "__main__":
    unittest.main()
