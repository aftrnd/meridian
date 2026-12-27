#!/usr/bin/env python3
"""What a frame log says: where each frame's time went, in a game as it was played.

    frames.py <log.tsv> [from=HH:MM:SS] [to=HH:MM:SS] [rows=N]

A log is written by DXMT when DXMT_FRAME_LOG names a folder; the lines at its
top name the columns. The report has a part for each size the game drew its 3D
at (render scale, settings), longest first:

  the frames      how many a second, how even, and how evenly they were shown
  who waited      the GPU's busy share, and how long it stood still in the
                  middle of a frame because the rest of it was not there yet;
                  what the game's thread waited for in Present and in reads of
                  the GPU's results, and the time of the thread that turns
                  Direct3D into Metal
  long waits      the frames that stood on screen longest, and what the next one
                  was busy with: pipelines it was the first to draw with, the
                  rest of the work of turning it into Metal, the GPU, the
                  game's own thread
  the GPU's work  by kind of pass, from the frames whose passes were timed
      cost      ms a frame of the pass by itself: from the frames in which every
                pass waited for the one before it. "vertices" is the part
                before its pixels
      in play   ms a frame as the game runs, where passes overlap, with the next
                frames' too: each moment is split between what runs in it, so
                the column adds up to the time between two frames
"""
import collections, datetime, os, statistics, sys

FORMATS = {1: 'A8', 10: 'R8', 13: 'R8ui', 20: 'R16', 23: 'R16ui', 25: 'R16f', 30: 'RG8', 53: 'R32ui', 55: 'R32f',
           60: 'RG16', 65: 'RG16f', 70: 'RGBA8', 71: 'RGBA8s', 80: 'BGRA8', 81: 'BGRA8s', 90: 'RGB10A2', 92: 'RG11B10f',
           93: 'RGB9E5f', 94: 'BGR10A2', 103: 'RG32ui', 105: 'RG32f', 110: 'RGBA16', 115: 'RGBA16f', 123: 'RGBA32ui',
           125: 'RGBA32f', 250: 'D16', 252: 'D32', 253: 'S8', 255: 'D24S8', 260: 'D32S8', 552: 'BGRA10XR'}
KINDS = {'R': 'render', 'C': 'compute', 'B': 'copy', 'X': ''}


def number(text):
    return None if text == '-' else float(text)


class Log:
    def __init__(self, path):
        self.buffers, self.passes = [], collections.defaultdict(list)
        self.shown, self.game, self.encoder = {}, {}, {}
        # New shaders and layouts by name, pipelines asked for and done by address, and the waits for them by frame.
        self.made, self.asked, self.done, self.waits = {}, {}, {}, collections.defaultdict(list)
        self.started = None
        for line in open(path, encoding='utf-8', errors='replace'):
            cells = line.rstrip('\n').split('\t')
            if line.startswith('# ') and 'Started ' in line:
                self.started = datetime.datetime.strptime(line.split('Started ')[1][:19], '%Y-%m-%d %H:%M:%S')
                # The header has whole seconds. The recorder's own file (not a copy) was made at the start, to the millisecond.
                made = datetime.datetime.fromtimestamp(os.stat(path).st_birthtime)
                if 0 <= (made - self.started).total_seconds() < 1:
                    self.started = made
            try:
                self.add(cells)
            except (ValueError, IndexError):  # the last line of a game that was killed
                continue

    def add(self, cells):
        kind = cells[0]
        if kind == 'C':
            v = [float(x) for x in cells[1:]]
            self.buffers.append(dict(frame=int(v[0]), serial=int(v[1]), queue=int(v[2]), committed=v[4], first=v[7],
                                     last=v[8], render=int(v[9]), compute=int(v[10]), copies=int(v[11]), draws=int(v[13]),
                                     vertices=int(v[15]), presents=v[19], timed=v[20]))
        elif kind == 'P':
            self.passes[int(cells[1])].append(dict(
                serial=int(cells[2]), index=int(cells[3]), kind=cells[4], label=cells[5],
                spans=[(a, b) for a, b in ((number(cells[6]), number(cells[7])), (number(cells[8]), number(cells[9])))
                       if a is not None and b is not None and b > a],
                draws=int(cells[10]), vertices=int(cells[12]), viewport=cells[16], what=cells[17],
                shader=cells[18] if len(cells) > 18 and cells[18] != '-' else ''))
        elif kind == 'D':
            self.shown[int(cells[1])] = [float(x) for x in cells[2:5]]
        elif kind == 'G':
            self.game[int(cells[1])] = [float(x) for x in cells[2:]]
        elif kind == 'E':
            self.encoder[int(cells[1])] = [float(x) for x in cells[2:]]
        elif kind in 'SL':
            self.made[cells[1]] = float(cells[2])
        elif kind == 'A':
            parts = [x.split('_')[1] for x in cells[2].split()] + [x for x in cells[3:-7] if x != '-']
            self.asked[cells[1]] = dict(parts=parts, at=float(cells[-2]))
        elif kind == 'T':
            self.done[cells[1]] = dict(took=float(cells[2]), at=float(cells[3]))
        elif kind == 'W':
            self.waits[int(cells[1])].append(dict(pipeline=cells[2], us=float(cells[3]), at=float(cells[4])))


