"""Render the two recorded solver traces as a side-by-side race.

Every centroid position drawn comes from the traces. Land is coloured by its
nearest current centroid (Euclidean chord distance, as in the solvers). Nothing
is interpolated, and no point data is needed.
"""
import argparse, csv, gzip, json, math, subprocess
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
W, H, FPS, R = 1920, 1080, 30, 6371.0
BG, CARD, DIM = (11, 16, 26), (20, 28, 42), (44, 56, 76)
WHITE, MUTED = (240, 245, 252), (152, 168, 190)
BLUE, ORANGE = (96, 176, 255), (255, 166, 77)
PALETTE = np.array([
    (76, 120, 168), (245, 133, 24), (84, 162, 75), (228, 87, 86), (114, 183, 178),
    (178, 121, 162), (238, 202, 59), (157, 117, 93), (255, 157, 166), (99, 102, 190),
    (158, 202, 233), (140, 190, 90)], np.uint8)
STATES = [('06', 'California'), ('48', 'Texas'), ('12', 'Florida'),
          ('36', 'New York'), ('17', 'Illinois'), ('39', 'Ohio')]
# Published SQL medians from benchmarks/PROTOCOL.md (Census, K=64).
SQL_STOCK_S, SQL_GEO_S, SQL_RAM, SQL_SSE = 12.164, 1.382, 75.93, 6.55

# Video timeline, in seconds. Solver time is identical for both sides at all times.
INTRO, SLOW_END, SLOW_RATE, PAUSE, HOLD, CARD_S = 2.5, 0.60, 0.1, 1.2, 1.5, 6.0


def font(size, bold=False):
    name = 'DejaVuSans-Bold.ttf' if bold else 'DejaVuSans.ttf'
    return ImageFont.truetype('/usr/share/fonts/truetype/dejavu/' + name, size)


def load_trace(path):
    opener = gzip.open if path.suffix == '.gz' else open
    with opener(path, 'rt') as f:
        rows = list(csv.DictReader(f))
    k = max(int(r['cluster']) for r in rows) + 1
    assert len(rows) % k == 0
    times = np.array([float(r['elapsed_s']) for r in rows[::k]])
    events = [r['event'] for r in rows[::k]]
    xyz = np.array([[float(r[c]) for c in 'xyz'] for r in rows]).reshape(-1, k, 3)
    return times, events, xyz


def to_xyz(lon, lat):
    lo, la = np.radians(lon), np.radians(lat)
    return np.stack([R * np.cos(la) * np.cos(lo), R * np.cos(la) * np.sin(lo), R * np.sin(la)], -1)


def lonlat(x):
    return (np.degrees(np.arctan2(x[:, 1], x[:, 0])),
            np.degrees(np.arctan2(x[:, 2], np.hypot(x[:, 0], x[:, 1]))))


class Tile:
    """One enlarged state: its projection, mask and pixel positions on the sphere."""
    SS = 2

    def __init__(self, rings, w, h):
        self.w, self.h = w, h
        pts = np.concatenate([np.array(r) for r in rings])
        # Alaska-free six-state set, so no antimeridian handling is required.
        lo0, la0 = pts.min(0)
        lo1, la1 = pts.max(0)
        c = math.cos(math.radians((la0 + la1) / 2))
        s = min((w - 8) / ((lo1 - lo0) * c), (h - 8) / (la1 - la0))
        ox = (w - (lo1 - lo0) * c * s) / 2
        oy = (h - (la1 - la0) * s) / 2
        self.project = lambda lo, la: (ox + (lo - lo0) * c * s, oy + (la1 - la) * s)
        S = self.SS
        mask = Image.new('L', (w * S, h * S), 0)
        d = ImageDraw.Draw(mask)
        for r in rings:
            x, y = self.project(*np.array(r).T)
            d.polygon(list(zip(x * S, y * S)), fill=255)
        self.mask = np.array(mask) > 0
        yy, xx = np.nonzero(self.mask)
        lon = lo0 + ((xx + .5) / S - ox) / (c * s)
        lat = la1 - ((yy + .5) / S - oy) / s
        p = to_xyz(lon, lat)
        self.origin = p.mean(0)
        self.pix = (p - self.origin).astype(np.float32)

    def draw(self, centres, colours):
        q = (centres - self.origin).astype(np.float32)
        score = 2 * (self.pix @ q.T) - (q * q).sum(1)
        label = np.full(self.mask.shape, -1, np.int16)
        label[self.mask] = score.argmax(1)
        rgb = np.empty(self.mask.shape + (3,), np.uint8)
        rgb[:] = CARD
        rgb[self.mask] = colours[label[self.mask]]
        edge = np.zeros(self.mask.shape, bool)
        for axis in (0, 1):
            diff = np.diff(label, axis=axis) != 0
            pad = [(0, 0), (0, 0)]
            pad[axis] = (0, 1)
            edge |= np.pad(diff, pad)
            pad[axis] = (1, 0)
            edge |= np.pad(diff, pad)
        rgb[edge & self.mask] = BG
        im = Image.fromarray(rgb).resize((self.w, self.h), Image.LANCZOS)
        # Draw a dot for each centroid that lies inside this state.
        lon, lat = lonlat(centres)
        x, y = self.project(lon, lat)
        over = Image.new('RGBA', (self.w * 3, self.h * 3), (0, 0, 0, 0))
        d = ImageDraw.Draw(over)
        for u, v in zip(x, y):
            iu, iv = int(u * self.SS), int(v * self.SS)
            if 0 <= iu < self.mask.shape[1] and 0 <= iv < self.mask.shape[0] and self.mask[iv, iu]:
                d.ellipse((u * 3 - 17, v * 3 - 17, u * 3 + 17, v * 3 + 17), fill=BG + (255,))
                d.ellipse((u * 3 - 11, v * 3 - 11, u * 3 + 11, v * 3 + 11), fill=WHITE + (255,))
        over = over.resize((self.w, self.h), Image.LANCZOS)
        im.paste(over, (0, 0), over)
        return im


