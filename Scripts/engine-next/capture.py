#!/usr/bin/env python3
"""One frame of a running game, kept for Apple's GPU tools, for each size it draws its 3D at.

    capture.py <folder of frame logs> <folder for the traces> [most=N] [hold=SECONDS]

Takes one frame at once, then one more each time the size of the game's 3D
changes (render scale, resolution) and has held for a while (10 seconds), until
there are N of them (3) or the game ends. The game stands still for a moment
each time. It has to have been started with MTL_CAPTURE_ENABLED=1, which costs
nothing that shows, and to write a frame log (DXMT_FRAME_LOG): the settings
window's "Record where each frame's time goes" does both.

A trace holds everything the frame used, so it can be replayed and measured on
the GPU without the game, as often as needed:

    gpudebug -t <trace> -c "profile run --exec serial" -c "go performance/encoders"
"""
import glob, os, shutil, subprocess, sys, time
sys.dont_write_bytecode = True
import frames


def newest(folder):
    logs = glob.glob(os.path.join(folder, '*.tsv'))
    return max(logs, key=os.path.getmtime) if logs else None


def game():
    """The capturable process that keeps the GPU busiest: (pid, name)."""
    rows = []
    for line in subprocess.run(['gpucapture', 'list'], capture_output=True, text=True).stdout.splitlines():
        cells = line.split()
        if len(cells) >= 4 and cells[0].isdigit():
            rows.append((float(cells[-1]), int(cells[0]), ' '.join(cells[2:-1])))
    return max(rows)[1:] if rows else None


class Follower:
    """The size of the game's 3D, from the log as it is written."""
    def __init__(self, path):
        self.file, self.passes, self.frame = open(path, encoding='utf-8', errors='replace'), [], None
        self.size, self.since, self.rest = None, time.time(), ''

    def read(self):
        lines = (self.rest + self.file.read()).split('\n')
        self.rest = lines.pop()
        for line in lines:
            cells = line.split('\t')
            if cells[0] != 'P' or len(cells) < 18:
                continue
            if cells[1] != self.frame:
                size = frames.scene_size(self.passes)
                if size and size != self.size:
                    self.size, self.since = size, time.time()
                self.frame, self.passes = cells[1], []
            self.passes.append(dict(kind=cells[4], what=cells[17], draws=int(cells[10]), viewport=cells[16]))


def capture(pid, name, size, folder):
    free = shutil.disk_usage(folder).free / 2**30
    if free < 12:
        sys.exit('only %.0f GB free: a trace can take several' % free)
    path = os.path.join(folder, '%s-%s-%s.gputrace' % (name.replace(' ', '-'), size or 'frame', time.strftime('%H%M%S')))
    begin = time.time()
    run = subprocess.run(['gpucapture', 'start', '--pid', str(pid), '--output', path], capture_output=True, text=True)
    if not os.path.exists(path):
        sys.exit('no trace: %s' % (run.stdout + run.stderr).strip()[-400:])
    bytes_ = int(subprocess.run(['du', '-sk', path], capture_output=True, text=True).stdout.split()[0]) / 2**20
    print('%s  3D at %s  %.1f s, %.1f GB  %s' % (time.strftime('%H:%M:%S'), size or 'a size not known yet', time.time() - begin, bytes_, path), flush=True)


def main():
    logs, traces = sys.argv[1:3]
    options = dict(a.split('=', 1) for a in sys.argv[3:])
    most, hold = int(options.get('most', 3)), float(options.get('hold', 10))
    found, path = game(), newest(logs)
    if not found or not path:
        sys.exit('no game ready for capture' if not found else 'no frame log in %s' % logs)
    pid, name = found
    os.makedirs(traces, exist_ok=True)
    follower, taken = Follower(path), set()
    follower.read()
    while True:
        if follower.size not in taken and (not taken or time.time() - follower.since >= hold):
            taken.add(follower.size)
            capture(pid, name, follower.size, traces)
            if len(taken) >= most:
                return
        time.sleep(1)
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            print('the game ended')
            return
        follower.read()


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main()