def union(spans):
    total, end = 0, None
    for a, b in sorted(spans):
        if end is None or a > end:
            total, end = total + b - a, b
        elif b > end:
            total, end = total + b - end, b
    return total


def stood_still(buffers, inside):
    """Microseconds the GPU had done all it was given while later command buffers of the same frame were still being made."""
    still, last = 0, None
    for b in sorted((b for b in buffers if b['last'] > 0), key=lambda b: b['first']):
        if last and b['frame'] == last['frame'] and b['frame'] in inside and b['committed'] > last['last']:
            still += b['first'] - last['last']
        if not last or b['last'] > last['last']:
            last = b
    return still


def size(pixels):
    return tuple(int(x) for x in pixels.split('x'))


def scene_size(passes):
    """The size the game draws its 3D at: what the pass with the most draws into both a colour and a depth draws to."""
    best = max((p for p in passes if p['kind'] == 'R' and 'z=' in p['what'] and 'c0=' in p['what']),
               key=lambda p: p['draws'], default=None)
    return best['viewport'] if best and best['draws'] else None


def threads(dispatch):
    """How many threads "640x360*8x8x1@cs_0a241769" runs; none known when the GPU reads the size."""
    total = 1
    for number in dispatch.split('@')[0].replace('*', 'x').split('x'):
        total *= int(number) if number.isdigit() else 0
    return total


def name(p):
    if p['label'] != '-':
        return p['label']
    if p['kind'] == 'C':
        sizes = p['what'].split()
        if not sizes or sizes == ['-']:
            return KINDS['C']
        most, _, shader = max(sizes, key=threads).partition('@')  # known by its largest dispatch
        most = ('sized by the GPU' + most[1:] if most[0] == 'i' else most).replace('*', ' of ')
        return '%s %s%s%s' % (KINDS['C'], most, ' ' + shader if shader else '', ' and %d more' % (len(sizes) - 1) if len(sizes) > 1 else '')
    if p['kind'] == 'B':
        return 'copy'
    if p['kind'] == 'X':
        return p['label']
    parts = []
    for a in p['what'].split():
        if '=' not in a:
            continue
        slot, rest = a.split('=', 1)
        form, pixels, actions = rest.split(':')
        parts.append((FORMATS.get(int(form), form), pixels))
    formats, pixels = '+'.join(x for x, _ in parts), parts[0][1] if parts else p['what']
    base = pixels.split('[')[0]
    inside = '' if p['viewport'] in (base, '0x0') else ' in'
    shader = ' ' + p['shader'] if p['shader'] and p['draws'] <= 2 else ''  # a full-screen pass is known by its shader
    return 'render %s%s %s%s' % ('' if not inside else p['viewport'] + inside + ' ', pixels, formats, shader)


