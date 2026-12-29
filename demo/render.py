"""Render a shared-clock replay of the published, instrumented solver traces.

Only recorded centroid positions are used. The connecting trails show successive
recorded locations, not interpolated solver states. Texas and California are
enlarged views of the full six-state Census run.
"""
import argparse
import csv
import gzip
import json
import math
import subprocess
from functools import lru_cache
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
W, H, FPS, R = 1440, 900, 24, 6371.0
BG = (10, 16, 26)
PANEL = (17, 27, 41)
MAP = (20, 32, 47)
LINE = (41, 59, 79)
WHITE, MUTED = (237, 244, 252), (153, 174, 198)
BLUE, ORANGE, GREEN = (104, 184, 255), (255, 172, 81), (101, 219, 177)
PALETTE = np.array([
    (76, 120, 168), (216, 127, 56), (84, 153, 105), (203, 85, 84),
    (96, 165, 169), (168, 110, 162), (210, 177, 65), (155, 115, 91),
    (232, 145, 158), (99, 102, 190), (116, 177, 218), (140, 177, 90)
], np.uint8)
FOCUS = [('48', 'Texas'), ('06', 'California')]
HOLD, CARD_SECONDS = 0.65, 2.7


@lru_cache(maxsize=None)
def font(size, bold=False):
    name = 'DejaVuSans-Bold.ttf' if bold else 'DejaVuSans.ttf'
    return ImageFont.truetype('/usr/share/fonts/truetype/dejavu/' + name, size)


def text(d, xy, s, size, fill=WHITE, bold=False, anchor='la'):
    d.text(xy, s, font=font(size, bold), fill=fill, anchor=anchor)


def load_trace(path):
    opener = gzip.open if path.suffix == '.gz' else open
    with opener(path, 'rt') as f:
        rows = list(csv.DictReader(f))
    k = max(int(r['cluster']) for r in rows) + 1
    assert len(rows) % k == 0
    times = np.array([float(r['elapsed_s']) for r in rows[::k]])
    events = [r['event'] for r in rows[::k]]
    xyz = np.array([[float(r[c]) for c in 'xyz'] for r in rows]).reshape(-1, k, 3)
    assert np.all(np.diff(times) >= 0) and np.isfinite(xyz).all()
    return times, events, xyz


def to_xyz(lon, lat):
    lo, la = np.radians(lon), np.radians(lat)
    return np.stack([R * np.cos(la) * np.cos(lo), R * np.cos(la) * np.sin(lo), R * np.sin(la)], -1)


def lonlat(x):
    return (np.degrees(np.arctan2(x[:, 1], x[:, 0])),
            np.degrees(np.arctan2(x[:, 2], np.hypot(x[:, 0], x[:, 1]))))


