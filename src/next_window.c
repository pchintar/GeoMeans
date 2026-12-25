#include "postgres.h"
#include "fmgr.h"
#include "windowapi.h"
#include "miscadmin.h"
#include "utils/memutils.h"
#include <limits.h>
#include "varatt.h"
#include "core.h"
#include "next_extra.h"
#include "lazy_init.h"

PG_MODULE_MAGIC;
PG_FUNCTION_INFO_V1(next_cluster);
PG_FUNCTION_INFO_V1(next_st_cluster);

typedef struct {bool done; uint8_t width; unsigned char labels[FLEXIBLE_ARRAY_MEMBER];} EContext;
static uint32_t label_at(const EContext *c,uint32_t i){
 if(c->width==1)return c->labels[i];
 if(c->width==2){uint16_t v;memcpy(&v,c->labels+2*(size_t)i,2);return v;}
 uint32_t v;memcpy(&v,c->labels+4*(size_t)i,4);return v;
}

static uint64_t rng;
static double uniform01(void) {rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return (rng>>11)*0x1.0p-53;}
static void weighted_emeans(POINT4D*x,uint32_t n,uint32_t k,POINT4D*c,uint32_t*a,int epochs,double factor,uint64_t seed,int polish,int mode,Phases *ph){
 POINT4D *m=palloc0(k*sizeof(*m)),*b=palloc0(k*sizeof(*b)),*last=palloc0(k*sizeof(*last));
 double *r=palloc0(k*sizeof(*r));
 double t;int method=mode&3;bool verify=mode&4;
 Search sr={0};if(method){sr.idx=palloc(k*sizeof(uint32_t));if(method==1)sr.nodes=palloc(k*sizeof(KDNode));if(method==3){sr.sorted=palloc(k*sizeof(POINT4D));sr.axisvals=palloc(k*sizeof(double));}}
 double batchraw=.00181075*pow(k,-.023788)*pow(n,1.028066)*pow(epochs,.900220)*factor;
 uint32_t B=(uint32_t)pow(2,round(log2(batchraw)));if(B>n/2)B=n/2;if(!B)B=1;
 double alpha0=fmin(1,fmax(.0001,1.1171*pow(k,-.5596)*pow(B,.9644)*pow(n,-.4310)*pow(epochs,-.1379)));
 uint32_t *order=a; // reuse label storage until final assignment
 int steps=epochs*((n+B-1)/B),step=0;
 rng=seed?seed:1234;
 for(uint32_t j=0;j<k;j++){m[j]=c[j];m[j].m=0x1p-16;m[j].x*=m[j].m;m[j].y*=m[j].m;m[j].z*=m[j].m;}
 for(int p=0;p<epochs;p++){
  CHECK_FOR_INTERRUPTS();t=sec();
  for(uint32_t i=0;i<n;i++)order[i]=i;
  for(uint32_t i=n-1;i>0;i--){uint32_t j=(uint32_t)(uniform01()*(i+1));uint32_t q=order[i];order[i]=order[j];order[j]=q;}
  ph->shuffle+=sec()-t;t=sec();
  for(uint32_t begin=0;begin<n;begin+=B){
   memset(b,0,k*sizeof(*b));
   uint32_t end=Min(begin+B,n);
   if(method){if(method==3)init_search_warm(&sr,c,k);else init_search(&sr,c,k,method);}
   for(uint32_t ii=begin;ii<end;ii++){
    #if defined(__GNUC__) || defined(__clang__)
    if(ii+8<end)__builtin_prefetch(x+order[ii+8],0,1);
#endif
    const POINT4D*v=x+order[ii];
    uint32_t id=method?search_nearest(&sr,v,k,method):near_scalar(v,c,k);
    if(verify&&id!=near_scalar(v,c,k))elog(ERROR,"portable assignment mismatch");
    addmass(b+id,v);
   }
   double al=alpha0*(.1+.9*.5*(1+cos(M_PI*step/fmax(1,steps)))),de=1-al;step++;
   for(uint32_t j=0;j<k;j++){
    m[j].x=de*m[j].x+al*b[j].x;m[j].y=de*m[j].y+al*b[j].y;m[j].z=de*m[j].z+al*b[j].z;m[j].m=de*m[j].m+al*b[j].m;
    if(m[j].m>0){c[j].x=m[j].x/m[j].m;c[j].y=m[j].y/m[j].m;c[j].z=m[j].z/m[j].m;}
    if(p==epochs-1){last[j].x+=b[j].x;last[j].y+=b[j].y;last[j].z+=b[j].z;last[j].m+=b[j].m;}
   }
  }
  ph->train+=sec()-t;
 }
 t=sec();
 for(uint32_t j=0;j<k;j++)if(last[j].m>0){c[j].x=last[j].x/last[j].m;c[j].y=last[j].y/last[j].m;c[j].z=last[j].z/last[j].m;}
 if(method){if(method==3)init_search_warm(&sr,c,k);else init_search(&sr,c,k,method);}
 for(uint32_t i=0;i<n;i++){
  uint32_t id=method?search_nearest(&sr,x+i,k,method):near_scalar(x+i,c,k);
  if(verify&&id!=near_scalar(x+i,c,k))elog(ERROR,"portable final mismatch");
  a[i]=id;
 }
 for(int p=0;p<polish;p++){CHECK_FOR_INTERRUPTS();update_means(x,a,n,c,k);if(update_r(x,a,n,c,r,k))break;}
 ph->closing=sec()-t;
 pfree(m);pfree(b);pfree(last);pfree(r);if(method){pfree(sr.idx);if(sr.nodes)pfree(sr.nodes);if(sr.sorted)pfree(sr.sorted);if(sr.axisvals)pfree(sr.axisvals);}
}
static Datum portable_impl(FunctionCallInfo fcinfo,bool stock_signature){
 WindowObject win=PG_WINDOW_OBJECT();
 int64 pos=WinGetCurrentPosition(win);
 // The partition buffer has already been allocated on the first row.
 if(pos>0){EContext *prior=WinGetPartitionLocalMemory(win,sizeof(EContext));if(prior->done)PG_RETURN_INT32(label_at(prior,pos));}
 double start=sec();
 int64 n64=WinGetPartitionRowCount(win);
 double spool=sec()-start;
 if(n64<1||n64>INT_MAX)elog(ERROR,"invalid partition size");
 uint32_t n=(uint32_t)n64;
 { EContext *ctx;
  bool nul,out;
  int k=DatumGetInt32(WinGetFuncArgCurrent(win,1,&nul));if(nul||k<1||k>n)elog(ERROR,"invalid k");
  int epochs=stock_signature?3:DatumGetInt32(WinGetFuncArgCurrent(win,2,&nul));if(nul||epochs<0||epochs>100)elog(ERROR,"invalid epochs");
  double factor=stock_signature?0.0625:DatumGetFloat8(WinGetFuncArgCurrent(win,3,&nul));if(nul||!isfinite(factor)||factor<=0||factor>1)elog(ERROR,"invalid batch factor");
  uint64_t seed=stock_signature?1234:DatumGetInt64(WinGetFuncArgCurrent(win,4,&nul));if(nul)elog(ERROR,"null seed");
  int polish=stock_signature?0:DatumGetInt32(WinGetFuncArgCurrent(win,5,&nul));if(nul||polish<0||polish>1000)elog(ERROR,"invalid polish");
  int mode=stock_signature?3:DatumGetInt32(WinGetFuncArgCurrent(win,6,&nul));if(nul||mode<0||mode>7)elog(ERROR,"invalid mode");
  if(stock_signature){double radius=DatumGetFloat8(WinGetFuncArgCurrent(win,2,&nul));if(nul||radius!=0)elog(ERROR,"portable experiment supports only max_radius=0");}
  PGFunction fx=load_external_function("$libdir/postgis-3","LWGEOM_x_point",true,NULL);
  PGFunction fy=load_external_function("$libdir/postgis-3","LWGEOM_y_point",true,NULL);
  PGFunction fz=load_external_function("$libdir/postgis-3","LWGEOM_z_point",true,NULL);
  PGFunction fm=load_external_function("$libdir/postgis-3","LWGEOM_m_point",true,NULL);
  POINT4D*x=palloc(n*sizeof(*x));double extract_start=sec();uint32_t fast_count=0;
  for(uint32_t i=0;i<n;i++){
   Datum geom=WinGetFuncArgInPartition(win,0,i,WINDOW_SEEK_HEAD,false,&nul,&out);
   if(nul||out)elog(ERROR,"prototype requires non-null POINTZM");
   bool fast=pointzm_fast(geom,x+i);
   fast_count+=fast;
   if(!fast||(mode&4)){
    POINT4D z=(POINT4D){DatumGetFloat8(DirectFunctionCall1(fx,geom)),DatumGetFloat8(DirectFunctionCall1(fy,geom)),DatumGetFloat8(DirectFunctionCall1(fz,geom)),DatumGetFloat8(DirectFunctionCall1(fm,geom))};
    if(fast&&memcmp(&z,x+i,sizeof(z)))elog(ERROR,"geometry fast path mismatch");
    if(!fast)x[i]=z;
   }
   if(!isfinite(x[i].x)||!isfinite(x[i].y)||!isfinite(x[i].z)||!isfinite(x[i].m)||x[i].m<=0)elog(ERROR,"invalid POINTZM");
  }
  double extract=sec()-extract_start;Phases ph={0};
  // Allocate result labels only after the O(n) initialization workspace is freed.
  POINT4D *c=palloc0(k*sizeof(*c));double init_t=sec();
  if(n>=4096&&k>=8)lazy_seed(x,n,c,k,n>=1000000?256:64);
  else kmeans_init(x,n,c,k);
  ph.init=sec()-init_t;
  uint32_t *labels=palloc((size_t)n*sizeof(uint32_t));
  if(epochs==0)elog(ERROR,"this portable experiment implements E-Means only");
  weighted_emeans(x,n,k,c,labels,epochs,factor,seed,polish,mode,&ph);
  pfree(c);
  elog(NOTICE,"PROFILE n=%u k=%d mode=%d decoded=%u spool=%.6f extract=%.6f init=%.6f shuffle=%.6f train=%.6f final=%.6f",n,k,mode,fast_count,spool,extract,ph.init,ph.shuffle,ph.train,ph.closing);
  pfree(x);
  uint8_t width=k<=256?1:k<=65536?2:4;
  ctx=(EContext*)WinGetPartitionLocalMemory(win,sizeof(EContext)+(size_t)n*width);
  ctx->width=width;
  if(width==1)for(uint32_t i=0;i<n;i++)ctx->labels[i]=(uint8_t)labels[i];
  else if(width==2)for(uint32_t i=0;i<n;i++){uint16_t v=labels[i];memcpy(ctx->labels+2*(size_t)i,&v,2);}
  else memcpy(ctx->labels,labels,n*sizeof(uint32_t));
  pfree(labels);ctx->done=true;
  PG_RETURN_INT32(label_at(ctx,pos));
 }
}

Datum next_cluster(PG_FUNCTION_ARGS){return portable_impl(fcinfo,false);}
Datum next_st_cluster(PG_FUNCTION_ARGS){return portable_impl(fcinfo,true);}
