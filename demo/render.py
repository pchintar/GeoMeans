"""Render two real instrumented solver traces on a shared elapsed-time axis."""
import argparse, csv, colorsys, math, subprocess, tempfile
from pathlib import Path
import numpy as np
from PIL import Image,ImageDraw,ImageFont
ROOT=Path(__file__).resolve().parents[1]
W,H=1000,580
BG=(10,17,27); PANEL=(17,27,40); LINE=(43,58,74); WHITE=(235,242,250); MUTED=(146,164,183)
BLUE=(100,187,255); ORANGE=(255,173,89)
def font(size,bold=False):
    return ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans'+('-Bold' if bold else '')+'.ttf',size)
F={s:font(s) for s in (12,13,14,15,16,18,20,22,24,30)}
B={s:font(s,True) for s in (14,16,18,20,22,24,30)}
def load_trace(p):
    rows=np.genfromtxt(p,delimiter=',',names=True,dtype=None,encoding='utf8')
    k=int(rows['cluster'].max())+1
    assert len(rows)%k==0
    return rows['elapsed_s'][::k],rows['event'][::k],np.stack([rows[c] for c in ('x','y','z')],1).reshape(-1,k,3)
def lonlat(x):
    return np.degrees(np.arctan2(x[:,1],x[:,0])),np.degrees(np.arctan2(x[:,2],np.hypot(x[:,0],x[:,1])))
