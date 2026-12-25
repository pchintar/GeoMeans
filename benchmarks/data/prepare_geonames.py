import csv,zipfile,math
with zipfile.ZipFile('cities500.zip') as z, z.open('cities500.txt') as f,open('cities.csv','w') as out:
 w=csv.writer(out); n=0
 for b in f:
  a=b.decode().rstrip('\n').split('\t')
  lat,lon,pop=float(a[4]),float(a[5]),int(a[14])
  if pop<=0:continue
  lat,lon=map(math.radians,(lat,lon));r=6371
  w.writerow([int(a[0]),a[8],r*math.cos(lat)*math.cos(lon),r*math.cos(lat)*math.sin(lon),r*math.sin(lat),pop]);n+=1
 print('positive-weight records',n)
