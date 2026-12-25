#!/usr/bin/env python3
"""Render the expanded SQL benchmark medians, not a simulated solver trace.

Requires Pillow and ffmpeg. Run from the repository root:
    python demo/benchmark_replay.py
"""
import csv
from pathlib import Path
import subprocess
from functools import lru_cache

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "benchmarks/results/compatibility_final/summary.csv"
ASSETS = ROOT / "assets"
ASSETS.mkdir(exist_ok=True)
BG = "#0c131e"
PANEL = "#131f2d"
EDGE = "#26384b"
TEXT = "#f1f5f9"
MUTED = "#9eafc1"
BLUE = "#60baff"
ORANGE = "#ffab56"
GREEN = "#77d6b4"
TRACK = "#29394a"

@lru_cache(maxsize=None)
def font(size, bold=False, mono=False):
    names = [
        "/usr/share/fonts/truetype/artifacts/dm-mono/DMMono_400Regular.ttf" if mono else
        "/usr/share/fonts/truetype/artifacts/dm-sans/DMSans_700Bold.ttf" if bold else
        "/usr/share/fonts/truetype/artifacts/dm-sans/DMSans_400Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf" if mono else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    ]
    for name in names:
        if Path(name).exists():
            return ImageFont.truetype(name, size)
    return ImageFont.load_default(size=size)

def txt(d, xy, value, size=24, color=TEXT, bold=False, mono=False, anchor="lt"):
    d.text(xy, str(value), font=font(size, bold, mono), fill=color, anchor=anchor)

def box(d, bounds, fill=PANEL, outline=EDGE, radius=16):
    d.rounded_rectangle(bounds, radius=radius, fill=fill, outline=outline, width=1)

