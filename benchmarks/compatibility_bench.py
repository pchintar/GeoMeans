#!/usr/bin/env python3
"""Run against a disposable setup from strict_reverse_setup.sh. No modules in stock sessions."""
import csv, os, re, statistics, subprocess, sys
from pathlib import Path
ROOT=Path(__file__).resolve().parent
OUT=Path(sys.argv[1]) if len(sys.argv)>1 else ROOT/"results"
OUT.mkdir(parents=True,exist_ok=True)
REPEATS=int(os.environ.get("GEOMEANS_REPEATS","3"))
OPTS="LOAD '$libdir/emeans_fused'; SET emeans_fused.enabled=on; SET emeans_fused.compact_sort=on; SET emeans_fused.search_kernel=3; SET emeans_fused.pack_ids=off;"
def run(sql):
    p=subprocess.run(["psql","-X","-qAt","-v","ON_ERROR_STOP=1"],input=sql,text=True,capture_output=True,check=False)
    if p.returncode: raise RuntimeError(p.stdout+"\n"+p.stderr)
    return p.stdout,p.stderr
# Full original data; derived geometry workloads use every GeoNames record.
# For manufactured lines/polygons, representatives are symmetric about x/y/z.
cases=[
 ("geo_weighted64","geo",64,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("geo_weighted128","geo",128,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("census_weighted64","census",64,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("xy","geo",64,"ST_MakePoint(x,y)","ORDER BY id",0,"x,y,0::float8 z,1::float8 w",False),
 ("xyz","geo",64,"ST_MakePoint(x,y,z)","ORDER BY id",0,"x,y,z,1::float8 w",False),
 ("xym","geo",64,"ST_MakePointM(x,y,w)","ORDER BY id",0,"x,y,0::float8 z,w",False),
 ("polygon2d","geo",64,"ST_MakeEnvelope(x-0.125,y-0.125,x+0.125,y+0.125)","ORDER BY id",0,"x,y,0::float8 z,1::float8 w",False),
 ("line3d","geo",64,"ST_MakeLine(ST_MakePoint(x-0.125,y-0.125,z-0.125),ST_MakePoint(x+0.125,y+0.125,z+0.125))","ORDER BY id",0,"x,y,z,1::float8 w",False),
 ("partitioned","geo",8,"geom","PARTITION BY (id%8) ORDER BY id",0,"x,y,z,w",True),
 ("descending","geo",64,"geom","ORDER BY id DESC",0,"x,y,z,w",False),
 ("unordered","geo",64,"geom","",0,"x,y,z,w",False),
 ("radius","geo",64,"geom","ORDER BY id",1200,"x,y,z,w",False),
 ("k1","geo",1,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("stored_xy","compat_xy",64,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("stored_polygon","compat_polygon",64,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("stored_line3d","compat_line",64,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("mixed_missing","compat_mixed",64,"geom","ORDER BY id",0,"x,y,z,w",False),
 ("joined","(SELECT a.id,a.x,a.y,a.z,a.w,a.geom FROM geo a JOIN geo b ON a.id=b.id) t",64,"geom","ORDER BY id",0,"x,y,z,w",False),
]
with (OUT/"compatibility_raw.csv").open("w",newline="") as f,(OUT/"compatibility_bench.log").open("w") as log:
    wr=csv.writer(f);wr.writerow(["case","repeat","method","ms","peak_kib","rows","assigned","clusters","sse","max_radius","plan"])
    prov=run("SELECT version();SELECT postgis_full_version();SELECT current_setting('work_mem'),current_setting('jit'),current_setting('max_parallel_workers_per_gather');SELECT n.nspname,p.probin,p.prosrc,p.prokind FROM pg_proc p JOIN pg_namespace n ON n.oid=p.pronamespace WHERE p.proname='st_clusterkmeans';")[0]
    log.write(prov);log.flush()
    for name,table,k,geom,win,radius,coords,partitioned in cases:
        if os.environ.get("GEOMEANS_ONLY") and name not in os.environ["GEOMEANS_ONLY"].split(","):continue
        n=int(run(f"SELECT count(*) FROM {table};")[0])
        missing=int(run(f"SELECT count(*) FROM {table} WHERE geom IS NULL OR ST_IsEmpty(geom);")[0])
        part="id%8" if partitioned else "0::bigint"
        quality=f"""WITH q AS MATERIALIZED (SELECT id,{coords},{part} part FROM {table} WHERE geom IS NOT NULL AND NOT ST_IsEmpty(geom)),
        means AS (SELECT q.part,cid,sum(w*x)/sum(w) mx,sum(w*y)/sum(w) my,sum(w*z)/sum(w) mz FROM result JOIN q USING(id) GROUP BY q.part,cid),
        d AS (SELECT w,((x-mx)^2+(y-my)^2+(z-mz)^2) dist FROM result JOIN q USING(id) JOIN means ON means.part=q.part AND means.cid=result.cid)
        SELECT sum(w*dist),sqrt(max(dist)) FROM d;"""
        for rep in range(REPEATS):
            for method in (("geo","stock") if rep%2==0 else ("stock","geo")):
                opts=OPTS if method=="geo" else ""
                schema="nextopt" if method=="geo" else "public"
                args=f"{geom},{k},{radius}"
                query=f"SELECT id,{schema}.ST_ClusterKMeans({args}) OVER({win}) cid FROM {table}"
                run(f"SELECT sum(ST_MemSize(geom)) FROM {table};")
                plan=run(opts+"\nEXPLAIN (COSTS OFF) "+query+";")[0]
                sql=f"""{opts}
SELECT 'audit|' || (position('emeans_fused.so' in pg_read_file('/proc/self/maps',0,1048576))>0)::text;
SELECT 'next_module|' || (position('emeans_next.so' in pg_read_file('/proc/self/maps',0,1048576))>0)::text;
\\timing on
CREATE TEMP TABLE result AS {query};
\\timing off
SELECT 'peak|' || substring(pg_read_file('/proc/self/status',0,16384) from 'VmHWM:[[:space:]]*([0-9]+)');
SELECT 'coverage|' || count(*) || '|' || count(DISTINCT id) || '|' || count(cid) || '|' || count(*) FILTER (WHERE cid<-1{f' OR cid>={k}' if not radius else ''}) || '|' || count(DISTINCT cid) FILTER (WHERE cid>=0) FROM result;
SELECT 'missing|' || count(*) FROM result JOIN {table} USING(id) WHERE (cid=-1) IS DISTINCT FROM (geom IS NULL OR ST_IsEmpty(geom));
{quality}
"""
                out,err=run(sql)
                log.write(f"\n{name} {rep+1} {method}\n{plan}{out}{err}\n");log.flush()
                audit=re.search(r"audit\|(true|false)",out).group(1)
                assert (audit=="true")== (method=="geo"),(name,method,audit)
                assert re.search(r"next_module\|(true|false)",out).group(1)=="false"
                ms=float(re.search(r"Time: ([\d.]+) ms",out).group(1))
                peak=int(re.search(r"peak\|(\d+)",out).group(1))
                rows,unique,assigned,bad,clusters=map(int,re.search(r"coverage\|([\d|]+)",out).group(1).split("|"))
                assert rows==unique==assigned==n and bad==0,(name,method,rows,unique,assigned,bad)
                assert re.search(r"missing\|(\d+)",out).group(1)=="0",(name,method,"missing mismatch")
                sse,actual_radius=map(float,out.strip().splitlines()[-1].split("|"))
                assert not radius or actual_radius<=radius+1e-6,(name,method,actual_radius)
                wr.writerow([name,rep+1,method,ms,peak,rows,assigned,clusters,sse,actual_radius,"fused" if "FusedEmeans" in plan else "window"]);f.flush()
                print(name,rep+1,method,ms,peak,clusters,flush=True)
