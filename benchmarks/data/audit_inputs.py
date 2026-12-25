"""Independently enumerate every data record and compare the complete converted stream."""
import csv,zipfile,math,struct,hashlib,pathlib
base=pathlib.Path(__file__).resolve().parent
def compare(rows, csv_path, category):
 total=positive=zero=deleted=0; pop=0; h=hashlib.sha256()
 with open(csv_path,newline='') as f:
  rr=csv.reader(f)
  for row in rows:
   total+=1
   if row is None:deleted+=1;continue
   id,code,lat,lon,w=row
   if w<=0:zero+=1;continue
   positive+=1;pop+=w
   lat,lon=map(math.radians,(lat,lon));r=6371
   expect=[str(id),code,str(r*math.cos(lat)*math.cos(lon)),str(r*math.cos(lat)*math.sin(lon)),str(r*math.sin(lat)),str(w)]
   actual=next(rr,None)
   if actual!=expect:raise ValueError((category,positive,actual,expect))
   h.update((','.join(expect)+'\n').encode())
  assert next(rr,None) is None,category
 print(f'{category} raw={total} positive={positive} nonpositive={zero} deleted={deleted} population={pop} normalized_sha256={h.hexdigest()} exact_match=yes',flush=True)
def geo():
 with zipfile.ZipFile(base/'cities500.zip') as z,z.open('cities500.txt') as f:
  for b in f:
   a=b.decode().rstrip('\n').split('\t')
   yield int(a[0]),a[8],float(a[4]),float(a[5]),int(a[14])
def census(st):
 with open(base/f'{st}_files/tl_2020_{st}_tabblock20.dbf','rb') as f:
  n,hl,rl=struct.unpack_from('<IHH',f.read(32),4);fields={};offset=1
  while f.tell()<hl:
   b=f.read(1)
   if b==b'\r':break
   d=b+f.read(31);name=d[:11].split(b'\0')[0].decode();l=d[16];fields[name]=(offset,offset+l);offset+=l
  f.seek(hl)
  def get(r,key):a,b=fields[key];return r[a:b].strip()
  for _ in range(n):
   r=f.read(rl);assert len(r)==rl
   if r[0]==42:yield None;continue
   yield int(get(r,'GEOID20')),st,float(get(r,'INTPTLAT20')),float(get(r,'INTPTLON20')),int(get(r,'POP20'))
compare(geo(),base/'cities.csv','GeoNames')
for st in ['06','48','12','36','17','39']:compare(census(st),base/f'census_{st}.csv',st)