class Tile:
    SS = 2

    def __init__(self, rings, w, h):
        self.w, self.h = w, h
        pts = np.concatenate([np.array(r) for r in rings])
        lo0, la0 = pts.min(0)
        lo1, la1 = pts.max(0)
        c = math.cos(math.radians((la0 + la1) / 2))
        s = min((w - 18) / ((lo1 - lo0) * c), (h - 18) / (la1 - la0))
        ox = (w - (lo1 - lo0) * c * s) / 2
        oy = (h - (la1 - la0) * s) / 2
        self.project = lambda lo, la: (ox + (lo - lo0) * c * s, oy + (la1 - la) * s)
        S = self.SS
        mask = Image.new('L', (w * S, h * S), 0)
        d = ImageDraw.Draw(mask)
        for ring in rings:
            x, y = self.project(*np.array(ring).T)
            d.polygon(list(zip(x * S, y * S)), fill=255)
        self.mask = np.array(mask) > 0
        yy, xx = np.nonzero(self.mask)
        lon = lo0 + ((xx + .5) / S - ox) / (c * s)
        lat = la1 - ((yy + .5) / S - oy) / s
        p = to_xyz(lon, lat)
        self.origin = p.mean(0)
        self.pix = (p - self.origin).astype(np.float32)

    def inside(self, u, v):
        x, y = int(u * self.SS), int(v * self.SS)
        return (0 <= x < self.mask.shape[1] and 0 <= y < self.mask.shape[0]
                and self.mask[y, x])

    def draw(self, history, colours, accent, active):
        centres = history[-1]
        q = (centres - self.origin).astype(np.float32)
        score = 2 * (self.pix @ q.T) - (q * q).sum(1)
        label = np.full(self.mask.shape, -1, np.int16)
        label[self.mask] = score.argmax(1)
        rgb = np.empty(self.mask.shape + (3,), np.uint8)
        rgb[:] = MAP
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
        im = Image.fromarray(rgb).resize((self.w, self.h), Image.Resampling.LANCZOS)
        xy = np.array([np.stack(self.project(*lonlat(c)), axis=-1) for c in history])
        over = Image.new('RGBA', (self.w * 3, self.h * 3), (0, 0, 0, 0))
        d = ImageDraw.Draw(over)
        # Draw only the most visible recorded trails, and only within this tile.
        # Every vertex is an actual recorded centroid location.
        lengths = np.linalg.norm(np.diff(xy, axis=0), axis=-1).sum(0)
        visible = [i for i in np.argsort(lengths)[::-1] if
                   self.inside(*xy[-1, i]) and lengths[i] >= 2.5]
        hot = []
        if active and len(history) > 1:
            step = np.linalg.norm(history[-1] - history[-2], axis=1)
            hot = [i for i in np.argsort(step)[::-1] if step[i] > 0
                   and self.inside(*xy[-1, i])][:2]
        if active:
            for i in visible[:6]:
                pts = [tuple(p * 3) for p in xy[:, i]]
                if all(self.inside(*p) for p in xy[:, i]):
                    d.line(pts, fill=BG + (245,), width=11, joint='curve')
                    d.line(pts, fill=WHITE + (235,), width=5, joint='curve')
                    u, v = pts[0]
                    d.ellipse((u-8, v-8, u+8, v+8), outline=WHITE+(245,), width=3)
        for i, (u, v) in enumerate(xy[-1]):
            if not self.inside(u, v):
                continue
            u, v = u * 3, v * 3
            if active and i in hot:
                d.ellipse((u-25, v-25, u+25, v+25), outline=BG+(255,), width=7)
                d.ellipse((u-25, v-25, u+25, v+25), outline=accent+(255,), width=4)
            d.ellipse((u-11, v-11, u+11, v+11), fill=BG+(255,))
            d.ellipse((u-7, v-7, u+7, v+7), fill=WHITE+(255,))
        over = over.resize(im.size, Image.Resampling.LANCZOS)
        im.paste(over, (0, 0), over)
        return im


def colour_clusters(centres):
    d = ((centres[:, None] - centres[None]) ** 2).sum(-1)
    chosen = np.full(len(centres), -1)
    for i in range(len(centres)):
        near = [j for j in np.argsort(d[i])[1:10] if chosen[j] >= 0]
        used = [chosen[j] for j in near]
        chosen[i] = min((used.count(c), int((chosen == c).sum()), c)
                        for c in range(len(PALETTE)))[2]
    return PALETTE[chosen]


def timeline(ends, geo_init):
    """Shared piecewise-linear clock, with the busy opening expanded and
    the finishing tail compressed. Each knot is (solver time, video time).
    """
    end, geo_end = max(ends), ends[1]
    # Scale the knots for new traces while retaining a short, monotonic replay.
    # The published trace has 0.168 s init, 0.580 s GeoMeans done, 8.481 s Lloyd done.
    assert geo_end < end
    return np.array([0., geo_init, geo_end, geo_end + .28*(end-geo_end),
                     geo_end + .73*(end-geo_end), end]), np.array([0., .30, 3.0, 6.5, 10.0, 11.0])