def shares(passes, low, high):
    """Each pass's part of the time from low to high, a moment with several running split between them. {index: us}"""
    edges = []
    for i, p in enumerate(passes):
        for a, b in p['spans']:
            a, b = max(a, low), min(b, high)
            if b > a:
                edges += [(a, 1, i), (b, -1, i)]
    edges.sort()
    running, out, before = collections.Counter(), collections.Counter(), None
    for at, step, i in edges:
        active = [k for k, n in running.items() if n > 0]
        if active and at > before:
            for k in active:
                out[k] += (at - before) / len(active)
        running[i] += step
        before = at
    return out


def gpu_work(log, frames, buffers, rows):
    main = {b['queue'] for b in log.buffers if b['presents']}
    modes, ends = {}, {}
    for f in frames:
        own = [b for b in buffers[f] if b['queue'] in main]
        if own and f in log.passes:
            timed = {int(b['timed']) for b in own}
            modes[f] = timed.pop() if len(timed) == 1 else 0
            ends[f] = max(b['last'] for b in own)
    # A frame is read with the one before it, whose end is its start, and the two after, whose work has begun.
    whole = {mode: [f for f in modes if all(modes.get(f + k) == mode for k in (-1, 0, 1, 2))] for mode in (1, 2)}
    groups = collections.OrderedDict()

    def group(p):
        return groups.setdefault((p['kind'], name(p)), dict(count=0, draws=0, cost=0, vertices=0, play=0))
    window = covered = 0
    for f in whole[1]:
        passes = [p for k in (-1, 0, 1, 2) for p in log.passes[f + k]]
        part = shares(passes, ends[f - 1], ends[f])
        window, covered = window + ends[f] - ends[f - 1], covered + sum(part.values())
        for i, us in part.items():
            group(passes[i])['play'] += us
    for f in whole[2] or whole[1]:
        for p in log.passes[f]:
            g = group(p)
            g['count'] += 1
            g['draws'] += p['draws']
            if p['spans'] and f in whole[2]:
                g['cost'] += max(b for _, b in p['spans']) - min(a for a, _ in p['spans'])
                if p['kind'] == 'R' and len(p['spans']) == 2:
                    g['vertices'] += p['spans'][1][0] - p['spans'][0][0]
    if not groups:
        print('   No frames with timed passes here')
        return
    play, apart = len(whole[1]), len(whole[2])
    every = max(1, apart or play)
    cost = sum(g['cost'] for g in groups.values())
    print("   The GPU's work, from %d frames in play and %d with one pass at a time. Milliseconds a frame:" % (play, apart))
    print('   %7s %5s %8s %8s %7s %7s  %s' % ('cost', '%', 'vertices', 'in play', 'passes', 'draws', ''))

    def row(gs, what):
        c = sum(g['cost'] for g in gs)
        print('   %7s %5s %8s %8s %7.1f %7.0f  %s' % (
            '%.2f' % (c / apart / 1e3) if apart else '-', '%.0f%%' % (100 * c / cost) if cost else '-',
            '%.2f' % (sum(g['vertices'] for g in gs) / apart / 1e3) if apart and any(g['vertices'] for g in gs) else '',
            '%.2f' % (sum(g['play'] for g in gs) / play / 1e3) if play else '-',
            sum(g['count'] for g in gs) / every, sum(g['draws'] for g in gs) / every, what))
    ordered = sorted(groups.items(), key=lambda x: -(x[1]['cost'] / max(1, apart) or x[1]['play'] / max(1, play)))
    for (kind, what), g in ordered[:rows]:
        row([g], what)
    if ordered[rows:]:
        row([g for _, g in ordered[rows:]], '%d other kinds' % len(ordered[rows:]))
    if play:
        print('   %23s %8.2f %15s  nothing running' % ('', (window - covered) / play / 1e3, ''))
    print('   %7s %14s %8s %15s  in all' % ('%.2f' % (cost / apart / 1e3) if apart else '-', '', '%.2f' % (window / play / 1e3) if play else '-', ''))


