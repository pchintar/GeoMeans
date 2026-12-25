import csv,os,math,re,struct,zipfile,subprocess,concurrent.futures,pathlib
def get_range(url,rng,out,limit):
 hdr=out+'.headers'
 subprocess.run(['curl','-fLsS','--retry','2','--max-time','100','--max-filesize',str(limit),'-r',rng,'-D',hdr,url,'-o',out],check=True)
 txt=open(hdr).read()
 m=re.findall(r'content-range: bytes (\d+)-(\d+)/(\d+)',txt,re.I)
 if not m:raise ValueError('range not supported')
 s,e,total=map(int,m[-1]);assert os.path.getsize(out)==e-s+1
 return s,e,total
def fetch(st):
 url=f'https://www2.census.gov/geo/tiger/TIGER2020/TABBLOCK20/tl_2020_{st}_tabblock20.zip'
 s,e,total=get_range(url,'-65536',f'{st}.tail',1000000)
 sparse=f'{st}.sparse.zip'
 with open(sparse,'wb') as f:
  f.seek(s);f.write(open(f'{st}.tail','rb').read())
 with zipfile.ZipFile(sparse) as z:
  i=next(i for i in z.infolist() if i.filename.endswith('.dbf'))
  start=i.header_offset;end=start+i.compress_size+1023
 s,e,t=get_range(url,f'{start}-{end}',f'{st}.part',end-start+1)
 assert (s,e,t)==(start,end,total)
 with open(sparse,'r+b') as f:
  f.seek(s);f.write(open(f'{st}.part','rb').read())
 with zipfile.ZipFile(sparse) as z:
  z.extract(i,f'{st}_files')
 os.remove(sparse);os.remove(f'{st}.part')
 print('downloaded dbf',st,i.file_size,flush=True)
 return st, str(pathlib.Path(f'{st}_files')/i.filename)
def parse(st,path):
 nr=0; tot=0
 with open(path,'rb') as f,open(f'census_{st}.csv','w') as out:
  h=f.read(32);n,hl,rl=struct.unpack_from('<IHH',h,4)
  fields={};offset=1
  while f.tell()<hl:
   b=f.read(1)
   if b==b'\r':break
   d=b+f.read(31);name=d[:11].split(b'\0')[0].decode();l=d[16];fields[name]=(offset,offset+l);offset+=l
  print(st,n,fields,flush=True)
  f.seek(hl)
  def value(row,key):
   a,b=fields[key];return row[a:b].strip()
  w=csv.writer(out)
  for _ in range(n):
   r=f.read(rl)
   if len(r)!=rl:raise ValueError('bad DBF')
   if r[0]==42:continue
   p=int(value(r,'POP20'))
   if p<=0:continue
   lat,lon=map(math.radians,(float(value(r,'INTPTLAT20')),float(value(r,'INTPTLON20'))))
   rad=6371
   w.writerow([int(value(r,'GEOID20')),st,rad*math.cos(lat)*math.cos(lon),rad*math.cos(lat)*math.sin(lon),rad*math.sin(lat),p]);nr+=1;tot+=p
 print('positive blocks',st,nr,'population',tot,flush=True)
if __name__=='__main__':
 with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
  for st,path in ex.map(fetch,['06','48','12','36','17','39']):parse(st,path)