def shift_label(km):
    if km >= 1:
        return f'{km:.1f} km'
    if km >= .001:
        return f'{km * 1000:.0f} m'
    if km > 0:
        return f'{km * 1000:.1f} m'
    return '0 m'


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--trace', type=Path, default=ROOT / 'demo/traces')
    ap.add_argument('--out', type=Path, default=ROOT / 'assets')
    ap.add_argument('--preview', action='store_true', help='Render a few diagnostic stills only.')
    a = ap.parse_args()
    traces = []
    for name in ('lloyd', 'grouped'):
        p = a.trace / (name + '.csv')
        traces.append(load_trace(p if p.exists() else p.with_suffix('.csv.gz')))
    assert np.array_equal(traces[0][2][0], traces[1][2][0]), 'initialization mismatch'
    ends = [float(t[0][-1]) for t in traces]
    end = max(ends)
    knots, vknots = timeline(ends, traces[1][0][0])
    colours = colour_clusters(traces[0][2][0])
    shifts = [np.r_[0., np.linalg.norm(np.diff(tr[2], axis=0), axis=-1).max(1)] for tr in traces]
    rings = json.loads((ROOT / 'demo/states.json').read_text())
    tiles = [Tile(rings[code], 318, 355) for code, _ in FOCUS]
    cache = {}

    def map_panel(j, idx, done):
        key = (j, idx, done)
        if key not in cache:
            tr = traces[j][2]
            history = tr[max(0, idx - (3 if j == 0 else 7)):idx+1]
            if done:
                history = history[-1:]
            col = (BLUE, ORANGE)[j]
            im = Image.new('RGB', (660, 355), PANEL)
            for n, tile in enumerate(tiles):
                im.paste(tile.draw(history, colours, col, not done and idx > 0), (n * 330, 0))
            cache[key] = im
        return cache[key]

    def chart(d, x, y, j, idx, col):
        # Per-capture horizontal axis; log distance vertical axis.
        vals = shifts[j]
        left, right, top, bottom = x + 58, x + 628, y, y + 51
        for val, label in ((100, '100 km'), (1, '1 km'), (.01, '≤10 m')):
            yy = bottom - (math.log10(val) + 2) / 4.5 * (bottom-top)
            d.line((left, yy, right, yy), fill=LINE, width=1)
            text(d, (left-7, yy), label, 13, MUTED, anchor='rm')
        if idx > 0:
            points = [(left + i / (len(vals)-1) * (right-left),
                       bottom - (math.log10(max(float(vals[i]), .01)) + 2) / 4.5 * (bottom-top))
                      for i in range(1, idx+1)]
            if len(points) > 1:
                d.line(points, fill=col, width=3, joint='curve')
            u, v = points[-1]
            d.ellipse((u-4,v-4,u+4,v+4), fill=col)

    def race(v):
        t = float(np.interp(min(v, vknots[-1]), vknots, knots))
        im = Image.new('RGB', (W, H), BG)
        d = ImageDraw.Draw(im)
        text(d, (32, 18), '1.84M Census blocks  /  64 clusters', 36, bold=True)
        text(d, (34, 66), 'Identical starting centroids  •  Recorded solver replay', 22, MUTED)
        text(d, (1408, 13), f'{t:05.2f} s', 43, bold=True, anchor='ra')
        pace = 'TIME-REMAPPED' if v < vknots[-1] else 'BOTH COMPLETE'
        text(d, (1408, 69), pace, 17, MUTED, True, 'ra')
        for j, (title, col) in enumerate((('PostGIS Lloyd core', BLUE), ('GeoMeans', ORANGE))):
            x = 26 + j*706
            times, events, _ = traces[j]
            done = t >= ends[j] - 1e-8
            idx = max(0, int(np.searchsorted(times, t, side='right')) - 1)
            if done:
                idx = len(times) - 1
            d.rounded_rectangle((x, 112, x+682, 747), radius=16, fill=PANEL,
                                outline=col if done else LINE, width=3 if done else 1)
            text(d, (x+17, 125), title, 31, col, True)
            badge = f'DONE  {ends[j]:.2f} s' if done else ('INITIALIZING' if t<times[0] else 'RUNNING')
            badge_w = int(d.textlength(badge, font=font(19, True)))+25
            bx = x+665-badge_w
            d.rounded_rectangle((bx, 128, x+665, 161), 8,
                                fill=(35, 69, 62) if done else (30, 48, 67))
            text(d, (x+653, 133), badge, 19, GREEN if done else col, True, 'ra')
            if t < times[0]:
                status = 'Shared initial centroids (preview)'
            elif idx == 0:
                status = 'Initial centroids'
            elif j == 0:
                status = f'Iteration {min(idx, sum(e=="iteration" for e in events))}'
            else:
                status = f'Recorded update {idx}/{len(times)-1}'
            text(d, (x+17, 170), status, 19, MUTED)
            panel = map_panel(j, idx, done)
            im.paste(panel, (x+17, 200))
            for n, (_, name) in enumerate(FOCUS):
                text(d, (x+17+n*330+159, 560), name, 21, WHITE, True, 'ma')

            text(d, (x+19, 600), 'MAX CENTROID SHIFT', 16, MUTED, True)
            value = '—' if idx == 0 else shift_label(float(shifts[j][idx]))
            text(d, (x+19, 620), value, 35, col, True)
            text(d, (x+663, 602), 'Across all 64 centres', 17, MUTED, anchor='ra')
            text(d, (x+663, 629), 'Since previous recorded state', 17, MUTED, anchor='ra')
            chart(d, x+18, 677, j, idx, col)

        # True elapsed-time bars, not animation progress bars.
        for j, (name, col) in enumerate((('Lloyd', BLUE), ('GeoMeans', ORANGE))):
            y = 767+j*29
            text(d, (35, y+10), name, 19, col, True, 'lm')
            left, right = 164, 1238
            d.rounded_rectangle((left, y, right, y+17), 7, fill=LINE)
            length = (right-left) * min(t, ends[j])/end
            if length >= 1:
                d.rounded_rectangle((left, y, left+max(3,length), y+17), 7, fill=col)
            text(d, (1402, y+9), f'{min(t,ends[j]):.2f} s', 20, WHITE, True, 'rm')
        text(d, (34, 836), 'Texas and California shown; all six states used. Trails connect recordings; rings mark moving centroids.', 18, MUTED)
        text(d, (34, 864), 'Shift charts: log distance per captured update. Shared clock is time-remapped; SQL timings are separate.', 17, MUTED)
        return im

    with (ROOT / 'benchmarks/results/compatibility_final/summary.csv').open(newline='') as f:
        row = next(r for r in csv.DictReader(f) if r['case'] == 'census_weighted64')
    stock, geo = float(row['stock_ms']) / 1000, float(row['geomeans_ms']) / 1000
    speedup, memory, sse = (float(row[key]) for key in
                           ('speedup','peak_reduction_pct','sse_reduction_pct'))

    def card():
        im = Image.new('RGB', (W, H), BG)
        d = ImageDraw.Draw(im)
        text(d, (720, 44), 'The full PostgreSQL query', 46, bold=True, anchor='ma')
        text(d, (720, 107), '1,844,502 Census blocks  •  K = 64  •  Median of 3 paired runs', 24, MUTED, anchor='ma')
        for j, (name, secs, col) in enumerate((('PostGIS', stock, BLUE), ('GeoMeans', geo, ORANGE))):
            y = 200+j*105
            text(d, (64, y+33), name, 31, col, True, 'lm')
            left, right = 294, 1185
            d.rounded_rectangle((left, y, right, y+62), 10, fill=PANEL)
            length = (right-left)*secs/stock
            d.rounded_rectangle((left, y, left+length, y+62), 10, fill=col)
            text(d, (left+length+17, y+31), f'{secs:.3f} s', 30, WHITE, True, 'lm')
        for j, (value, label) in enumerate(((f'{speedup:.2f}×', 'speedup'),
                                             (f'{memory:.2f}%', 'less peak memory'),
                                             (f'{sse:.2f}%', 'lower weighted SSE'))):
            x = 32+j*466
            d.rounded_rectangle((x, 466, x+444, 695), 16, fill=PANEL, outline=LINE, width=1)
            text(d, (x+222, 504), value, 67, ORANGE, True, 'ma')
            text(d, (x+222, 613), label, 27, WHITE, anchor='ma')
        text(d, (720, 773), 'Measured separately from the instrumented standalone solver replay.', 22, MUTED, anchor='ma')
        text(d, (720, 811), 'Unmodified PostGIS 3.5.2  •  PostgreSQL 17.12  •  Full result materialization', 20, MUTED, anchor='ma')
        return im

    race_len = vknots[-1] + HOLD
    a.out.mkdir(parents=True, exist_ok=True)
    end_card = card()
    if a.preview:
        for i, v in enumerate((0., 2.2, 4.1, 6.4, 9.1, 11.2)):
            race(v).save(a.out / f'preview-{i}.png')
        end_card.save(a.out / 'preview-card.png')
        return

    mp4 = a.out / 'comparison.mp4'
    enc = subprocess.Popen(
        ['ffmpeg', '-loglevel', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgb24',
         '-s', f'{W}x{H}', '-r', str(FPS), '-i', '-', '-an', '-c:v', 'libx264',
         '-preset', 'medium', '-crf', '24', '-pix_fmt', 'yuv420p', '-movflags', '+faststart',
         str(mp4)], stdin=subprocess.PIPE)
    # Render only 12 distinct frames per second; repeat each twice for the MP4.
    for i in range(math.ceil((race_len + CARD_SECONDS)*12)):
        v = i/12
        frame = race(v) if v < race_len else end_card
        data = frame.tobytes()
        enc.stdin.write(data)
        enc.stdin.write(data)
    enc.stdin.close()
    if enc.wait():
        raise SystemExit('ffmpeg failed')
    subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', str(mp4), '-filter_complex',
                    'fps=12,scale=960:-1:flags=lanczos,split[a][b];'
                    '[a]palettegen=max_colors=96:stats_mode=diff[p];'
                    '[b][p]paletteuse=dither=none:diff_mode=rectangle',
                    '-loop', '0', str(a.out / 'comparison.gif')], check=True)
    race(race_len).save(a.out / 'comparison-final.png', optimize=True)
    print(f'Video {race_len+CARD_SECONDS:.2f}s; solver times {ends}')


if __name__ == '__main__':
    main()