def main():
    ap=argparse.ArgumentParser();ap.add_argument('--points',type=Path,required=True);ap.add_argument('--trace',type=Path,required=True);ap.add_argument('--out',type=Path,default=ROOT/'assets');ap.add_argument('--sample',type=int,default=45000);ap.add_argument('--fps',type=int,default=10);a=ap.parse_args()
    x=np.memmap(a.points,dtype='<f8',mode='r').reshape(-1,4)
    rng=np.random.default_rng(1234);ix=np.sort(rng.choice(len(x),min(a.sample,len(x)),replace=False));pts=np.asarray(x[ix,:3]);lon,lat=lonlat(pts)
    traces=[load_trace(a.trace/(m+'.csv')) for m in ('lloyd','grouped')]
    assert np.array_equal(traces[0][2][0],traces[1][2][0]),'initialization mismatch'
    palette=np.array([tuple(int(c*255) for c in colorsys.hsv_to_rgb((i*.618033988749895)%1,.58,.94)) for i in range(traces[0][2].shape[1])],np.uint8)
    # Shared map scale for both panels. Geographic rendering only; distances computed in XYZ.
    xmin,xmax=-125,-65;ymin,ymax=24,50
    def project(lo,la):
        return np.rint((lo-xmin)/(xmax-xmin)*435+12).astype(int),np.rint((ymax-la)/(ymax-ymin)*258+10).astype(int)
    px,py=project(lon,lat); valid=(px>=0)&(px<460)&(py>=0)&(py<280)
    pts=pts[valid];px=px[valid];py=py[valid]; norm=(pts*pts).sum(1)
    def raster(centers):
        pixels=np.zeros((280,460,3),dtype=np.uint8);pixels[:]=PANEL
        if centers is None: color=np.broadcast_to(np.array([91,111,132],np.uint8),(len(pts),3))
        else:
            # Nearest centroid for rendered points only; capture is from full-data solver.
            distance=norm[:,None]+(centers*centers).sum(1)[None,:]-2*(pts@centers.T)
            color=palette[distance.argmin(1)]
        pixels[py,px]=color
        # one extra horizontal pixel makes sparsely represented geography legible.
        xx=np.minimum(px+1,459);pixels[py,xx]=color
        im=Image.fromarray(pixels);d=ImageDraw.Draw(im)
        for lo in (-120,-100,-80):
            gx,_=project(np.array([lo]),np.array([25]));d.text((int(gx[0])-13,264),f'{abs(lo)}°W',font=F[12],fill=(120,139,159))
        if centers is not None:
            lo,la=lonlat(centers);cx,cy=project(lo,la)
            for j,(u,v) in enumerate(zip(cx,cy)):
                if 3<u<457 and 3<v<277:d.ellipse((u-3,v-3,u+3,v+3),fill=tuple(palette[j]),outline=WHITE,width=1)
        return im
    a.out.mkdir(parents=True,exist_ok=True);cache={}
    def map_at(j,idx):
        key=(j,idx)
        if key not in cache:cache[key]=raster(None if idx<0 else traces[j][2][idx])
        return cache[key]
    end=max(t[0][-1] for t in traces)
    # Same 2x slowdown for both; frame time and live timer use the same physical trace clock.
    duration=end*2+2.0
    def frame(t):
        im=Image.new('RGB',(W,H),BG);d=ImageDraw.Draw(im)
        d.text((24,18),'GeoMeans',font=B[30],fill=WHITE)
        d.text((24,58),'1,844,502 weighted Census blocks  /  K = 64  /  six US states',font=F[16],fill=MUTED)
        d.text((765,22),f'{min(t,end):05.2f} s',font=B[30],fill=WHITE)
        d.text((764,58),'SHARED SOLVER CLOCK · 0.5×',font=F[12],fill=MUTED)
        for j,(title,col) in enumerate((('Lloyd K-Means',BLUE),('GeoMeans · Grouped E-Means',ORANGE))):
            x0=24+j*480; times,events,centers=traces[j]
            idx=int(np.searchsorted(times,t,side='right')-1);done=t>=times[-1]
            d.rounded_rectangle((x0,94,x0+472,449),radius=10,fill=PANEL,outline=LINE,width=1)
            d.text((x0+12,105),title,font=B[18],fill=col)
            current=times[-1] if done else t
            label='DONE' if done else ('INITIALIZING' if idx<0 else ('MINIBATCH UPDATES' if j else 'LLOYD ITERATIONS'))
            d.text((x0+12,130),f'{current:0.3f} s  ·  {label}',font=F[14],fill=WHITE if done else MUTED)
            im.paste(map_at(j,idx), (x0+6,155))
            # progress line proportional to elapsed shared clock, not an estimated completion.
            d.rectangle((x0+12,438,x0+460,441),fill=LINE)
            d.rectangle((x0+12,438,x0+12+int(448*min(t,times[-1])/end),441),fill=col)
        d.text((24,465),'FULL SQL BENCHMARK  ·  5 optimized-first runs  ·  median',font=B[14],fill=MUTED)
        d.text((24,486),'12.164 s',font=B[24],fill=BLUE)
        d.text((230,491),'→',font=B[20],fill=MUTED)
        d.text((280,486),'1.382 s',font=B[24],fill=ORANGE)
        d.text((520,486),'8.80× faster  ·  75.93% less peak RSS',font=B[18],fill=WHITE)
        d.text((24,532),'Instrumented standalone solver trace; SQL timings above measured separately. Same initial centroids.',font=F[13],fill=MUTED)
        d.text((24,551),f'{len(pts):,} points shown for clarity; both solvers use all {len(x):,}. Colors show nearest current centroid.',font=F[13],fill=MUTED)
        return im
    # Use one frame per fixed playback interval. Encode silent video and compact README GIF.
    times=np.arange(int(math.ceil(duration*a.fps)))/a.fps*.5
    with tempfile.TemporaryDirectory() as tmp:
        p=Path(tmp)
        for i,t in enumerate(times):frame(t).save(p/f'{i:04d}.png')
        subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y','-framerate',str(a.fps),'-i',str(p/'%04d.png'),'-c:v','libx264','-pix_fmt','yuv420p','-crf','25','-movflags','+faststart',str(a.out/'comparison.mp4')],check=True)
        vf='fps=6,scale=800:-1:flags=lanczos'
        subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y','-framerate',str(a.fps),'-i',str(p/'%04d.png'),'-vf',vf+',palettegen=max_colors=128',str(p/'palette.png')],check=True)
        subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y','-framerate',str(a.fps),'-i',str(p/'%04d.png'),'-i',str(p/'palette.png'),'-lavfi',vf+'[x];[x][1:v]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle','-loop','0',str(a.out/'comparison.gif')],check=True)
        frame(end).save(a.out/'comparison-final.png')
    print('trace durations:',[float(t[0][-1]) for t in traces], 'frames:',len(times),'sample:',len(pts))
if __name__=='__main__':main()