def bar(d, x, y, width, height, frac, color):
    d.rounded_rectangle((x, y, x+width, y+height), radius=height//2, fill=TRACK)
    length = min(width, max(0, round(width*frac)))
    if length > height:
        d.rounded_rectangle((x, y, x+length, y+height), radius=height//2, fill=color)
    elif length:
        d.rectangle((x, y, x+length, y+height), fill=color)

def load_data():
    with SOURCE.open(newline="") as f:
        data = {}
        for row in csv.DictReader(f):
            data[row["case"]] = {
                key: float(value) if key not in {"case", "candidate_plan"} else value
                for key, value in row.items()
            }
    assert len(data) == 18
    return data

DATA = load_data()
SCENES = [
    ("census_weighted64", "US Census", "Weighted 3D points • K = 64", "All eligible blocks across six states"),
    ("stored_xy", "Stored 2D points", "Unweighted points • K = 64", "Full GeoNames-derived fixture"),
    ("stored_polygon", "Stored 2D polygons", "2D geometry centroids • K = 64", "Full GeoNames-derived fixture"),
    ("mixed_missing", "Mixed geometries", "Points, other geometries, null and empty • K = 64", "Full GeoNames-derived fixture"),
    ("radius", "Radius-constrained clustering", "Initial K = 64 • cap = 1,200 km", "Both methods returned 180 clusters"),
    ("partitioned", "Partitioned SQL window", "8 partitions • K = 8 per partition", "Marginal gain; one paired run was slower"),
]
W, H = 1200, 680
FPS = 20
SCENE_SECONDS = 3.9
RACE_SECONDS = 2.35

def replay_frame(index, t):
    key, title, sub, note = SCENES[index]
    r = DATA[key]
    stock, geo = r["stock_ms"]/1000, r["geomeans_ms"]/1000
    total = max(stock, geo)
    elapsed = total * min(1., max(0., (t-.18)/RACE_SECONDS))
    done = elapsed >= total - 1e-9
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    txt(d, (42, 27), "GeoMeans", 31, bold=True)
    txt(d, (238, 34), "SQL benchmark replay", 23, MUTED)
    txt(d, (1158, 31), "6 of 18 workloads  /  54 paired runs", 19, MUTED, anchor="rt")
    # Navigation strip shows which of the six measured cases is on screen.
    labels = ["Census", "2D points", "Polygons", "Mixed", "Radius", "Partitions"]
    for i, label in enumerate(labels):
        x = 42+i*186
        d.line((x,74,x+174,74), fill=ORANGE if i==index else EDGE, width=3)
        txt(d,(x,85),label,17,ORANGE if i==index else MUTED,bold=i==index)
    txt(d, (42, 125), title, 41, bold=True)
    txt(d, (44, 178), f"{int(r['rows']):,} rows  •  {sub}", 22, MUTED)
    box(d, (42, 222, 802, 562))
    txt(d,(66,241),"Elapsed SQL time",23,bold=True)
    txt(d,(777,245),f"{elapsed:05.2f} s",26,mono=True,anchor="rt")
    bx,bw=67,708
    for y, name, duration, color in ((299,"Stock PostGIS",stock,BLUE),(415,"GeoMeans",geo,ORANGE)):
        txt(d,(bx,y),name,25,color,bold=True)
        completed=elapsed>=duration-1e-9
        shown=min(elapsed,duration)
        txt(d,(bx+bw,y),f"{shown:.3f} s"+("  DONE" if completed else ""),24,color,mono=True,anchor="rt")
        bar(d,bx,y+41,bw,19,min(elapsed,duration)/total,color)
        if completed and duration<total:
            xpos=bx+bw*duration/total
            d.line((xpos,y+35,xpos,y+65),fill=color,width=2)
    for j in range(5):
        x=bx+bw*j/4
        d.line((x,493,x,500),fill=MUTED,width=1)
        txt(d,(x,508),f"{total*j/4:.2f}",16,MUTED,mono=True,anchor="mt")
    txt(d,(bx,539),"Shared measured time axis (seconds)",17,MUTED)

    box(d,(820,222,1158,562))
    txt(d,(845,243),"Median speedup",19,MUTED)
    if done:
        txt(d,(845,275),f"{r['speedup']:.2f}×",55,ORANGE,bold=True)
    else:
        txt(d,(845,282),"—",44,MUTED,bold=True)
    d.line((845,344,1134,344),fill=EDGE,width=1)
    txt(d,(845,362),"Peak backend RAM",19,MUTED)
    txt(d,(845,388),f"{r['peak_reduction_pct']:.2f}% less",29,GREEN,bold=True)
    txt(d,(845,424),f"{r['stock_peak_kib']/1024:.1f} to {r['geo_peak_kib']/1024:.1f} MiB",18,TEXT,mono=True)
    d.line((845,454,1134,454),fill=EDGE,width=1)
    txt(d,(845,471),"Weighted SSE",19,MUTED)
    txt(d,(845,498),f"{r['sse_reduction_pct']:.2f}% lower",29,GREEN,bold=True)
    txt(d,(42,582),note,22,TEXT,bold=True)
    txt(d,(42,619),"Recorded medians • replay speed varies by case • elapsed time, not solver progress",18,MUTED)
    txt(d,(42,646),"PostgreSQL 17.12 / PostGIS 3.5.2 • full SQL result materialization • 3 paired runs per case",17,MUTED)
    return im

LABELS = {
    "census_weighted64":"Census weighted (K=64)",
    "geo_weighted64":"GeoNames weighted (K=64)",
    "geo_weighted128":"GeoNames weighted (K=128)",
    "stored_xy":"Stored 2D points",
    "stored_polygon":"Stored 2D polygons",
    "stored_line3d":"Stored 3D lines",
    "mixed_missing":"Mixed / null / empty",
    "descending":"Descending order",
    "unordered":"Unordered scan",
    "k1":"Single cluster (K=1)",
    "xy":"2D point expression",
    "xyz":"3D point expression",
    "xym":"Weighted 2D expression",
    "polygon2d":"2D polygon expression",
    "line3d":"3D line expression",
    "joined":"Joined input",
    "radius":"1,200 km radius cap",
    "partitioned":"Partitioned window",
}

def matrix():
    w,h=1200,1160
    im=Image.new("RGB",(w,h),BG)
    d=ImageDraw.Draw(im)
    txt(d,(42,30),"18 SQL workloads",43,bold=True)
    txt(d,(42,86),"Median results against unmodified PostGIS  •  54 paired runs",23,MUTED)
    cols=[(378,184,22),(664,150,100),(940,120,30)]
    for x, title in ((378,"Speedup"),(664,"Peak RAM saved"),(940,"SSE reduction")):
        txt(d,(x,147),title,20,TEXT,bold=True)
    for x,label in ((378,"0–22×"),(664,"0–100%"),(940,"0–30%")):
        txt(d,(x,172),label,15,MUTED)
    y=205
    for plan, heading in (("fused","Compact executor"),("window","General window path")):
        txt(d,(42,y),heading,23,ORANGE,bold=True)
        y+=38
        cases=sorted((k for k in LABELS if DATA[k]["candidate_plan"]==plan),key=lambda k:DATA[k]["speedup"],reverse=True)
        for key in cases:
            r=DATA[key]
            d.rounded_rectangle((36,y-6,1166,y+34),radius=7,fill=PANEL)
            txt(d,(49,y+3),LABELS[key],19,TEXT)
            vals=[r["speedup"],r["peak_reduction_pct"],r["sse_reduction_pct"]]
            for (x,width,maximum),value,color in zip(cols,vals,[ORANGE,BLUE,GREEN]):
                bar(d,x,y+9,width,13,value/maximum,color)
            txt(d,(642,y+3),f"{vals[0]:.2f}×",19,TEXT,mono=True,anchor="rt")
            txt(d,(900,y+3),f"{vals[1]:.2f}%",19,TEXT,mono=True,anchor="rt")
            txt(d,(1151,y+3),f"{vals[2]:.2f}%",19,TEXT,mono=True,anchor="rt")
            y+=42
        y+=13
    txt(d,(42,y+2),"All 18 median latencies and peak RAM values decreased; SSE decreased in 17 and tied for K=1.",18,TEXT)
    txt(d,(42,y+28),"Partitioned latency gain is marginal. Polygon, line and mixed fixtures are derived from GeoNames.",17,MUTED)
    txt(d,(42,y+54),"Peak RAM = backend VmHWM. SSE is a clustering objective, not ground-truth accuracy.",17,MUTED)
    return im

def main():
    matrix().save(ASSETS/"benchmark-matrix.png", optimize=True)
    replay_frame(0,SCENE_SECONDS-.05).save(ASSETS/"benchmark-replay-cover.png", optimize=True)
    mp4=ASSETS/"benchmark-replay.mp4"
    gif=ASSETS/"benchmark-replay.gif"
    proc=subprocess.Popen(["ffmpeg","-y","-v","error","-f","rawvideo","-pix_fmt","rgb24","-s",f"{W}x{H}",
        "-r",str(FPS),"-i","-","-an","-c:v","libx264","-crf","22","-pix_fmt","yuv420p",
        "-movflags","+faststart",str(mp4)],stdin=subprocess.PIPE)
    # Quantize original rendered frames directly, rather than using decoded
    # video frames whose compression noise prevents efficient GIF deltas.
    gif_size=(1000,round(H*1000/W))
    palette=replay_frame(0,SCENE_SECONDS-.05).resize(gif_size,Image.Resampling.LANCZOS).quantize(colors=96)
    frames=[]
    for i in range(len(SCENES)):
        for n in range(round(SCENE_SECONDS*FPS)):
            frame=replay_frame(i,n/FPS)
            proc.stdin.write(frame.tobytes())
            if n%2==0:
                frames.append(frame.resize(gif_size,Image.Resampling.LANCZOS).quantize(palette=palette,dither=Image.Dither.NONE))
    proc.stdin.close()
    if proc.wait()!=0:
        raise RuntimeError("MP4 encoding failed")
    frames[0].save(gif,save_all=True,append_images=frames[1:],duration=100,loop=0,optimize=True,disposal=1)

if __name__ == "__main__":
    main()
