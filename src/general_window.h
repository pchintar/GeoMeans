#include "utils/guc.h"
typedef struct {bool done,isnull;int32 labels[FLEXIBLE_ARRAY_MEMBER];} GeneralContext;
static Datum general_window(FunctionCallInfo fcinfo){
 WindowObject win=PG_WINDOW_OBJECT();
 int64 pos=WinGetCurrentPosition(win),rows=WinGetPartitionRowCount(win);
 if(rows<1||rows>INT_MAX)elog(ERROR,"invalid partition size");
 uint32_t n=(uint32_t)rows;
 GeneralContext*ctx=WinGetPartitionLocalMemory(win,offsetof(GeneralContext,labels)+(Size)n*sizeof(int32));
 if(!ctx->done){
  bool nul,out;
  Datum kd=WinGetFuncArgCurrent(win,1,&nul);
  int32 k=nul?0:DatumGetInt32(kd);
  if(k<=0){ctx->done=ctx->isnull=true;PG_RETURN_NULL();}
  if(k>n)elog(ERROR,"K (%d) must be smaller than the number of rows in the group (%u)",k,n);
  Datum rd=WinGetFuncArgCurrent(win,2,&nul);
  double radius=nul?0:DatumGetFloat8(rd);
  if(radius<0)radius=0;
  if(isnan(radius))radius=0;
  GeometryReader reader={0};POINT4D*x=palloc((Size)n*sizeof(*x));bool missing=false;
  for(uint32_t i=0;i<n;i++){
   CHECK_FOR_INTERRUPTS();
   Datum geom=WinGetFuncArgInPartition(win,0,i,WINDOW_SEEK_HEAD,false,&nul,&out);
   if(nul||out){x[i]=(POINT4D){0};missing=true;}
   else if(!read_geometry(&reader,geom,x+i))missing=true;
  }
  reader_free(&reader);
  const char*check=GetConfigOption("emeans_fused.verify",true,false);
  solve_partition(x,n,k,(uint32_t*)ctx->labels,radius,check&&strcmp(check,"on")==0,missing);
  pfree(x);ctx->done=true;
 }
 if(ctx->isnull)PG_RETURN_NULL();
 PG_RETURN_INT32(ctx->labels[pos]);
}
