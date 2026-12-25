import csv,re,statistics,sys
from collections import defaultdict
raw=open(sys.argv[1]).read()
d=defaultdict(list)
for b in re.split(r'^TEST ',raw.split('VALIDATE ')[0],flags=re.M)[1:]:
 h=b.splitlines()[0].split()
 if len(h)!=3:continue
 m=re.search(r'Time: ([\d.]+) ms',b)
 p=re.search(r'peak_kib\s*\n-+\s*\n\s*(\d+)',b)
 c=re.search(r'custom_module_mapped[^\n]*\n[-+ ]+\n\s*([tf])\s*\|\s*([tf])',b)
 coverage=re.search(r'unique_ids[^\n]*\n[-+ ]+\n\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(\d+)',b)
 if m and p and coverage:
  n=1844502 if h[0]=='census' else 207431
  assert tuple(map(int,coverage.groups()))==(n,n,n,0),(h,coverage.groups())
  assert c and c.groups()==(('t','t') if h[2]=='grouped' else ('f','f')),(h,c)
  d[tuple(h)].append((float(m[1]),int(p[1])/1024))
w=csv.writer(sys.stdout);w.writerow(['dataset','k','method','runs','median_ms','min_ms','max_ms','median_peak_MiB','min_peak_MiB','max_peak_MiB'])
for h,v in d.items():
 t,r=zip(*v);w.writerow([*h,len(v),*[f'{q:.3f}' for q in (statistics.median(t),min(t),max(t),statistics.median(r),min(r),max(r))]])
