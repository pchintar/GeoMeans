#!/usr/bin/env python3
import csv, statistics, sys
from collections import defaultdict
from pathlib import Path
root=Path(sys.argv[1]) if len(sys.argv)>1 else Path(__file__).parent/"results"/"compatibility_final"
groups=defaultdict(lambda:defaultdict(list))
for path in sorted(root.rglob("compatibility_raw.csv")):
    for r in csv.DictReader(path.open()):
        groups[r["case"]][r["method"]].append(r)
writer=csv.writer(sys.stdout)
writer.writerow(["case","rows","paired_runs","candidate_plan","stock_ms","geomeans_ms","speedup","stock_peak_kib","geo_peak_kib","peak_reduction_pct","stock_clusters","geo_clusters","sse_reduction_pct","stock_radius","geo_radius"])
for name,methods in groups.items():
    if not methods["stock"] or not methods["geo"]:continue
    def med(method,key):return statistics.median(float(r[key]) for r in methods[method])
    sm,gm=med("stock","ms"),med("geo","ms")
    sp,gp=med("stock","peak_kib"),med("geo","peak_kib")
    ss,gs=med("stock","sse"),med("geo","sse")
    writer.writerow([name,methods["geo"][0]["rows"],min(len(methods["stock"]),len(methods["geo"])),methods["geo"][0]["plan"],round(sm,3),round(gm,3),round(sm/gm,3),round(sp),round(gp),round(100*(1-gp/sp),2),round(med("stock","clusters")),round(med("geo","clusters")),round(100*(1-gs/ss),2) if ss else "",round(med("stock","max_radius"),6),round(med("geo","max_radius"),6)])