def long_waits(log, frames, buffers, rows):
    at = {f: log.shown[f][2] for f in frames if f in log.shown and log.shown[f][2] > 0}
    if len(at) < len(frames) / 2:  # nothing on screen: the end of each frame's encoding
        at = {f: log.encoder[f][-2] for f in frames if f in log.encoder}
    stood = {f: at[f] - at[f - 1] for f in at if f - 1 in at}
    if not stood:
        return
    middle = statistics.median(stood.values())
    long = sorted((f for f in stood if stood[f] > middle * 1.5 and stood[f] > middle + 4e3), key=lambda f: -stood[f])
    if not long:
        return
    print('   Stood on screen longer: %d frames, %.0f ms more than the rest in all. The longest, in ms:'
          % (len(long), sum(stood[f] - middle for f in long) / 1e3))
    print('   %10s %7s %16s %9s %7s %12s' % ('', 'stood', 'new pipelines', 'encoding', 'GPU', "game's work"))
    for f in long[:rows]:
        waits, e = log.waits[f], log.encoder.get(f)
        waited = sum(w['us'] for w in waits)
        game = log.game[f][7] - log.game[f - 1][7] if f in log.game and f - 1 in log.game else 0
        when = (log.started + datetime.timedelta(microseconds=at[f])).strftime('%H:%M:%S.%f')[:10] if log.started else ''
        print('   %10s %7.1f %16s %9.1f %7.1f %12.1f' % (
            when, stood[f] / 1e3, '%.1f for %d' % (waited / 1e3, len(waits)) if waits else '',
            (e[0] + e[1] - e[2] - waited) / 1e3 if e else 0, union([(b['first'], b['last']) for b in buffers[f]]) / 1e3, game / 1e3))


def new_pipelines(log, frames):
    """The waits for new pipelines, and what would be left of them had the work begun when the game made the shaders."""
    waits = [w for f in frames for w in log.waits[f]]
    if not waits:
        return
    left = known = 0
    for w in waits:
        asked, done = log.asked.get(w['pipeline']), log.done.get(w['pipeline'])
        made = [log.made.get(p) for p in asked['parts']] if asked else [None]
        if done and None not in made:
            known += w['us']
            left += min(w['us'], max(0, max(made) + done['at'] - asked['at'] - (w['at'] - w['us'])))
    print('   New pipelines: the picture waited %.0f ms for %d of them, in %d frames%s'
          % (sum(w['us'] for w in waits) / 1e3, len(waits), sum(1 for f in frames if log.waits[f]),
             '; %.0f of %.0f ms had each been compiled as soon as the game made its shaders' % (left / 1e3, known / 1e3) if known else ''))


