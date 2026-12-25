
#include <time.h>
static inline double sec(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
typedef struct {double init,shuffle,train,closing;} Phases;
static bool pointzm_fast(Datum geom, POINT4D *v){
 struct varlena *g=PG_DETOAST_DATUM_PACKED(geom);
 const unsigned char *p=(const unsigned char*)VARDATA_ANY(g);
 size_t len=VARSIZE_ANY_EXHDR(g);
 bool ok=false;
 if(len==44 && p[3]==0x43){
  uint32_t type,count;
  memcpy(&type,p+4,4);memcpy(&count,p+8,4);
  if(type==1 && count==1){memcpy(v,p+12,32);ok=true;}
 }
 if((void*)g!=DatumGetPointer(geom))pfree(g);
 return ok;
}
static inline uint32_t near_scalar(const POINT4D*v,const POINT4D*c,uint32_t k){
 double d=DBL_MAX;uint32_t j=0;
 for(uint32_t q=0;q<k;q++){double z=distance3d_sqr_pt4d_pt4d(v,c+q);if(z<d){d=z;j=q;}}
 return j;
}
static inline void addmass(POINT4D *b,const POINT4D *v){
 b->x+=v->m*v->x;b->y+=v->m*v->y;b->z+=v->m*v->z;b->m+=v->m;
}

/* Exact nearest-centroid search using only O(k) state. */
typedef struct {uint32_t id; int left,right; uint8_t axis;} KDNode;
typedef struct {uint32_t *idx;KDNode *nodes;uint32_t count;int root,axis;const POINT4D *c;POINT4D *sorted;double *axisvals;} Search;
static inline double coord(const POINT4D*p,int a){return a==0?p->x:a==1?p->y:p->z;}
static inline bool before(const POINT4D*c,uint32_t i,uint32_t j,int a){
 double x=coord(c+i,a),y=coord(c+j,a);return x<y||(x==y&&i<j);
}
static void sort_ids(uint32_t *idx,int n,const POINT4D*c,int a){
 for(int i=1;i<n;i++){uint32_t v=idx[i];int j=i;while(j>0&&before(c,v,idx[j-1],a)){idx[j]=idx[j-1];j--;}idx[j]=v;}
}
static int wide_axis(const uint32_t *idx,int n,const POINT4D*c){
 double lo[3]={DBL_MAX,DBL_MAX,DBL_MAX},hi[3]={-DBL_MAX,-DBL_MAX,-DBL_MAX};
 for(int j=0;j<n;j++){const POINT4D*p=c+idx[j];for(int i=0;i<3;i++){double v=coord(p,i);if(v<lo[i])lo[i]=v;if(v>hi[i])hi[i]=v;}}
 int a=0;if(hi[1]-lo[1]>hi[a]-lo[a])a=1;if(hi[2]-lo[2]>hi[a]-lo[a])a=2;return a;
}
static int kd_build(Search*s,uint32_t*idx,int n){
 if(!n)return -1;
 int axis=wide_axis(idx,n,s->c);sort_ids(idx,n,s->c,axis);int m=n/2;
 int p=s->count++;s->nodes[p].id=idx[m];s->nodes[p].axis=axis;
 s->nodes[p].left=kd_build(s,idx,m);s->nodes[p].right=kd_build(s,idx+m+1,n-m-1);
 return p;
}
static void init_search(Search*s,const POINT4D*c,uint32_t k,int method){
 s->c=c;s->count=0;
 for(uint32_t i=0;i<k;i++)s->idx[i]=i;
 if(method==1)s->root=kd_build(s,s->idx,k);
 else {s->axis=wide_axis(s->idx,k,c);sort_ids(s->idx,k,c,s->axis);if(method==3)for(uint32_t i=0;i<k;i++){s->sorted[i]=c[s->idx[i]];s->axisvals[i]=coord(s->sorted+i,s->axis);}}
}
static void init_search_warm(Search*s,const POINT4D*c,uint32_t k){
 s->c=c;
 if(!s->count){for(uint32_t i=0;i<k;i++)s->idx[i]=i;s->count=k;}
 s->axis=wide_axis(s->idx,k,c);sort_ids(s->idx,k,c,s->axis);
 for(uint32_t i=0;i<k;i++){s->sorted[i]=c[s->idx[i]];s->axisvals[i]=coord(s->sorted+i,s->axis);}
}
static inline void consider(const POINT4D*v,const POINT4D*c,uint32_t j,double*d,uint32_t*id){
 double z=distance3d_sqr_pt4d_pt4d(v,c+j);
 if(z<*d||(z==*d&&j<*id)){*d=z;*id=j;}
}
static void kd_visit(const Search*s,int n,const POINT4D*v,double*d,uint32_t*id){
 if(n<0)return;
 const KDNode*q=s->nodes+n;const POINT4D*p=s->c+q->id;
 double delta=coord(p,q->axis)-coord(v,q->axis);
 int near=delta>0?q->left:q->right,far=delta>0?q->right:q->left;
 consider(v,s->c,q->id,d,id);
 kd_visit(s,near,v,d,id);
 // The squared split-plane distance is a lower bound on far-side distance.
 if(delta*delta<=*d)kd_visit(s,far,v,d,id);
}
static uint32_t search_nearest(const Search*s,const POINT4D*v,uint32_t k,int method){
 double d=DBL_MAX;uint32_t id=0;
 if(method==1){kd_visit(s,s->root,v,&d,&id);return id;}
 // Sorted-axis exact slab search. Every point farther in this coordinate
 // has squared Euclidean distance at least the squared axis difference.
 int a=s->axis;double x=coord(v,a);
 if(method==3){
  const double *av=s->axisvals;
  int lo=0,hi=k;while(lo<hi){int m=lo+(hi-lo)/2;if(av[m]<x)lo=m+1;else hi=m;}
  int l=lo-1,r=lo;
  bool left=l>=0&&(r>=(int)k||x-av[l]<=av[r]-x);
  for(int pass=0;pass<2;pass++){
   if(left){for(int q=l;q>=0;q--){double delta=av[q]-x;if(delta*delta>d)break;
    double z=distance3d_sqr_pt4d_pt4d(v,s->sorted+q);uint32_t j=s->idx[q];if(z<d||(z==d&&j<id)){d=z;id=j;}}}
   else {for(int q=r;q<(int)k;q++){double delta=av[q]-x;if(delta*delta>d)break;
    double z=distance3d_sqr_pt4d_pt4d(v,s->sorted+q);uint32_t j=s->idx[q];if(z<d||(z==d&&j<id)){d=z;id=j;}}}
   left=!left;
  }
  return id;
 }
 int lo=0,hi=k;while(lo<hi){int m=lo+(hi-lo)/2;if(coord(s->c+s->idx[m],a)<x)lo=m+1;else hi=m;}
 int l=lo-1,r=lo;
 while(l>=0||r<(int)k){
  double dl=l>=0?coord(s->c+s->idx[l],a)-x:INFINITY;
  double dr=r<(int)k?coord(s->c+s->idx[r],a)-x:INFINITY;
  dl*=dl;dr*=dr;
  if(dl>d&&dr>d)break;
  if(l>=0&&(r>=(int)k||dl<=dr)){consider(v,s->c,s->idx[l--],&d,&id);}
  else if(r<(int)k){consider(v,s->c,s->idx[r++],&d,&id);}
  else break;
 }
 return id;
}