def colour_clusters(centres):
    """Greedy colouring so that neighbouring centroids get different colours."""
    d = ((centres[:, None] - centres[None]) ** 2).sum(-1)
    chosen = np.full(len(centres), -1)
    for i in range(len(centres)):
        near = [j for j in np.argsort(d[i])[1:10] if chosen[j] >= 0]
        used = [chosen[j] for j in near]
        counts = [(used.count(c), int((chosen == c).sum()), c) for c in range(len(PALETTE))]
        chosen[i] = min(counts)[2]
    return PALETTE[chosen]


def text(d, xy, s, size, fill=WHITE, bold=False, anchor='la'):
    d.text(xy, s, font=font(size, bold), fill=fill, anchor=anchor)


def clock(v):
    """Map video time to (solver time, speed label)."""
    slow = SLOW_END / SLOW_RATE
    if v < INTRO:
        return 0.0, ''
    v -= INTRO
    if v < slow:
        return v * SLOW_RATE, 'SLOW MOTION  0.1\u00d7'
    v -= slow
    if v < PAUSE:
        return SLOW_END, 'PAUSED'
    return SLOW_END + (v - PAUSE), 'REAL TIME  1\u00d7'


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--trace', type=Path, default=ROOT / 'demo/traces')
    ap.add_argument('--out', type=Path, default=ROOT / 'assets')
    a = ap.parse_args()
    traces = []
    for name in ('lloyd', 'grouped'):
        p = a.trace / (name + '.csv')
        traces.append(load_trace(p if p.exists() else p.with_suffix('.csv.gz')))
    assert np.array_equal(traces[0][2][0], traces[1][2][0]), 'initialization mismatch'
    ends = [t[0][-1] for t in traces]
    end = max(ends)
    colours = colour_clusters(traces[0][2][0])
    rings = json.loads((ROOT / 'demo/states.json').read_text())
    tw, th = 300, 330
    tiles = [Tile(rings[code], tw, th) for code, _ in STATES]
    cache = {}

    def panel(j, idx):
        if (j, idx) not in cache:
            im = Image.new('RGB', (912, 736), CARD)
            d = ImageDraw.Draw(im)
            for n, (tile, (_, name)) in enumerate(zip(tiles, STATES)):
                x, y = 6 + (n % 3) * tw, 6 + (n // 3) * 364
                im.paste(tile.draw(traces[j][2][idx], colours), (x, y))
                text(d, (x + tw // 2, y + th + 2), name, 24, MUTED, anchor='ma')
            cache[(j, idx)] = im
        return cache[(j, idx)]

    def race(v):
        t, speed = clock(v)
        t = min(t, end)
        im = Image.new('RGB', (W, H), BG)
        d = ImageDraw.Draw(im)
        text(d, (40, 28), '1.8 million Census blocks, 64 clusters', 46, bold=True)
        text(d, (40, 88), 'Same data, same starting centroids, same clock', 30, MUTED)
        text(d, (1880, 24), f'{t:.2f} s', 64, bold=True, anchor='ra')
        text(d, (1880, 100), speed or 'READY', 26, MUTED, True, 'ra')
        for j, (title, col) in enumerate((('PostGIS Lloyd core', BLUE), ('GeoMeans', ORANGE))):
            x0 = 32 + j * 944
            times, events, _ = traces[j]
            done = t >= times[-1]
            idx = max(0, int(np.searchsorted(times, t, side='right')) - 1)
            d.rounded_rectangle((x0, 140, x0 + 912, 952), 18, fill=CARD)
            text(d, (x0 + 24, 156), title, 40, col, True)
            if v < INTRO or t < times[0]:
                status = 'choosing start points'
            elif done:
                status = f'DONE in {times[-1]:.2f} s'
            elif j == 0 and idx == 0:
                status = 'starting points'
            elif j == 0:
                status = f'iteration {idx}'
            else:
                status = 'mini-batch updates'
            text(d, (x0 + 888, 162), status, 32, col if done else WHITE, done, 'ra')
            im.paste(panel(j, idx).crop((8, 0, 904, 736)), (x0 + 8, 208))
            d.rounded_rectangle((x0, 140, x0 + 912, 952), 18,
                                outline=col if done else DIM, width=5 if done else 2)
        # Race bars share one time scale.
        for j, (name, col) in enumerate((('PostGIS Lloyd', BLUE), ('GeoMeans', ORANGE))):
            y = 978 + j * 46
            text(d, (40, y + 14), name, 28, col, True, 'lm')
            d.rounded_rectangle((300, y, 1740, y + 28), 8, fill=CARD)
            length = 1440 * min(t, ends[j]) / end
            if length > 1:
                d.rounded_rectangle((300, y, 300 + max(length, 16), y + 28), 8, fill=col)
            text(d, (1880, y + 14), f'{min(t, ends[j]):.2f} s', 28, WHITE, True, 'rm')
        return im

    def card():
        im = Image.new('RGB', (W, H), BG)
        d = ImageDraw.Draw(im)
        text(d, (960, 100), 'The full SQL query in PostgreSQL', 58, bold=True, anchor='ma')
        text(d, (960, 184), '1,844,502 Census blocks, K = 64, median of 5 runs', 34, MUTED, anchor='ma')
        for j, (name, secs, col) in enumerate((('PostGIS', SQL_STOCK_S, BLUE), ('GeoMeans', SQL_GEO_S, ORANGE))):
            y = 300 + j * 130
            text(d, (130, y + 40), name, 46, col, True, 'lm')
            length = 1150 * secs / SQL_STOCK_S
            d.rounded_rectangle((430, y, 430 + length, y + 80), 12, fill=col)
            text(d, (430 + length + 28, y + 40), f'{secs:.2f} s', 46, WHITE, True, 'lm')
        for j, (big, small) in enumerate(((f'{SQL_STOCK_S / SQL_GEO_S:.1f}\u00d7', 'faster'),
                                          (f'{SQL_RAM:.0f}%', 'less peak memory'),
                                          (f'{SQL_SSE:.2f}%', 'lower weighted SSE'))):
            x = 360 + j * 600
            text(d, (x, 610), big, 130, ORANGE, True, 'ma')
            text(d, (x, 775), small, 36, WHITE, anchor='ma')
        for j, line in enumerate((
                'These SQL results were measured separately from the animation.',
                'The animation is an instrumented standalone replay of both solvers, not stock PostgreSQL.',
                'Land is coloured by nearest centroid. States are enlarged and not to relative scale.')):
            text(d, (960, 920 + j * 42), line, 26, MUTED, anchor='ma')
        return im

    race_len = INTRO + SLOW_END / SLOW_RATE + PAUSE + (end - SLOW_END) + HOLD
    total = race_len + CARD_S
    end_card = card()
    a.out.mkdir(parents=True, exist_ok=True)
    mp4 = a.out / 'comparison.mp4'
    enc = subprocess.Popen(
        ['ffmpeg', '-loglevel', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgb24',
         '-s', f'{W}x{H}', '-r', str(FPS), '-i', '-', '-c:v', 'libx264', '-preset', 'slow',
         '-crf', '20', '-pix_fmt', 'yuv420p', '-movflags', '+faststart', str(mp4)],
        stdin=subprocess.PIPE)
    for i in range(int(math.ceil(total * FPS))):
        v = i / FPS
        if v < race_len:
            frame = race(v)
        else:
            frame = Image.blend(race(race_len), end_card, min(1.0, (v - race_len) / 0.4))
        enc.stdin.write(frame.tobytes())
    enc.stdin.close()
    if enc.wait():
        raise SystemExit('ffmpeg failed')
    # README GIF, derived from the finished MP4.
    vf = 'fps=10,scale=960:-1:flags=lanczos'
    subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', str(mp4), '-filter_complex',
                    vf + ',split[a][b];[a]palettegen=max_colors=96:stats_mode=diff[p];'
                    '[b][p]paletteuse=dither=none:diff_mode=rectangle',
                    '-loop', '0', str(a.out / 'comparison.gif')], check=True)
    race(race_len).save(a.out / 'comparison-final.png')
    print(f'video {total:.1f}s; solver times {[round(float(e), 3) for e in ends]}')


if __name__ == '__main__':
    main()