def report(log, frames, title, rows):
    frames = sorted(frames)
    inside = set(frames)
    buffers = collections.defaultdict(list)
    for b in log.buffers:
        if b['frame'] in inside and b['last'] > 0:
            buffers[b['frame']].append(b)
    ends = [log.game[f][6] for f in frames if f in log.game]
    if len(ends) < 10:
        return
    gaps = [b - a for a, b in zip(ends, ends[1:]) if b > a]
    seconds = (ends[-1] - ends[0]) / 1e6
    begin = ', %s' % (log.started + datetime.timedelta(microseconds=ends[0])).strftime('%H:%M:%S') if log.started else ''
    print('\n== %s: %d frames in %.1f s%s' % (title, len(ends), seconds, begin))
    ordered = sorted(gaps)
    print('   %.1f fps. Between frames: median %.2f ms, slowest 1%% over %.2f ms, longest %.1f ms'
          % (len(gaps) / seconds, statistics.median(gaps) / 1e3, ordered[int(len(ordered) * 0.99)] / 1e3, ordered[-1] / 1e3))
    at = [log.shown[f][2] for f in frames if f in log.shown and log.shown[f][2] > 0]
    steps = [round((b - a) / 1e3, 1) for a, b in zip(at, at[1:]) if b > a]
    if steps:
        common = collections.Counter(round(s) for s in steps).most_common(4)
        print('   On screen: %d of %d frames, %s' % (len(at), len(ends), ', '.join('%d%% stayed about %d ms' % (100 * n / len(steps), s) for s, n in common)))

    # The GPU's busy time is the union over every command buffer, whichever frame it belongs to.
    busy = union([(b['first'], b['last']) for f in frames for b in buffers[f]]) / 1e6
    print('   The GPU was busy %.0f%% of the time, %.2f ms a frame; stood still %.2f ms a frame for later parts of the same frame, in %.0f command buffers'
          % (100 * busy / seconds, 1e3 * busy / len(ends), stood_still(log.buffers, inside) / 1e3 / len(ends),
             statistics.mean(len(buffers[f]) for f in frames)))
    game = [log.game[f] for f in frames if f in log.game]
    mean = lambda values: sum(values) / len(values) / 1e3
    cpu = (game[-1][7] - game[0][7]) / 1e3 / max(1, len(game) - 1)
    print('   The game\'s thread, a frame: %.2f ms of its own work; waited %.2f ms for the GPU in Present, %.2f ms to hand over commands, '
          '%.2f ms in %.1f reads of the GPU\'s results' % (cpu, mean([g[0] for g in game]), mean([g[2] for g in game]),
                                                          mean([g[4] for g in game]), sum(g[3] for g in game) / len(game)))
    encoder = [log.encoder[f] for f in frames if f in log.encoder]
    if encoder:
        print('   Direct3D into Metal, a frame: %.2f ms, and %.2f ms of waiting for a place on screen (its thread: %.2f ms of CPU)'
              % (mean([e[0] + e[1] - e[2] for e in encoder]), mean([e[2] for e in encoder]),
                 (encoder[-1][11] - encoder[0][11]) / 1e3 / max(1, len(encoder) - 1)))
        print('   Passes, a frame: %.0f render (%.0f more merged away), %.0f clears (%.0f merged away), %.0f compute, %.0f copy; %.0f draws and dispatches, %.1f million vertices'
              % tuple([statistics.mean(x) for x in ([e[3] - e[4] for e in encoder], [e[4] for e in encoder], [e[5] - e[6] for e in encoder],
                                                   [e[6] for e in encoder], [e[8] for e in encoder], [e[9] for e in encoder],
                                                   [sum(b['draws'] for b in buffers[f]) for f in frames],
                                                   [sum(b['vertices'] for b in buffers[f]) / 1e6 for f in frames])]))

    new_pipelines(log, frames)
    long_waits(log, frames, buffers, min(rows, 12))
    gpu_work(log, frames, buffers, rows)


def main():
    options = dict(a.split('=', 1) for a in sys.argv[2:] if '=' in a)
    log = Log(sys.argv[1])
    low, high = -1, float('inf')
    for key in ('from', 'to'):
        if key in options:
            at = datetime.datetime.combine(log.started.date(), datetime.datetime.strptime(options[key], '%H:%M:%S').time())
            us = (at - log.started).total_seconds() * 1e6
            low, high = (us, high) if key == 'from' else (low, us)
    frames = [f for f in sorted(log.game) if low <= log.game[f][6] <= high]
    # Every frame belongs with the last timed one before it.
    by_size, now = collections.defaultdict(list), None
    for f in frames:
        if f in log.passes:
            now = scene_size(log.passes[f]) or now
        by_size[now].append(f)
    for scene, members in sorted(by_size.items(), key=lambda x: -len(x[1])):
        report(log, members, '3D at %s' % scene if scene else 'no 3D seen', int(options.get('rows', 25)))


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main()
