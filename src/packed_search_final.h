/* Reuse the original 4-double-per-centroid buffer as three coordinate
 * columns and an exact-corrected coarse rank table in the fourth column.
 * No extra per-point or per-centroid allocation. */
typedef struct {double *cx,*cy,*cz;uint16_t *rank;double lo,scale;int bins;} PackedSearch;
static inline int packed_bin(double x,double lo,double scale,int bins){
 double t=(x-lo)*scale;if(!(t>0))return 0;if(t>=bins)return bins-1;return (int)t;
}
static void packed_prepare(PackedSearch*h,Search*s,const POINT4D*c,uint32_t k){
 s->c=c;
 if(!s->count){for(uint32_t i=0;i<k;i++)s->idx[i]=i;s->count=k;}
 s->axis=wide_axis(s->idx,k,c);sort_ids(s->idx,k,c,s->axis);
 h->cx=(double*)s->sorted;h->cy=h->cx+k;h->cz=h->cy+k;h->rank=(uint16_t*)(h->cz+k);
 for(uint32_t i=0;i<k;i++){const POINT4D*v=c+s->idx[i];h->cx[i]=v->x;h->cy[i]=v->y;h->cz[i]=v->z;s->axisvals[i]=coord(v,s->axis);}
 h->bins=Min(256,4*k);h->lo=s->axisvals[0];double span=s->axisvals[k-1]-h->lo;
 h->scale=span>0&&isfinite(span)?h->bins/span:0;
 if(!isfinite(h->scale))h->scale=0;
 if(h->scale>0){int p=0;for(int i=0;i<h->bins;i++){
  double x=h->lo+span*((double)i/h->bins);
  while(p<(int)k&&s->axisvals[p]<x)p++;
  h->rank[i]=p;
 }}
}
static inline int packed_rank(const PackedSearch*h,const Search*s,uint32_t k,double x){
 const double *av=s->axisvals;
 if(h->scale>0){
  int r=h->rank[packed_bin(x,h->lo,h->scale,h->bins)];
  while(r>0&&av[r-1]>=x)r--;
  while(r<(int)k&&av[r]<x)r++;
  return r;
 }
 int lo=0,hi=k;while(lo<hi){int m=lo+(hi-lo)/2;if(av[m]<x)lo=m+1;else hi=m;}return lo;
}
static inline void packed_visit_scalar(const PackedSearch*h,const Search*s,const POINT4D*v,int q,double*d,uint32_t*id){
 double dx=h->cx[q]-v->x,dy=h->cy[q]-v->y,dz=h->cz[q]-v->z;
 double z=dx*dx+dy*dy+dz*dz;uint32_t j=s->idx[q];
 if(z<*d||(z==*d&&j<*id)){*d=z;*id=j;}
}
static inline uint32_t packed_scalar(const PackedSearch*h,const Search*s,const POINT4D*v,uint32_t k){
 double ax=coord(v,s->axis);const double *av=s->axisvals;
 int r=packed_rank(h,s,k,ax),l=r-1;
 double d=DBL_MAX;uint32_t id=0;
 bool left=l>=0&&(r>=(int)k||ax-av[l]<=av[r]-ax);
 for(int pass=0;pass<2;pass++){
  if(left){for(int q=l;q>=0;q--){double delta=av[q]-ax;if(delta*delta>d)break;packed_visit_scalar(h,s,v,q,&d,&id);}}
  else {for(int q=r;q<(int)k;q++){double delta=av[q]-ax;if(delta*delta>d)break;packed_visit_scalar(h,s,v,q,&d,&id);}}
  left=!left;
 }
 return id;
}
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define PACKED_X86 1
#define AVX2ATTR __attribute__((target("avx2,no-fma")))
#define SSE2ATTR __attribute__((target("sse2")))
static inline AVX2ATTR void packed_visit4(const PackedSearch*h,const Search*s,int q,__m256d x,__m256d y,__m256d z,double*d,uint32_t*id){
 __m256d dx=_mm256_sub_pd(_mm256_loadu_pd(h->cx+q),x);
 __m256d dy=_mm256_sub_pd(_mm256_loadu_pd(h->cy+q),y);
 __m256d dz=_mm256_sub_pd(_mm256_loadu_pd(h->cz+q),z);
 __m256d v=_mm256_add_pd(_mm256_add_pd(_mm256_mul_pd(dx,dx),_mm256_mul_pd(dy,dy)),_mm256_mul_pd(dz,dz));
 __m128d m=_mm_min_pd(_mm256_castpd256_pd128(v),_mm256_extractf128_pd(v,1));
 double b=_mm_cvtsd_f64(_mm_min_sd(m,_mm_unpackhi_pd(m,m)));
 if(b<=*d){
  unsigned mask=_mm256_movemask_pd(_mm256_cmp_pd(v,_mm256_set1_pd(b),_CMP_EQ_OQ));
  while(mask){unsigned l=__builtin_ctz(mask);mask&=mask-1;uint32_t j=s->idx[q+l];if(b<*d||(b==*d&&j<*id)){*d=b;*id=j;}}
 }
}
static inline AVX2ATTR uint32_t packed_avx(const PackedSearch*h,const Search*s,const POINT4D*v,uint32_t k,double d,uint32_t id){
 __m256d x=_mm256_set1_pd(v->x),y=_mm256_set1_pd(v->y),z=_mm256_set1_pd(v->z);
 double ax=coord(v,s->axis);const double *av=s->axisvals;
 int r=packed_rank(h,s,k,ax);
 int q=(r>0&&(r==(int)k||ax-av[r-1]<=av[r]-ax)?r-1:r)&~3;
 packed_visit4(h,s,q,x,y,z,&d,&id);
 for(int b=q-4;b>=0;b-=4){double delta=av[b+3]-ax;if(delta*delta>d)break;packed_visit4(h,s,b,x,y,z,&d,&id);}
 for(int b=q+4;b<(int)k;b+=4){double delta=av[b]-ax;if(delta*delta>d)break;packed_visit4(h,s,b,x,y,z,&d,&id);}
 return id;
}
static inline SSE2ATTR void packed_visit2(const PackedSearch*h,const Search*s,int q,__m128d x,__m128d y,__m128d z,double*d,uint32_t*id){
 __m128d dx=_mm_sub_pd(_mm_loadu_pd(h->cx+q),x),dy=_mm_sub_pd(_mm_loadu_pd(h->cy+q),y),dz=_mm_sub_pd(_mm_loadu_pd(h->cz+q),z);
 __m128d v=_mm_add_pd(_mm_add_pd(_mm_mul_pd(dx,dx),_mm_mul_pd(dy,dy)),_mm_mul_pd(dz,dz));
 double d0=_mm_cvtsd_f64(v),d1=_mm_cvtsd_f64(_mm_unpackhi_pd(v,v));
 uint32_t j=s->idx[q];if(d0<*d||(d0==*d&&j<*id)){*d=d0;*id=j;}
 j=s->idx[q+1];if(d1<*d||(d1==*d&&j<*id)){*d=d1;*id=j;}
}
static inline SSE2ATTR uint32_t packed_sse(const PackedSearch*h,const Search*s,const POINT4D*v,uint32_t k){
 __m128d x=_mm_set1_pd(v->x),y=_mm_set1_pd(v->y),z=_mm_set1_pd(v->z);double d=DBL_MAX;uint32_t id=0;
 double ax=coord(v,s->axis);const double *av=s->axisvals;int r=packed_rank(h,s,k,ax);
 int q=(r>0&&(r==(int)k||ax-av[r-1]<=av[r]-ax)?r-1:r)&~1;
 packed_visit2(h,s,q,x,y,z,&d,&id);
 for(int b=q-2;b>=0;b-=2){double delta=av[b+1]-ax;if(delta*delta>d)break;packed_visit2(h,s,b,x,y,z,&d,&id);}
 for(int b=q+2;b<(int)k;b+=2){double delta=av[b]-ax;if(delta*delta>d)break;packed_visit2(h,s,b,x,y,z,&d,&id);}
 return id;
}
static AVX2ATTR void packed_batch_avx(const PackedSearch*h,const Search*s,const POINT4D*x,POINT4D*b,uint32_t*order,uint32_t begin,uint32_t end,uint32_t k,bool verify){
 for(uint32_t ii=begin;ii<end;ii++){
  if(ii+8<end)__builtin_prefetch(x+order[ii+8],0,1);
  const POINT4D*v=x+order[ii];uint32_t id=packed_avx(h,s,v,k,DBL_MAX,0);
  if(verify&&id!=near_scalar(v,s->c,k))elog(ERROR,"packed AVX2 assignment mismatch");
  addmass(b+id,v);
 }
}
static SSE2ATTR void packed_batch_sse(const PackedSearch*h,const Search*s,const POINT4D*x,POINT4D*b,uint32_t*order,uint32_t begin,uint32_t end,uint32_t k,bool verify){
 for(uint32_t ii=begin;ii<end;ii++){
  if(ii+8<end)__builtin_prefetch(x+order[ii+8],0,1);
  const POINT4D*v=x+order[ii];uint32_t id=packed_sse(h,s,v,k);
  if(verify&&id!=near_scalar(v,s->c,k))elog(ERROR,"packed SSE2 assignment mismatch");
  addmass(b+id,v);
 }
}
static AVX2ATTR void packed_final_avx(const PackedSearch*h,const Search*s,const POINT4D*x,uint32_t*a,uint32_t n,uint32_t k,bool verify){
 for(uint32_t i=0;i<n;i++){uint32_t id=packed_avx(h,s,x+i,k,DBL_MAX,0);if(verify&&id!=near_scalar(x+i,s->c,k))elog(ERROR,"packed AVX2 final mismatch");a[i]=id;}
}
static SSE2ATTR void packed_final_sse(const PackedSearch*h,const Search*s,const POINT4D*x,uint32_t*a,uint32_t n,uint32_t k,bool verify){
 for(uint32_t i=0;i<n;i++){uint32_t id=packed_sse(h,s,x+i,k);if(verify&&id!=near_scalar(x+i,s->c,k))elog(ERROR,"packed SSE2 final mismatch");a[i]=id;}
}
#else
#define PACKED_X86 0
#endif
static int packed_select(int requested,uint32_t k){
 if(!requested||k<2||k>256)return 0;
 #if PACKED_X86
 if(requested>=3&&k%4==0&&__builtin_cpu_supports("avx2"))return 3;
 if(requested>=2&&k%2==0&&__builtin_cpu_supports("sse2"))return 2;
 #endif
 return requested==1?1:0;
}
