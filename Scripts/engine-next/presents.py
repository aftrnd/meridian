#!/usr/bin/env python3
"""Reads a recording of a Vulkan program's presents (Wine patch 0031, Mesa patch
0005): MERIDIAN_VK_FRAME_LOG=<folder> makes <program>-vk-<time>-<pid>.tsv there.
For Vulkan games and for Direct3D 8 and 9, which DXVK turns into Vulkan; DXMT's
own recorder (frames.py) is for Direct3D 10 and 11.

    presents.py <file.tsv> [from-second [to-second]]

Lines: H the start; S a swapchain; A an acquire and P a present (when the host
was called, how long it took); L a Metal library, R a render and C a compute
pipeline (when Metal was asked, how long it took); K the whole compile of a
pipeline's shaders in the driver, which has those inside it; G a commit to the
GPU (when the GPU began it, how long it worked on it, the render passes, draws,
compute passes and dispatches and copies in it, when it was committed, and with
Mesa patch 0006 the draws that ended their render pass, by cause). Times are ns
of the uptime clock; every line names its thread."""
import sys
from collections import defaultdict

MODES = {0: "immediate", 1: "mailbox", 2: "FIFO", 3: "relaxed FIFO"}
# Why a draw's geometry had to be made by a compute pass first, which ends the render pass.
CAUSES = ("indices Metal cannot draw as they are", "a triangle fan", "a read past the index buffer",
          "a restart value of the program's own", "flat shading by the last vertex",
          "adjacency, tessellation or a geometry shader")


def pct(sorted_values, p):
    return sorted_values[min(len(sorted_values) - 1, int(len(sorted_values) * p))] if sorted_values else 0.0


