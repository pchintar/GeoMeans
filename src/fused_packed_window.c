/* Experimental guarded PostgreSQL 17 execution fusion for the existing
 * weighted E-Means benchmark. No changes to the solver or SQL function.
 * Only top-level, unpartitioned, two-column bigint-ID / label output is
 * rewritten. Unsupported plans retain the normal WindowAgg. */
#include "packed_window.c"
#include "optimizer/planner.h"
#include "nodes/extensible.h"
#include "nodes/makefuncs.h"
#include "nodes/nodeFuncs.h"
#include "optimizer/tlist.h"
#include "parser/parsetree.h"
#include "executor/executor.h"
#include "executor/tuptable.h"
#include "utils/lsyscache.h"
#include "utils/guc.h"
#include "catalog/pg_type_d.h"
#include "catalog/namespace.h"
#include "commands/explain.h"
#include "nodes/parsenodes.h"
#include "catalog/pg_constraint.h"
#include "catalog/pg_class.h"
#include "catalog/pg_inherits.h"
#include "access/sysattr.h"
#include "access/stratnum.h"

typedef struct {
 CustomScanState css;
 PlanState *child;
 MemoryContext bufctx;
 uint32_t n,pos,cap,k;
 int idattr,gattr,idout;
 int64 *ids;
 uint8_t *labels8;
 uint16_t *labels16;
 uint32_t *labels32;
 bool ready,presort,descending,ids_packed;
 size_t idbyte;uint64_t idbase;unsigned idwidth;
} FusedState;
static bool fused_enabled=true;
static bool fused_verify=false;
static bool compact_sort=false;
static bool pack_ids=false;
static planner_hook_type previous_planner;
static CustomScanMethods fused_plan_methods;

static void fused_begin(CustomScanState *css,EState *estate,int eflags){
 FusedState *s=(FusedState*)css;
 CustomScan *cs=(CustomScan*)css->ss.ps.plan;
 s->idattr=intVal(list_nth(cs->custom_private,0));
 s->gattr=intVal(list_nth(cs->custom_private,1));
 s->k=intVal(list_nth(cs->custom_private,2));
 s->idout=intVal(list_nth(cs->custom_private,3));
 s->presort=intVal(list_nth(cs->custom_private,4))!=0;
 s->descending=intVal(list_nth(cs->custom_private,4))==2;
 if(eflags&(EXEC_FLAG_BACKWARD|EXEC_FLAG_MARK))elog(ERROR,"fused benchmark only supports forward scan");
 s->child=ExecInitNode(linitial(cs->custom_plans),estate,eflags);
 css->custom_ps=list_make1(s->child);
 s->bufctx=AllocSetContextCreate(estate->es_query_cxt,"Fused E-Means buffers",ALLOCSET_DEFAULT_SIZES);
}
/* In-place MSD radix sort of the existing ID and point arrays.
 * Signed int64 ordering is mapped to unsigned by flipping the sign bit.
 * No per-row permutation, second point array, or additional materialization. */
static inline unsigned digit64(int64 v,int shift){
 return (((uint64_t)v)^UINT64CONST(0x8000000000000000))>>shift & 255;
}
static void compact_radix(int64 *ids,POINT4D *x,uint32_t n,int shift){
 if(n<2||shift<0)return;
 if(n<=24){
  for(uint32_t i=1;i<n;i++){
   int64 v=ids[i];POINT4D p=x[i];uint32_t j=i;
   while(j>0&&ids[j-1]>v){ids[j]=ids[j-1];x[j]=x[j-1];j--;}
   ids[j]=v;x[j]=p;
  }
  return;
 }
 if(n>=4096)CHECK_FOR_INTERRUPTS();
 uint32_t count[256]={0},next[256],end[256];
 for(uint32_t i=0;i<n;i++)count[digit64(ids[i],shift)]++;
 uint32_t pos=0;
 for(unsigned b=0;b<256;b++){next[b]=pos;pos+=count[b];end[b]=pos;}
 for(unsigned b=0;b<256;b++){
  while(next[b]<end[b]){
   uint32_t i=next[b];
   unsigned d=digit64(ids[i],shift);
   if(d==b){next[b]++;continue;}
   uint32_t j=next[d]++;
   int64 a=ids[i];ids[i]=ids[j];ids[j]=a;
   POINT4D p=x[i];x[i]=x[j];x[j]=p;
  }
 }
 for(unsigned b=0;b<256;b++)if(count[b]>1)
  compact_radix(ids+end[b]-count[b],x+end[b]-count[b],count[b],shift-8);
}
/* In-place lossless block offsets after sorting and before solver allocation.
 * One small fixed stack buffer protects unread IDs in the active block.
 * Skip packing unless every written prefix fits and total is smaller. */
