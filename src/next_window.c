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

#include "packed_search_final.h"
#include "packed_solver_final.h"
#include "general_geometry.h"
#include "general_solver.h"
#include "general_window.h"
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
Datum next_st_cluster(PG_FUNCTION_ARGS){packed_request=3;return general_window(fcinfo);}
