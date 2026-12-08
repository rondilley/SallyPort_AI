#!/usr/bin/env python3
"""test_tools.py - unit tests of tools/check_hygiene.py (TC-22),
tools/check_link_lines.py (OPR-05, OPR-06), the chart parser of
tools/hrm_dma_charts.py (HRM 4.14 DMA charts), and the compare and source-edit
functions of tools/altirra_compare.py and tools/altirra_build.py, and the
input generator of tools/missed_code_check.py. Each check
must fail on a bad case and pass on a good case. The bad cases are synthetic bytes, not real images.
"""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "tools"))

import check_hygiene  # noqa: E402
import check_link_lines  # noqa: E402
import hrm_dma_charts  # noqa: E402
import altirra_build  # noqa: E402
import altirra_compare  # noqa: E402
import missed_code_check  # noqa: E402


def write(root, rel, data):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    return rel


class HygieneTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def reasons(self, files):
        return [r for _f, r in check_hygiene.check(self.root, files)]

    def test_clean_files_pass(self):
        f1 = write(self.root, "docs/a.md", b"# heading\nplain text\n")
        f2 = write(self.root, "core/x.c", b"int x;\n" * 2000)
        self.assertEqual(self.reasons([f1, f2]), [])

    def test_key_file_name_fails(self):
        f = write(self.root, "sub/openai.key.txt", b"x")
        self.assertIn("API key file", self.reasons([f]))

    def test_key_content_fails(self):
        write(self.root, "test.key.txt", b"sk-test-0123456789abcdef0123\n")
        f = write(self.root, "notes.md", b"leaked sk-test-0123456789abcdef0123 here\n")
        self.assertIn("contains the text of a local key file", self.reasons([f]))

    def test_image_extension_fails(self):
        f = write(self.root, "x/game.ATR", b"text")
        self.assertTrue(self.reasons([f])[0].startswith("Atari image extension"))

    def test_cart_signature_fails(self):
        f = write(self.root, "data/a.dat", b"CART" + b"\0" * 12 + b"\x55" * 8192)
        self.assertIn("CART cartridge header", self.reasons([f]))

    def test_xex_signature_fails(self):
        f = write(self.root, "data/b.dat", b"\xff\xff\x00\x20\x01\x20\xea\xea")
        self.assertIn("XEX header ($FFFF)", self.reasons([f]))

    def test_atr_signature_fails(self):
        f = write(self.root, "data/c.dat", b"\x96\x02" + b"\0" * 30)
        self.assertIn("ATR header ($0296)", self.reasons([f]))

    def test_rom_size_binary_fails(self):
        f = write(self.root, "data/d.dat", bytes(range(256)) * 40)  # 10240 bytes
        self.assertTrue(self.reasons([f])[0].startswith("binary file with an Atari ROM size"))

    def test_rom_size_text_passes(self):
        f = write(self.root, "docs/e.txt", b"a" * 8192)
        self.assertEqual(self.reasons([f]), [])

    def test_corpus_copy_fails(self):
        blob = b"synthetic corpus file " * 100
        write(self.root, "background/ROMs/sub/x.dat", blob)
        f = write(self.root, "elsewhere/y.txt", blob)
        self.assertIn("same bytes as a corpus file", self.reasons([f]))

    def test_corpus_folder_path_fails(self):
        f = write(self.root, "background/ROMs/z.txt", b"text\n")
        self.assertIn("file in the corpus folder", self.reasons([f]))


class LinkLineTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.build = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def link(self, subdir, target, line):
        d = os.path.join(self.build, subdir, "CMakeFiles", target + ".dir")
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, "link.txt"), "w", encoding="utf-8") as f:
            f.write(line)

    def test_clean_tree_passes(self):
        self.link(".", "sally", "ar qc libsally.a CMakeFiles/sally.dir/core/sally_version.c.obj")
        self.link(".", "test_version", "cc test_version.c.obj -o test_version libsally.a")
        count, problems = check_link_lines.check(self.build)
        self.assertEqual((count, problems), (2, []))

    def test_gpl_outside_harness_fails(self):
        self.link("tool", "sallyport", "cc main.o -o sallyport ../third_party/libatari800.a")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(len(problems), 1)
        self.assertIn("GPL", problems[0][2])

    def test_gpl_in_harness_passes(self):
        self.link("harness", "sp_oracle", "cc o.o -o sp_oracle libatari800.a")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(problems, [])

    def test_altirra_rom_objects_pass(self):
        self.link(".", "sally", "ar qc libsally.a altirraos_800.c.obj altirra_basic.c.obj")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(problems, [])

    def test_interpreter_in_library_fails(self):
        self.link(".", "sally", "ar qc libsally.a bus.c.obj cpu_interp.c.obj")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(len(problems), 1)
        self.assertIn("interpreter", problems[0][2])

    def test_interpreter_in_output_fails(self):
        self.link("out", "sp_out_game", "cc prog.o -o game libsally.a libsally_interp.a")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(len(problems), 1)

    def test_interpreter_in_tool_passes(self):
        self.link("tool", "sallyport", "cc main.o -o sallyport libsally.a libsally_interp.a")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(problems, [])

    def port_rsp(self, lines):
        d = os.path.join(self.build, "game.exe.work")
        os.makedirs(d, exist_ok=True)
        path = os.path.join(d, "link.rsp")
        with open(path, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        return path

    def test_port_rsp_clean_passes(self):
        self.port_rsp(["-target", "x86_64-windows-gnu", '"g:/b/game.c"', '"g:/b/libsally.a"', '"g:/b/libSDL3.a"'])
        count, problems = check_link_lines.check(self.build)
        self.assertEqual((count, problems), (1, []))

    def test_port_rsp_interpreter_fails(self):
        # TC-14: a cpu_interp entry on an output link line must fail.
        self.port_rsp(['"g:/b/game.c"', '"g:/b/libsally.a"', '"g:/b/core/cpu_interp.c"'])
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(len(problems), 1)
        self.assertIn("interpreter", problems[0][2])

    def test_port_rsp_argument_fails(self):
        other = tempfile.TemporaryDirectory()
        self.addCleanup(other.cleanup)
        path = os.path.join(other.name, "x.rsp")
        with open(path, "w", encoding="utf-8") as f:
            f.write('"libsally_interp.a"\n')
        self.assertEqual(check_link_lines.main([self.build, "--port-rsp", path]), 1)

    def test_nmake_response_file_fails(self):
        d = os.path.join(self.build, "CMakeFiles", "sally.dir")
        os.makedirs(d)
        with open(os.path.join(d, "build.make"), "w") as f:
            f.write("sally.lib:\n\tlib.exe /out:sally.lib @CMakeFiles\\sally.dir\\objects1.rsp\n")
        with open(os.path.join(d, "objects1.rsp"), "w") as f:
            f.write("CMakeFiles\\sally.dir\\core\\cpu_interp.c.obj\n")
        _count, problems = check_link_lines.check(self.build)
        self.assertEqual(len(problems), 1)

    def test_empty_tree_fails(self):
        self.assertEqual(check_link_lines.main([self.build]), 1)


def cell(color, cycle, cycles, y=135.0):
    x1 = hrm_dma_charts.CELL_X0 + cycle * hrm_dma_charts.CELL_W
    x2 = x1 + cycles * hrm_dma_charts.CELL_W
    return ('<path fill-rule="evenodd" fill="rgb(%s)" fill-opacity="1" d="M %f %f L %f %f '
            'L %f %f L %f %f Z"/>' % (color, x1, y, x2, y, x2, y - 12, x1, y - 12))


class ChartTests(unittest.TestCase):
    """Synthetic SVG cells, not HRM data."""

    def test_row_cells(self):
        svg = (cell("100%, 0%, 0%", 0, 1) + cell("100%, 59.999084%, 39.99939%", 1, 1) +
               cell("100%, 0%, 0%", 2, 4) + cell("0%, 0%, 100%", 20, 1) +
               cell("100%, 0%, 100%", 25, 1) + cell("100%, 100%, 59.999084%", 107, 1) +
               cell("0%, 0%, 0%", 30, 1))
        rows = hrm_dma_charts.chart_rows(svg)
        self.assertEqual(len(rows), 1)
        r = rows[0]
        self.assertEqual(r[:7], "PDPPPP.")
        self.assertEqual(r[20], "F")
        self.assertEqual(r[25], "R")
        self.assertEqual(r[107], "V")
        self.assertEqual(r[30], ".")  # black: not a cell color

    def test_legend_rows_skipped(self):
        svg = cell("0%, 0%, 100%", 30, 1, y=400.0)
        self.assertEqual(hrm_dma_charts.chart_rows(svg), [])

    def test_setups(self):
        self.assertEqual(hrm_dma_charts.setups(0), (3, 0))
        self.assertEqual(hrm_dma_charts.setups(7), (3, 14))
        self.assertEqual(hrm_dma_charts.setups(8), (1, 0))
        self.assertEqual(hrm_dma_charts.setups(16), (1, -1))


class AltirraToolTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def rows_file(self, name, frames):
        import struct
        path = os.path.join(self.tmp.name, name)
        with open(path, "wb") as f:
            f.write(b"SPCORE1 %d\n" % len(frames))
            for fr in frames:
                f.write(struct.pack("<240I", *fr))
        return path

    def test_compare_uses_offset_one(self):
        a = tuple([1] * 240)
        b = tuple([2] * 240)
        core = altirra_compare.load_rows(self.rows_file("c", [a, b, a]))[1]
        alt = altirra_compare.load_rows(self.rows_file("a", [b, a, b, a]))[1]
        self.assertEqual(altirra_compare.compare(core, alt), (3, []))
        alt_bad = altirra_compare.load_rows(self.rows_file("x", [b, a, a, a]))[1]
        self.assertEqual(altirra_compare.compare(core, alt_bad), (3, [1]))

    def test_runs(self):
        self.assertEqual(altirra_compare.runs([3, 4, 5, 9, 11, 12]), [[3, 5], [9, 9], [11, 12]])
        self.assertEqual(altirra_compare.runs([]), [])

    def test_edit_keeps_crlf_and_needs_one_match(self):
        path = os.path.join(self.tmp.name, "f.cpp")
        with open(path, "wb") as f:
            f.write(b"a\r\nfoo\r\nb\r\n")
        altirra_build.edit(path, "foo\n", "bar\nbaz\n")
        with open(path, "rb") as f:
            self.assertEqual(f.read(), b"a\r\nbar\r\nbaz\r\nb\r\n")
        with self.assertRaises(SystemExit):
            altirra_build.edit(path, "missing\n", "x\n")


class MissedCodeCheckTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def test_generator_matches_port_tool(self):
        # random_1.rec of a port (write_rec kind 1, seed 1, 18000 frames).
        ev = missed_code_check.rec_events(1, 18000, 8)
        self.assertEqual(ev[:4], [(0, 0, 1, 0), (8, 2, 0, 0), (16, 1, 1, 0), (24, 9, 1, 0)])
        self.assertEqual(ev[-1], (17992, 6, 1, 0))
        self.assertEqual(len(ev), 2143)

    def test_start_each_2400_frames(self):
        ev = missed_code_check.rec_events(7, 4800, 24)
        starts = [fr for fr, _s, _t, co in ev if co == 1]
        self.assertIn(30, starts)
        self.assertIn(1800, starts)
        self.assertIn(4200, starts)

    def test_rec_limit(self):
        path = os.path.join(self.tmp.name, "r.rec")
        with self.assertRaises(ValueError):
            missed_code_check.write_rec(path, 1, 108000, 8)
        self.assertLessEqual(missed_code_check.write_rec(path, 1, 108000, 24), missed_code_check.REC_MAX)

    def test_classify(self):
        c = missed_code_check.classify
        good = "frames 100 all_hash 0123456789abcdef audio_hash fedcba9876543210\n"
        self.assertTrue(c(0, good, 100)[0])
        self.assertFalse(c(0, good, 200)[0])
        self.assertFalse(c(0, "", 100)[0])
        self.assertFalse(c(3, "missed code at frame 5: $1234\n", 100)[0])
        self.assertFalse(c(1, "audio log overflow\n", 100)[0])

    def test_bad_game_name_is_refused(self):
        self.assertEqual(missed_code_check.main(["../x", "--ports", self.tmp.name]), 2)

    @unittest.skipIf(os.name == "nt", "the executable bit is a POSIX test")
    def test_find_games(self):
        for name, mode in (("game1", 0o755), ("notes.txt", 0o755), ("data", 0o644)):
            path = os.path.join(self.tmp.name, name)
            with open(path, "w") as f:
                f.write("x")
            os.chmod(path, mode)
        os.mkdir(os.path.join(self.tmp.name, "game1.work"))
        self.assertEqual(list(missed_code_check.find_games(self.tmp.name)), ["game1"])


if __name__ == "__main__":
    unittest.main(verbosity=1)