#define IDBLOCK 128
static unsigned id_width(uint64_t d){unsigned w=0;while(d){w++;d>>=8;}return w;}
static inline void put_offset(unsigned char *p,uint64_t d,unsigned w){
 #if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
 memcpy(p,&d,w);
 #else
 for(unsigned j=0;j<w;j++)p[j]=(unsigned char)(d>>(8*j));
 #endif
}
static inline uint64_t get_offset(const unsigned char*p,unsigned w){
 uint64_t d=0;
 #if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
 memcpy(&d,p,w);
 #else
 for(unsigned j=0;j<w;j++)d|=(uint64_t)p[j]<<(8*j);
 #endif
 return d;
}
static size_t id_pack(FusedState*s){
 uint32_t n=s->n;size_t bytes=0;
 for(uint32_t i=0;i<n;i+=IDBLOCK){
  uint32_t len=Min(IDBLOCK,n-i);
  int64 lo=s->ids[i],hi=s->ids[i+len-1];if(hi<lo)return 0;
  unsigned w=id_width((uint64_t)hi-(uint64_t)lo);
  bytes+=9+(size_t)len*w;if(bytes>(size_t)(i+len)*8)return 0;
 }
 if(bytes>=(size_t)n*8)return 0;
 unsigned char*p=(unsigned char*)s->ids;size_t pos=0;
 for(uint32_t i=0;i<n;i+=IDBLOCK){
  int64 tmp[IDBLOCK];uint32_t len=Min(IDBLOCK,n-i);
  memcpy(tmp,s->ids+i,len*8);
  uint64_t lo=(uint64_t)tmp[0];unsigned w=id_width((uint64_t)tmp[len-1]-lo);
  memcpy(p+pos,&lo,8);p[pos+8]=w;pos+=9;
  for(uint32_t j=0;j<len;j++){put_offset(p+pos,(uint64_t)tmp[j]-lo,w);pos+=w;}
 }
 Assert(pos==bytes);
 s->ids=repalloc(s->ids,bytes);s->ids_packed=true;s->idbyte=0;
 return bytes;
}
static inline int64 id_at(FusedState*s,uint32_t i){
 if(!s->ids_packed)return s->ids[i];
 const unsigned char*p=(const unsigned char*)s->ids;
 if(i%IDBLOCK==0){memcpy(&s->idbase,p+s->idbyte,8);s->idwidth=p[s->idbyte+8];s->idbyte+=9;}
 uint64_t bits=s->idbase+get_offset(p+s->idbyte,s->idwidth);s->idbyte+=s->idwidth;
 int64 result;memcpy(&result,&bits,8);return result;
}
static void fused_load(FusedState *s){
 MemoryContext prev=MemoryContextSwitchTo(s->bufctx);
 uint32_t cap=(uint32_t)Min(10000000.0,fmax(1024.0,ceil(s->child->plan->plan_rows)));
 POINT4D *x=palloc((Size)cap*sizeof(*x));
 s->ids=palloc((Size)cap*sizeof(*s->ids));s->cap=cap;
 PGFunction fx=load_external_function("$libdir/postgis-3","LWGEOM_x_point",true,NULL);
 PGFunction fy=load_external_function("$libdir/postgis-3","LWGEOM_y_point",true,NULL);
 PGFunction fz=load_external_function("$libdir/postgis-3","LWGEOM_z_point",true,NULL);
 PGFunction fm=load_external_function("$libdir/postgis-3","LWGEOM_m_point",true,NULL);
 double start=sec(); uint32_t fastcount=0;
 GeometryReader reader={0};bool missing=false;
 while(true){
  CHECK_FOR_INTERRUPTS();
  TupleTableSlot *t=ExecProcNode(s->child);
  if(TupIsNull(t))break;
  if(s->n==s->cap){
   if(s->cap>=INT_MAX/2)elog(ERROR,"fused prototype partition too large");
   s->cap+=s->cap/2;
   x=repalloc(x,(Size)s->cap*sizeof(*x));
   s->ids=repalloc(s->ids,(Size)s->cap*sizeof(*s->ids));
  }
  bool nul;
  Datum id=slot_getattr(t,s->idattr,&nul);
  if(nul)elog(ERROR,"fused prototype requires non-null ID");
  s->ids[s->n]=DatumGetInt64(id);
  Datum g=slot_getattr(t,s->gattr,&nul);
  POINT4D *v=x+s->n;
  if(nul){*v=(POINT4D){0};missing=true;}
  else {
   bool fast=pointzm_fast(g,v);fastcount+=fast;
   if(!fast){if(!read_geometry(&reader,g,v))missing=true;}
   else {
    if(fused_verify){
     POINT4D z={DatumGetFloat8(DirectFunctionCall1(fx,g)),DatumGetFloat8(DirectFunctionCall1(fy,g)),DatumGetFloat8(DirectFunctionCall1(fz,g)),DatumGetFloat8(DirectFunctionCall1(fm,g))};
     if(memcmp(v,&z,sizeof(z)))elog(ERROR,"fused point decoder mismatch");
    }
    if(!isfinite(v->x)||!isfinite(v->y)||!isfinite(v->z)||!isfinite(v->m)||v->m<=0)elog(ERROR,"invalid POINTZM");
   }
  }
  s->n++;
 }
 reader_free(&reader);
 double ingest=sec()-start;
 double sort_time=0;
 if(s->presort&&s->n>1){
  double st=sec();int64 lo=s->ids[0],hi=lo;bool ordered=true;
  for(uint32_t i=1;i<s->n;i++){
   if(s->ids[i]<lo)lo=s->ids[i];if(s->ids[i]>hi)hi=s->ids[i];
   if(s->ids[i]<=s->ids[i-1])ordered=false;
  }
  uint64_t diff=(uint64_t)lo^(uint64_t)hi;
  if(!ordered&&diff){int shift=56;while(shift>0&&!(diff>>shift))shift-=8;compact_radix(s->ids,x,s->n,shift);}
  for(uint32_t i=1;i<s->n;i++)if(s->ids[i]<=s->ids[i-1])elog(ERROR,"compact sort requires distinct ordered IDs");
  if(s->descending)for(uint32_t i=0;i<s->n/2;i++){
   uint32_t j=s->n-1-i;int64 id=s->ids[i];s->ids[i]=s->ids[j];s->ids[j]=id;
   POINT4D v=x[i];x[i]=x[j];x[j]=v;
  }
  sort_time=sec()-st;
 }
 if(s->n==0){pfree(x);pfree(s->ids);s->ids=NULL;s->ready=true;MemoryContextSwitchTo(prev);return;}
 if(s->k<1||s->k>s->n)elog(ERROR,"K (%u) must be smaller than the number of rows in the group (%u)",s->k,s->n);
 double pack_t=sec();size_t idbytes=pack_ids&&s->presort&&!s->descending?id_pack(s):0;double pack_time=sec()-pack_t;
 Phases ph={0};uint32_t k=s->k,n=s->n;
 uint32_t *labels;
 if(!missing&&k>1&&k<n){
  POINT4D *c=palloc0(k*sizeof(*c));
  double tt=sec();
  if(n>=4096&&k>=8)lazy_seed(x,n,c,k,n>=1000000?256:64);
  else kmeans_init(x,n,c,k);
  ph.init=sec()-tt;
  labels=palloc((Size)n*sizeof(*labels));
  weighted_emeans(x,n,k,c,labels,3,.0625,1234,0,fused_verify?7:3,&ph);
  pfree(c);
 }else{
  labels=palloc((Size)n*sizeof(*labels));
  solve_partition(x,n,k,labels,0,fused_verify,missing);
 }
 pfree(x);
 if(!missing&&k<=256){s->labels8=palloc(n);for(uint32_t i=0;i<n;i++)s->labels8[i]=labels[i];pfree(labels);}
 else if(!missing&&k<=65536){s->labels16=palloc((Size)n*2);for(uint32_t i=0;i<n;i++)s->labels16[i]=labels[i];pfree(labels);}
 else s->labels32=labels;
 elog(NOTICE,"FUSED n=%u k=%u decoded=%u kernel=%d ingest=%.6f compact_sort=%.6f id_pack=%.6f idbytes=%zu init=%.6f shuffle=%.6f train=%.6f final=%.6f",n,k,fastcount,packed_select(packed_request,k),ingest,sort_time,pack_time,idbytes,ph.init,ph.shuffle,ph.train,ph.closing);
 s->ready=true;MemoryContextSwitchTo(prev);
}
static TupleTableSlot *fused_exec(CustomScanState *css){
 FusedState *s=(FusedState*)css;
 if(!s->ready)fused_load(s);
 TupleTableSlot *slot=css->ss.ps.ps_ResultTupleSlot;
 ExecClearTuple(slot);
 if(s->pos>=s->n)return slot;
 uint32_t i=s->pos++,label=s->labels8?s->labels8[i]:s->labels16?s->labels16[i]:s->labels32[i];
 slot->tts_values[s->idout]=Int64GetDatum(id_at(s,i));
 slot->tts_values[1-s->idout]=Int32GetDatum(label);
 slot->tts_isnull[0]=slot->tts_isnull[1]=false;
 return ExecStoreVirtualTuple(slot);
}
static void fused_end(CustomScanState *css){
 FusedState *s=(FusedState*)css;
 ExecEndNode(s->child);
 MemoryContextDelete(s->bufctx);
}
static void fused_rescan(CustomScanState *css){
 FusedState *s=(FusedState*)css;
 MemoryContextReset(s->bufctx);
 s->n=s->pos=s->cap=0;s->ids_packed=false;s->idbyte=0;s->ids=NULL;s->labels8=NULL;s->labels16=NULL;s->labels32=NULL;s->ready=false;
 ExecReScan(s->child);
}
static CustomExecMethods fused_exec_methods={
 .CustomName="FusedEmeans",
 .BeginCustomScan=fused_begin,.ExecCustomScan=fused_exec,
 .EndCustomScan=fused_end,.ReScanCustomScan=fused_rescan
};
static Node *fused_create(CustomScan *cs){
 FusedState *s=palloc0(sizeof(*s));
 NodeSetTag(&s->css,T_CustomScanState);
 s->css.methods=&fused_exec_methods;
 return (Node*)s;
}
static CustomScanMethods fused_plan_methods={.CustomName="FusedEmeans",.CreateCustomScanState=fused_create};
static bool correct_function(Oid f){
 char *name=get_func_name(f);
 char *ns=get_namespace_name(get_func_namespace(f));
 return name&&ns&&strcmp(name,"st_clusterkmeans")==0&&strcmp(ns,"nextopt")==0;
}
static PlannedStmt *fused_planner(Query *parse,const char *query_string,int cursorOptions,ParamListInfo boundParams){
 PlannedStmt *ps=previous_planner?previous_planner(parse,query_string,cursorOptions,boundParams):standard_planner(parse,query_string,cursorOptions,boundParams);
 if(!fused_enabled||cursorOptions & CURSOR_OPT_SCROLL||parse->commandType!=CMD_SELECT||parse->hasModifyingCTE||ps->rowMarks||ps->subplans||ps->parallelModeNeeded||!IsA(ps->planTree,WindowAgg))return ps;
 WindowAgg *w=(WindowAgg*)ps->planTree;Plan *p=&w->plan;
 if(w->partNumCols!=0||w->ordNumCols>1||w->runCondition||p->qual||p->righttree||!p->lefttree||list_length(p->targetlist)!=2)return ps;
 Var *id=NULL;WindowFunc *wf=NULL;int idout=-1;ListCell *lc;
 foreach(lc,p->targetlist){
  TargetEntry *te=lfirst_node(TargetEntry,lc);
  if(te->resjunk)return ps;
  if(IsA(te->expr,Var)&&!id){id=(Var*)te->expr;idout=te->resno-1;}
  else if(IsA(te->expr,WindowFunc)&&!wf)wf=(WindowFunc*)te->expr;
  else return ps;
 }
 if(!id||id->varno!=OUTER_VAR||id->vartype!=INT8OID||(w->ordNumCols==1&&id->varattno!=w->ordColIdx[0])||idout<0||idout>1||!wf||wf->wintype!=INT4OID||wf->winagg||wf->winref!=w->winref||!correct_function(wf->winfnoid)||list_length(wf->args)!=3)return ps;
 Node *gn=linitial(wf->args),*kn=lsecond(wf->args),*rn=lthird(wf->args);
 if(!IsA(gn,Var)||!IsA(kn,Const)||!IsA(rn,Const))return ps;
 Var *g=(Var*)gn;Const *kc=(Const*)kn,*rc=(Const*)rn;
 if(g->varno!=OUTER_VAR||g->varattno<=0||kc->consttype!=INT4OID||kc->constisnull||rc->consttype!=FLOAT8OID||(!rc->constisnull&&DatumGetFloat8(rc->constvalue)>0.0))return ps;
 
 int32 k=DatumGetInt32(kc->constvalue);if(k<1)return ps;
 /* Guard supported child shapes. Resolve simple Sort target Vars to
  * underlying base-relation Vars for EXPLAIN's output deparser. */
 Plan *base=p->lefttree;
 if(IsA(base,Sort))base=base->lefttree;
 if(!base||!(IsA(base,IndexScan)||IsA(base,SeqScan)))return ps;
 TargetEntry *idte=get_tle_by_resno(p->lefttree->targetlist,id->varattno);
 TargetEntry *gte=get_tle_by_resno(p->lefttree->targetlist,g->varattno);
 if(!idte||!gte||!IsA(idte->expr,Var)||!IsA(gte->expr,Var))return ps;
 if(base!=p->lefttree){
  Var *a=(Var*)idte->expr,*b=(Var*)gte->expr;
  if(a->varno!=OUTER_VAR||b->varno!=OUTER_VAR)return ps;
  idte=get_tle_by_resno(base->targetlist,a->varattno);
  gte=get_tle_by_resno(base->targetlist,b->varattno);
 }
 if(!idte||!gte||!IsA(idte->expr,Var)||!IsA(gte->expr,Var)
    ||((Var*)idte->expr)->varno<=0||((Var*)gte->expr)->varno<=0)return ps;
  /* Optional scan fusion: remove the upstream sort / index traversal only
  * for a single unfiltered base relation with a unique bigint primary key
  * and ascending or descending ORDER BY it. An unordered, single-table
  * primary-key query can also consume its original scan order. */
 int presort=0;bool eligible=false;
 Plan *input=p->lefttree;
 int inid=id->varattno,ing=g->varattno;
 if(compact_sort&&!parse->hasRowSecurity&&parse->jointree&&!parse->jointree->quals
    &&list_length(parse->jointree->fromlist)==1&&list_length(parse->windowClause)==1
    &&base->qual==NIL&&list_length(base->targetlist)==2){
  WindowClause *wc=linitial_node(WindowClause,parse->windowClause);
  RangeTblEntry *rte=rt_fetch(((Scan*)base)->scanrelid,ps->rtable);
  Oid cno=InvalidOid,opf,typ;int16 strategy;
  if(rte->rtekind==RTE_RELATION&&rte->relkind==RELKIND_RELATION
     &&list_length(wc->orderClause)<=1&&!has_subclass(rte->relid)){
   SortGroupClause *sg=wc->orderClause?linitial_node(SortGroupClause,wc->orderClause):NULL;
   Bitmapset *pk=get_primary_key_attnos(rte->relid,false,&cno);
   int att=((Var*)idte->expr)->varattno;
   bool ordered=sg&&get_ordering_op_properties(sg->sortop,&opf,&typ,&strategy)
       &&typ==INT8OID&&(strategy==BTLessStrategyNumber||strategy==BTGreaterStrategyNumber);
   bool idxsafe=true;
   if(IsA(base,IndexScan)){
    IndexScan *is=(IndexScan*)base;
    idxsafe=!is->indexqual&&!is->indexorderby&&OidIsValid(cno)&&is->indexid==get_constraint_index(cno);
   }
   if(idxsafe&&bms_num_members(pk)==1&&bms_is_member(att-FirstLowInvalidHeapAttributeNumber,pk)){
    if(!sg&&w->ordNumCols==0)eligible=true;
    else if(ordered){eligible=true;
    if(IsA(base,IndexScan)){
     SeqScan *sq=makeNode(SeqScan);sq->scan=*(Scan*)base;NodeSetTag(sq,T_SeqScan);
     input=&sq->scan.plan;
    }else input=base;
    inid=idte->resno;ing=gte->resno;presort=strategy==BTGreaterStrategyNumber?2:1;
    }
   }
   bms_free(pk);
  }
 }
 if(!eligible)return ps;
 CustomScan *cs=makeNode(CustomScan);
 cs->scan.plan=*p;NodeSetTag(cs,T_CustomScan);
 cs->scan.plan.lefttree=NULL;cs->scan.plan.righttree=NULL;
 cs->custom_plans=list_make1(input);
 cs->custom_private=list_make5(makeInteger(inid),makeInteger(ing),makeInteger(k),makeInteger(idout),makeInteger(presort));
 cs->custom_scan_tlist=copyObject(p->targetlist);
 cs->custom_relids=bms_make_singleton(((Scan*)base)->scanrelid);
 foreach(lc,cs->custom_scan_tlist){
  TargetEntry *te=lfirst_node(TargetEntry,lc);
  if(IsA(te->expr,Var))te->expr=copyObject(idte->expr);
  else {WindowFunc *f=(WindowFunc*)te->expr;linitial(f->args)=copyObject(gte->expr);}
 }
 cs->scan.plan.targetlist=NIL;
 foreach(lc,p->targetlist){
  TargetEntry *te=lfirst_node(TargetEntry,lc);
  Var *v=makeVar(INDEX_VAR,te->resno,exprType((Node*)te->expr),exprTypmod((Node*)te->expr),exprCollation((Node*)te->expr),0);
  cs->scan.plan.targetlist=lappend(cs->scan.plan.targetlist,makeTargetEntry((Expr*)v,te->resno,te->resname,false));
 }
 cs->methods=&fused_plan_methods;
 ps->planTree=&cs->scan.plan;
 return ps;
}
void _PG_init(void){
 DefineCustomBoolVariable("emeans_fused.enabled","Enable guarded fused execution.",NULL,&fused_enabled,true,PGC_USERSET,0,NULL,NULL,NULL);
 DefineCustomBoolVariable("emeans_fused.verify","Verify individual assignments and point decoding.",NULL,&fused_verify,false,PGC_USERSET,0,NULL,NULL,NULL);
 DefineCustomBoolVariable("emeans_fused.compact_sort","Use compact in-place sorting on guarded primary-key scans.",NULL,&compact_sort,false,PGC_USERSET,0,NULL,NULL,NULL);
 DefineCustomIntVariable("emeans_fused.search_kernel","0=original, 1=scalar packed rank, 2=SSE2, 3=AVX2 with fallback.",NULL,&packed_request,0,0,3,PGC_USERSET,0,NULL,NULL,NULL);
 DefineCustomBoolVariable("emeans_fused.pack_ids","Losslessly pack sorted IDs before training.",NULL,&pack_ids,false,PGC_USERSET,0,NULL,NULL,NULL);
 RegisterCustomScanMethods(&fused_plan_methods);
 previous_planner=planner_hook;planner_hook=fused_planner;
}