def main():
    path = sys.argv[1]
    lo = float(sys.argv[2]) if len(sys.argv) > 2 else None
    hi = float(sys.argv[3]) if len(sys.argv) > 3 else None
    head, chains, presents, acquires, compiles, commits = None, [], [], [], [], []
    for line in open(path, errors="replace"):
        f = line.rstrip("\n").split("\t")
        try:
            if f[0] == "H":
                head = head or f
            elif f[0] == "S":
                chains.append((int(f[1]), int(f[4]), int(f[5]), int(f[6]), int(f[7])))
            elif f[0] in "AP":
                (presents if f[0] == "P" else acquires).append((int(f[1]), int(f[2]), int(f[3]), int(f[4])))
            elif f[0] == "G":
                commits.append((int(f[8]), int(f[1]), int(f[2]), int(f[4]), int(f[5]), int(f[6]), int(f[7]),
                                tuple(int(x) for x in f[9:15]) if len(f) >= 15 else None))
            elif f[0] in "LRCK":
                compiles.append((int(f[1]), int(f[2]), int(f[3]), f[0]))
        except (IndexError, ValueError):
            continue
    if not head or not presents:
        sys.exit(f"{path}: no presents in it")
    zero = int(head[1])
    sec = lambda ns: (ns - zero) / 1e9
    if lo is not None:
        keep = lambda t: sec(t) >= lo and (hi is None or sec(t) < hi)
        presents = [p for p in presents if keep(p[0])]
        acquires = [a for a in acquires if keep(a[0])]
        compiles = [c for c in compiles if keep(c[0])]
        commits = [g for g in commits if keep(g[0])]
        if len(presents) < 2:
            sys.exit("fewer than two presents in that part")
    presents.sort(); acquires.sort(); compiles.sort(); commits.sort()
    span = (presents[-1][0] - presents[0][0]) / 1e9
    print(f"{head[3]} (process {head[4]}), started {head[2]}: {len(presents)} presents in {span:.1f} s"
          + (f", seconds {lo:g} to {hi if hi is not None else sec(presents[-1][0]):g} of the recording" if lo is not None else ""))
    for when, w, h, mode, count in chains:
        print(f"  swapchain at {sec(when):7.2f} s: {w}x{h}, {MODES.get(mode, mode)}, {count & 0xff} pictures at least"
              + (", stretched by the host" if count & 0x100 else ""))
    gaps = [(b[0] - a[0]) / 1e6 for a, b in zip(presents, presents[1:])]
    ordered = sorted(gaps)
    print(f"  frames a second: {len(gaps) / span:.1f}")
    print(f"  a frame took: median {pct(ordered, .5):.1f} ms, 90% under {pct(ordered, .9):.1f}, 99% under {pct(ordered, .99):.1f}, longest {ordered[-1]:.0f}")
    for limit in (25, 50, 100, 250):
        over = [g for g in gaps if g > limit]
        print(f"  frames over {limit:3d} ms: {len(over):5d}, {sum(over) / 10 / span:5.1f}% of the time")
    wait_a = sum(a[1] for a in acquires) / 1e7 / span
    wait_p = sum(p[1] for p in presents) / 1e7 / span
    print(f"  the presenting thread stood in acquire {wait_a:.1f}% of the time (median {pct(sorted(a[1] for a in acquires), .5) / 1e6:.2f} ms)"
          f" and in present {wait_p:.1f}% (median {pct(sorted(p[1] for p in presents), .5) / 1e6:.2f} ms)")
    busy = []          # the stretches in which the GPU worked, joined
    for _, begin, dur, *_ in sorted(commits, key=lambda g: g[1]):
        if dur <= 0:
            continue
        if busy and begin <= busy[-1][1]:
            busy[-1][1] = max(busy[-1][1], begin + dur)
        else:
            busy.append([begin, begin + dur])
    def gpu_busy(a, b):
        return sum(max(0, min(b, e) - max(a, s0)) for s0, e in busy)
    if commits:
        # A commit belongs to the frame it was made in.
        edges = [p[0] for p in presents]
        per = [[0.0, 0, 0, 0, 0, 0] for _ in gaps]
        k = 0
        for made, begin, dur, passes, draws, cpasses, cwork, cuts in commits:
            while k < len(gaps) and made >= edges[k + 1]:
                k += 1
            if k < len(gaps) and made >= edges[k]:
                row = per[k]
                row[0] += dur / 1e6; row[1] += passes; row[2] += draws; row[3] += cpasses; row[4] += cwork
                row[5] += sum(cuts or ())
        col = lambda i: sorted(r[i] for r in per)
        waits = sorted((begin - made) / 1e6 for made, begin, dur, *_ in commits if dur > 0)
        print(f"  the GPU worked {gpu_busy(presents[0][0], presents[-1][0]) / 1e7 / span:.1f}% of the time;"
              f" on a frame's commits: median {pct(col(0), .5):.1f} ms, 90% under {pct(col(0), .9):.1f}, most {col(0)[-1]:.0f};"
              f" from a commit to the GPU starting on it: median {pct(waits, .5):.1f} ms, 90% under {pct(waits, .9):.1f}")
        for i, name in ((1, "render passes"), (2, "draws"), (3, "compute passes"), (4, "dispatches and copies")):
            v = col(i)
            print(f"  in a frame, {name}: median {pct(v, .5):.0f}, 90% under {pct(v, .9):.0f}, most {v[-1]:.0f}")
        if any(c[7] is not None for c in commits):
            v = col(5)
            print(f"  in a frame, draws that ended their render pass: median {pct(v, .5):.0f}, 90% under {pct(v, .9):.0f}, most {v[-1]:.0f}")
            total = [sum(c[7][i] for c in commits if c[7]) for i in range(len(CAUSES))]
            if sum(total):
                print("    in all: " + "; ".join(f"{n} for {CAUSES[i]}" for i, n in enumerate(total) if n))
    kinds = defaultdict(list)
    for _, dur, _, kind in compiles:
        kinds[kind].append(dur / 1e6)
    names = {"K": "whole compiles in the driver", "L": "libraries from source", "R": "render pipelines", "C": "compute pipelines"}
    for kind in "KLRC":
        v = kinds.get(kind, [])
        if v:
            print(f"  {'the driver ran' if kind == 'K' else 'Metal compiled'} {len(v):5d} {names[kind]}: {sum(v):8.0f} ms in all, median {pct(sorted(v), .5):.1f}, longest {max(v):.0f}")
    if "K" in kinds:
        compiles = [c for c in compiles if c[3] == "K"]
    threads = defaultdict(float)
    for _, dur, thread, _ in compiles:
        threads[thread] += dur / 1e6
    presenting = {p[2] for p in presents}
    if threads:
        top = sorted(threads.items(), key=lambda kv: -kv[1])[:6]
        print("  compile time by thread: " + ", ".join(
            f"{'the presenting one' if t in presenting else t} {ms:.0f} ms" for t, ms in top) + f" ({len(threads)} threads)")
    # What was compiled while each long frame was being made.
    long = sorted(((g, i) for i, g in enumerate(gaps) if g > max(25.0, 2 * pct(ordered, .5))), reverse=True)
    if long:
        with_compiles = 0
        rows = []
        for g, i in long:
            a, b = presents[i][0], presents[i + 1][0]
            inside = [c for c in compiles if c[0] < b and c[0] + c[1] > a]
            ms = sum((min(b, c[0] + c[1]) - max(a, c[0])) for c in inside) / 1e6
            acq = sum(x[1] for x in acquires if a <= x[0] < b) / 1e6
            with_compiles += bool(inside)
            rows.append((sec(b), g, len(inside), ms, acq, presents[i + 1][1] / 1e6))
        print(f"  {len(long)} long frames (over {max(25.0, 2 * pct(ordered, .5)):.0f} ms), {sum(g for g, _ in long) / 1e3:.1f} s in all; something was being compiled during {with_compiles} of them")
        print("    the longest:   at s      ms  compiles  compile ms  acquire ms  present ms")
        for when, g, n, ms, acq, pres in rows[:15]:
            print(f"                {when:8.2f} {g:7.0f} {n:9d} {ms:11.0f} {acq:11.1f} {pres:11.1f}")
    step = 10.0
    start = presents[0][0]
    print("  by 10 s:   from s   frames/s   long frames   compiles   compile ms   GPU at work")
    t = start
    while t < presents[-1][0]:
        e = t + int(step * 1e9)
        n = sum(1 for p in presents if t <= p[0] < e)
        width = (min(e, presents[-1][0]) - t) / 1e9
        lf = sum(1 for (g, i) in long if t <= presents[i + 1][0] < e)
        cs = [c for c in compiles if t <= c[0] < e]
        if width > 0.5:
            print(f"            {sec(t):8.0f} {n / width:10.1f} {lf:13d} {len(cs):10d} {sum(c[1] for c in cs) / 1e6:12.0f}"
                  + (f" {gpu_busy(t, min(e, presents[-1][0])) / 1e7 / width:12.0f}%" if commits else ""))
        t = e


if __name__ == "__main__":
    main()
