"""Instrument exact checked-in solver code; no changes to the production sources."""
from pathlib import Path
import argparse, csv, subprocess, tempfile, numpy as np
ROOT=Path(__file__).resolve().parents[1]
def load_csv(paths,out):
    # Sort by exact bigint ID, matching the ordered SQL workload.
    dt=np.dtype([('id','<i8'),('country','U2'),('x','<f8'),('y','<f8'),('z','<f8'),('w','<f8')])
    data=np.concatenate([np.loadtxt(p,delimiter=',',dtype=dt,ndmin=1) for p in paths])
    data.sort(order='id')
    assert len(np.unique(data['id']))==len(data)
    pts=np.column_stack([data[n] for n in ('x','y','z','w')]).astype('<f8')
    assert np.isfinite(pts).all() and (pts[:,3]>0).all()
    pts.tofile(out)
def instrument(build):
    core=(ROOT/'src/core.h').read_text()
    core=core.replace('typedef struct {double x,y,z,m;} POINT4D;', 'typedef struct {double x,y,z,m;} POINT4D;\nstatic void trace(const POINT4D*,uint32_t,const char*);')
    # Only the radius-free Lloyd solver is exercised here.
    core=core.replace('kmeans_init(objs, n, centers, cur_k);','kmeans_init(objs, n, centers, cur_k);\n\ttrace(centers,cur_k,"init");')
    core=core.replace('update_means(objs, clusters, n, centers, cur_k);','update_means(objs, clusters, n, centers, cur_k);\n\ttrace(centers,cur_k,"iteration");')
    core=core.replace('return cur_k;','trace(centers,cur_k,"done");\n\treturn cur_k;')
    (build/'core_trace.h').write_text(core)
    solver=(ROOT/'src/packed_solver_final.h').read_text()
    marker='  }\n  ph->train+=sec()-t;'
    assert solver.count(marker)==1
    solver=solver.replace(marker,'   if(step%32==0 || end==n)trace(c,k,"batch");\n'+marker)
    (build/'solver_trace.h').write_text(solver)
def main():
    ap=argparse.ArgumentParser();ap.add_argument('--points',type=Path,required=True,help='Sorted little-endian float64 XYZM binary (created from CSV if --csv supplied)');ap.add_argument('--csv',nargs='+',type=Path);ap.add_argument('--out',type=Path,default=Path('trace'));ap.add_argument('--k',type=int,default=64);a=ap.parse_args()
    if a.csv:load_csv(a.csv,a.points)
    a.out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as d:
        d=Path(d);instrument(d)
        subprocess.run(['cc','-O2','-ffp-contract=off','-I'+str(d),'-I'+str(ROOT/'src'),'-I'+str(ROOT/'tests'),str(ROOT/'demo/trace.c'),'-lm','-o',str(d/'trace')],check=True)
        for m in ('grouped','lloyd'):
            with (a.out/(m+'.csv')).open('w') as f:subprocess.run([str(d/'trace'),str(a.points),str(a.k),m],stdout=f,check=True)
if __name__=='__main__':main()
