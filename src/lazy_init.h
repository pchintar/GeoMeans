/* Exact lazy block maxima for the original farthest-first initializer.
 * Bounds never increase as new centers are added. Heap tie-breaking by
 * block start and then scan order preserves the original first-index tie.
 */
typedef struct {double bound;uint32_t start,idx,tested;} SeedBlock;
static inline int seed_higher(const SeedBlock *a,const SeedBlock*b){
 return a->bound>b->bound||(a->bound==b->bound&&a->start<b->start);
}
static void seed_down(SeedBlock*h,uint32_t n,uint32_t i){
 for(;;){uint32_t a=i*2+1;if(a>=n)return;uint32_t b=a+1;
 if(b<n&&seed_higher(h+b,h+a))a=b;
 if(!seed_higher(h+a,h+i))return;SeedBlock t=h[i];h[i]=h[a];h[a]=t;i=a;}
}
static void seed_refresh(SeedBlock *b,const POINT4D*x,uint32_t n,uint32_t bs,
 const POINT4D*c,uint32_t k,const uint32_t *chosen,uint8_t *skip,Search *sr,int method){
 uint32_t len=Min(bs,n-b->start);memset(skip,0,len);
 for(uint32_t j=0;j<k;j++)if(chosen[j]>=b->start&&chosen[j]-b->start<len)skip[chosen[j]-b->start]=1;
 double best=-1;uint32_t bestid=b->start;
 for(uint32_t j=0;j<len;j++){
  if(skip[j])continue;const POINT4D*v=x+b->start+j;
  uint32_t id=method?search_nearest(sr,v,k,method):near_scalar(v,c,k);
  double d=distance3d_sqr_pt4d_pt4d(v,c+id);
  if(d>best){best=d;bestid=b->start+j;}
 }
 b->bound=best;b->idx=bestid;b->tested=k;
}
static void lazy_seed(POINT4D*x,uint32_t n,POINT4D*c,uint32_t k,uint32_t bs){
 if(k<3){kmeans_init(x,n,c,k);return;}
 uint32_t p1=0,p2=0;double max_dst=-1;
 for(uint32_t i=1;i<n;i++){
  double a=distance3d_sqr_pt4d_pt4d(x+i,x+p1),b=distance3d_sqr_pt4d_pt4d(x+i,x+p2);
  if(a>max_dst||b>max_dst){if(a>b){max_dst=a;p2=i;}else{max_dst=b;p1=i;}}
 }
 assert(p1!=p2&&max_dst>=0);
 c[0]=x[p1];c[1]=x[p2];
 uint32_t nb=(n+bs-1)/bs;
 SeedBlock *h=palloc(nb*sizeof(*h));uint32_t *chosen=palloc(k*sizeof(*chosen));
 uint8_t *skip=palloc(bs);chosen[0]=p1;chosen[1]=p2;
 Search sr={0};sr.idx=palloc(k*sizeof(uint32_t));sr.sorted=palloc(k*sizeof(POINT4D));sr.axisvals=palloc(k*sizeof(double));
 for(uint32_t b=0;b<nb;b++){
  h[b].start=b*bs;seed_refresh(h+b,x,n,bs,c,2,chosen,skip,&sr,0);
 }
 for(uint32_t p=nb/2;p>0;p--)seed_down(h,nb,p-1);
 for(uint32_t i=2;i<k;i++){
  CHECK_FOR_INTERRUPTS();int method=i>=16?3:0;if(method)init_search(&sr,c,i,method);
  for(;;){
   SeedBlock *b=h;
   assert(b->bound>=0);
   bool valid=true;
   for(uint32_t j=b->tested;j<i;j++){
    if(b->idx==chosen[j]||distance3d_sqr_pt4d_pt4d(x+b->idx,c+j)<b->bound){valid=false;break;}
   }
   if(valid){chosen[i]=b->idx;c[i]=x[b->idx];b->tested=i;break;}
   seed_refresh(b,x,n,bs,c,i,chosen,skip,&sr,method);seed_down(h,nb,0);
  }
 }
 pfree(sr.idx);pfree(sr.sorted);pfree(sr.axisvals);pfree(skip);pfree(chosen);pfree(h);
}
