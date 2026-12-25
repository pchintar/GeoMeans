/* Exact grouped Lloyd assignment for the radius refinement. Reuse sorted
 * centroid storage between iterations, and compare labels before replacing. */
static void radius_refine(POINT4D*x,uint32_t n,uint32_t k,POINT4D*c,uint32_t*a,int verify){
 Search sr={0};PackedSearch ps={0};
 sr.idx=palloc(k*sizeof(uint32_t));sr.sorted=palloc(k*sizeof(POINT4D));sr.axisvals=palloc(k*sizeof(double));
 int kernel=packed_select(3,k);
 for(int iter=0;iter<KMEANS_MAX_ITERATIONS;iter++){
  CHECK_FOR_INTERRUPTS();update_means(x,a,n,c,k);
  if(kernel)packed_prepare(&ps,&sr,c,k);else init_search_warm(&sr,c,k);
  bool changed=false;
  for(uint32_t i=0;i<n;i++){
   uint32_t id;
#if PACKED_X86
   if(kernel==3)id=packed_avx(&ps,&sr,x+i,k,DBL_MAX,0);
   else if(kernel==2)id=packed_sse(&ps,&sr,x+i,k);
   else
#endif
   id=search_nearest(&sr,x+i,k,3);
   if(verify&&id!=near_scalar(x+i,c,k))elog(ERROR,"radius assignment mismatch");
   changed|=a[i]!=id;a[i]=id;
  }
  if(!changed)break;
 }
 pfree(sr.idx);pfree(sr.sorted);pfree(sr.axisvals);
}
/* Same binary split as the upstream helper, but temporary object storage is
 * sized by the largest overflowing cluster, not the entire partition. */
static uint32_t radius_split(POINT4D*x,uint32_t n,uint32_t k,POINT4D*c,uint32_t*a,double*r,double limit){
 uint32_t *sizes=palloc0(k*sizeof(*sizes));uint32_t largest=0;
 for(uint32_t i=0;i<n;i++)sizes[a[i]]++;
 for(uint32_t j=0;j<k;j++)if(r[j]>limit&&sizes[j]>largest)largest=sizes[j];
 pfree(sizes);
 if(largest<2)return k;
 POINT4D*tmp=palloc(largest*sizeof(*tmp));uint32_t*labels=palloc(largest*sizeof(*labels));
 uint32_t next=k;
 for(uint32_t j=0;j<k;j++){
  if(r[j]<=limit)continue;
  CHECK_FOR_INTERRUPTS();
  uint32_t size=0;for(uint32_t i=0;i<n;i++)if(a[i]==j)tmp[size++]=x[i];
  if(size<2)continue;
  POINT4D centers[2]={{0}};double radii[2]={0};memset(labels,0,size*sizeof(*labels));
  kmeans(tmp,labels,size,centers,radii,2,0);
  uint32_t d=0;for(uint32_t i=0;i<n;i++)if(a[i]==j&&labels[d++])a[i]=next;
  c[j]=centers[0];c[next]=centers[1];r[j]=radii[0];r[next]=radii[1];next++;
 }
 pfree(tmp);pfree(labels);return next;
}
/* Radius-free E-Means retains the original solver. For constrained clustering
 * use its assignments as the starting point for PostGIS-style binary splits
 * and Lloyd refinement, checking the radius against actual weighted means. */
static uint32_t solve_general(POINT4D*x,uint32_t n,uint32_t k,uint32_t*a,double radius,int verify){
 if(!n)return 0;
 if(k==1&&radius<=0){memset(a,0,n*sizeof(*a));return 1;}
 if(k==n){for(uint32_t i=0;i<n;i++)a[i]=i;return k;}
 POINT4D*c=palloc0(k*sizeof(*c));Phases ph={0};
 if(n>=4096&&k>=8)lazy_seed(x,n,c,k,n>=1000000?256:64);else kmeans_init(x,n,c,k);
 int mode=(k<8?0:3)|(verify?4:0);
 weighted_emeans(x,n,k,c,a,3,.0625,1234,0,mode,&ph);
 if(radius>0){
  double *r=palloc0(k*sizeof(*r));
  uint32_t capacity=k;double limit=radius*radius;
  for(;;){
   CHECK_FOR_INTERRUPTS();
   update_means(x,a,n,c,k);
   memset(r,0,k*sizeof(*r));
   for(uint32_t i=0;i<n;i++){
    double d=distance3d_sqr_pt4d_pt4d(x+i,c+a[i]);
    if(d>r[a[i]])r[a[i]]=d;
   }
   bool exceeds=false;for(uint32_t j=0;j<k;j++)if(r[j]>limit){exceeds=true;break;}
   if(!exceeds)break;
   uint32_t required=Min(n,k+(uint32_t)Min(k,n-k));
   if(capacity<required){capacity=required;c=repalloc(c,capacity*sizeof(*c));r=repalloc(r,capacity*sizeof(*r));}
   uint32_t increased=radius_split(x,n,k,c,a,r,limit);
   if(increased<=k)elog(ERROR,"GeoMeans could not satisfy max_radius");
   k=increased;radius_refine(x,n,k,c,a,verify);
  }
  pfree(r);
 }
 pfree(c);return k;
}
/* x uses m=0 solely as an internal missing-geometry sentinel. For ordinary
 * inputs no extra O(n) allocation is made; missing entries use one bit each. */
static uint32_t solve_partition(POINT4D*x,uint32_t n,uint32_t k,uint32_t*a,double radius,int verify,bool missing){
 if(!missing)return solve_general(x,n,k,a,radius,verify);
 uint8_t *valid=palloc0(((Size)n+7)/8);uint32_t dense=0;
 for(uint32_t i=0;i<n;i++)if(x[i].m>0){
  valid[i/8]|=1u<<(i%8);x[dense++]=x[i];
 }
 if(dense<k)elog(NOTICE,"number of non-empty geometries (%u) is less than requested clusters (%u)",dense,k);
 uint32_t count=solve_general(x,dense,Min(k,dense),a,radius,verify);
 for(uint32_t i=n;i>0;i--)a[i-1]=(valid[(i-1)/8]&(1u<<((i-1)%8)))?a[--dense]:UINT32_MAX;
 pfree(valid);return count;
}
