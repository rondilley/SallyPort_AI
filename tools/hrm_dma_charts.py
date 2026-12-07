"""Compare the ANTIC steal map of the core with the DMA charts of the HRM.

The Altirra Hardware Reference Manual (HRM) gives the DMA cycles of each
ANTIC mode, playfield width and HSCROL value as charts in section 4.14 (PDF
pages 90 to 96). The text copy of the HRM does not keep them, and the
repository keeps no chart data (HRM license). This tool reads the chart cells from
the PDF that the user downloads, runs harness/probe/steal_map.c for the same
setup, and prints each difference.

The HRM license permits only verbatim redistribution, so the repository keeps
no chart data. The tool reads the charts from the user's PDF on each run.

Requires pdftocairo (poppler). Usage:
    python3 tools/hrm_dma_charts.py HRM.pdf build/gcc/sally_steal_map
Exit code 0: no difference on a cycle that halts the CPU.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

# Fill colors of the chart cells (pdftocairo SVG output).
COLORS = {
    "0%, 0%, 100%": "F",              # playfield DMA
    "0%, 86.273193%, 100%": "C",      # character map DMA (names)
    "100%, 0%, 0%": "P",              # player/missile DMA
    "100%, 59.999084%, 39.99939%": "D",  # display list DMA
    "100%, 0%, 100%": "R",            # memory refresh
    "100%, 100%, 59.999084%": "V",    # virtual DMA
}
CELL_X0 = 95.433594   # left edge of cycle 0
CELL_W = 4.929688     # width of one cycle
PATH_RE = re.compile(r'fill="rgb\(([^)]*)\)"[^>]*d="M ([\d.]+) ([\d.]+) L ([\d.]+) ([\d.]+) '
                     r'L ([\d.]+) ([\d.]+)')

# PDF page -> (modes, first line of the mode line)
PAGES = {
    90: ([2, 3, 4, 5], 1), 91: ([2, 3, 4, 5], 0), 92: ([6, 7], 1), 93: ([6, 7], 0),
    94: ([8, 9], 1), 95: ([0xA, 0xB, 0xC], 1), 96: ([0xD, 0xE, 0xF], 1),
}
HALT = set("PDCFR")


def chart_rows(svg_text):
    """Returns the chart rows of one page, top to bottom, as 114-cycle strings."""
    rows = {}
    for m in PATH_RE.finditer(svg_text):
        kind = COLORS.get(m.group(1))
        if kind is None:
            continue
        x1, y1, x2, y2 = float(m.group(2)), float(m.group(3)), float(m.group(4)), float(m.group(7))
        if abs(y1 - y2) > 20 or y1 > 700:
            continue
        a = round((x1 - CELL_X0) / CELL_W)
        b = round((x2 - CELL_X0) / CELL_W)
        if a < 0 or b > 114 or b <= a:
            continue
        row = rows.setdefault(round(y1, 1), ["."] * 114)
        for i in range(a, b):
            row[i] = kind
    out = []
    for y in sorted(rows):
        s = "".join(rows[y])
        if s.startswith("..."):  # legend boxes
            continue
        out.append(s)
    return out


def setups(index):
    """Chart row index -> (DMACTL width, HSCROL). Rows 0-7: wide, HSCROL 0-14;
    rows 8-15: normal, HSCROL 0-14; row 16: narrow, no scroll. The HRM rows
    show the fetch width after HSCROL makes it wider, so a "normal" row is a
    narrow DMACTL with scroll on."""
    if index < 8:
        return 3, index * 2
    if index < 16:
        return 1, (index - 8) * 2
    return 1, -1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("pdf", help="the HRM PDF (2026-01-02 edition)")
    ap.add_argument("steal_map", help="the sally_steal_map executable")
    args = ap.parse_args(argv)
    halt_diffs = virt_diffs = compared = 0
    with tempfile.TemporaryDirectory() as tmp:
        for page, (modes, first) in sorted(PAGES.items()):
            svg = os.path.join(tmp, "p%d.svg" % page)
            subprocess.run(["pdftocairo", "-svg", "-f", str(page), "-l", str(page), args.pdf, svg],
                           check=True)
            with open(svg, encoding="utf-8") as f:
                rows = chart_rows(f.read())
            if len(rows) != 17:
                print("page %d: %d chart rows, expected 17" % (page, len(rows)))
                return 2
            for i, chart in enumerate(rows):
                width, hs = setups(i)
                for mode in modes:
                    core = subprocess.run([args.steal_map, "%x" % mode, str(width), str(hs), str(first)],
                                          check=True, capture_output=True, text=True).stdout.strip()
                    compared += 1
                    hd = [c for c in range(114) if (chart[c] in HALT or core[c] in HALT) and chart[c] != core[c]]
                    vd = [c for c in range(114) if c not in hd and (chart[c] == "V") != (core[c] == "V")]
                    tag = "page %d row %d mode %X width %d hscrol %d" % (page, i, mode, width, hs)
                    if hd:
                        halt_diffs += 1
                        print("HALT %s cycles %s" % (tag, hd))
                        print("  chart %s" % chart)
                        print("  core  %s" % core)
                    if vd:
                        virt_diffs += 1
                        print("VIRTUAL %s cycles %s (chart V %s, core V %s)" % (
                            tag, vd, [c for c in vd if chart[c] == "V"], [c for c in vd if core[c] == "V"]))
    print("compared %d rows: %d with a halt difference, %d with a virtual-fetch difference only"
          % (compared, halt_diffs, virt_diffs))
    return 1 if halt_diffs else 0


if __name__ == "__main__":
    sys.exit(main())
