/* PostGIS 3.x geometry-to-object conversion. The normal POINTZM path remains
 * in pointzm_fast. The generic path uses PostGIS's own C entry points; each
 * conversion has a resettable scratch context to bound toasted/GEOS memory. */
#include "utils/builtins.h"
typedef struct {
 MemoryContext scratch;
 PGFunction empty,type,zm,x,y,z,m,centroid,box,min[3],max[3];
} GeometryReader;

static Datum geom_call(PGFunction f,Datum d,bool *null){
 LOCAL_FCINFO(call,1);
 InitFunctionCallInfoData(*call,NULL,1,InvalidOid,NULL,NULL);
 call->args[0].value=d;call->args[0].isnull=false;
 Datum result=f(call);*null=call->isnull;return result;
}
static void reader_init(GeometryReader *r){
 if(r->scratch)return;
 r->scratch=AllocSetContextCreate(CurrentMemoryContext,"GeoMeans geometry scratch",ALLOCSET_SMALL_SIZES);
#define LOAD(name) load_external_function("$libdir/postgis-3",name,true,NULL)
 r->empty=LOAD("LWGEOM_isempty");r->type=LOAD("geometry_geometrytype");
 r->zm=LOAD("LWGEOM_zmflag");r->x=LOAD("LWGEOM_x_point");r->y=LOAD("LWGEOM_y_point");
 r->z=LOAD("LWGEOM_z_point");r->m=LOAD("LWGEOM_m_point");
 r->centroid=LOAD("centroid");r->box=LOAD("LWGEOM_to_BOX3D");
 r->min[0]=LOAD("BOX3D_xmin");r->min[1]=LOAD("BOX3D_ymin");r->min[2]=LOAD("BOX3D_zmin");
 r->max[0]=LOAD("BOX3D_xmax");r->max[1]=LOAD("BOX3D_ymax");r->max[2]=LOAD("BOX3D_zmax");
#undef LOAD
}
/* The cached PostGIS GBOX is stored as outward-rounded float pairs. Native
 * k-means uses that cache when present, not a freshly calculated Box3D. */
static bool cached_xyz_box(Datum d,POINT4D *v){
 struct varlena *g=PG_DETOAST_DATUM_PACKED(d);
 const unsigned char *p=(const unsigned char*)VARDATA_ANY(g);
 Size len=VARSIZE_ANY_EXHDR(g);bool ok=false;
 if(len>=4 && (p[3]&5)==5 && !(p[3]&8)){
  Size offset=4;
  if((p[3]&0x40)&&(p[3]&0x10))offset+=8;
  if(len>=offset+24){
   float b[6];memcpy(b,p+offset,sizeof(b));
   v->x=((double)b[0]+b[1])/2;v->y=((double)b[2]+b[3])/2;v->z=((double)b[4]+b[5])/2;
   ok=true;
  }
 }
 if((void*)g!=DatumGetPointer(d))pfree(g);
 return ok;
}
static bool read_geometry(GeometryReader*r,Datum d,POINT4D*v){
 *v=(POINT4D){0,0,0,1};
 if(pointzm_fast(d,v))goto validate;
 /* Plain, nonempty GSERIALIZED v2 points (XY, XYZ, XYM). */
 {
  struct varlena*g=PG_DETOAST_DATUM_PACKED(d);
  const unsigned char*p=(const unsigned char*)VARDATA_ANY(g);
  Size len=VARSIZE_ANY_EXHDR(g);bool ok=false;
  if(len>=28&&p[3]>=0x40&&p[3]<=0x43){
   uint32_t type,count;unsigned flags=p[3]&3,nd=2+!!(flags&1)+!!(flags&2);
   memcpy(&type,p+4,4);memcpy(&count,p+8,4);
   if(type==1&&count==1&&len==12+8*nd){
    double a[4];memcpy(a,p+12,8*nd);
    v->x=a[0];v->y=a[1];if(flags&1)v->z=a[2];if(flags&2)v->m=a[nd-1];ok=true;
   }
  }
  if((void*)g!=DatumGetPointer(d))pfree(g);
  if(ok)goto validate;
 }
 reader_init(r);
 MemoryContext old=MemoryContextSwitchTo(r->scratch);
 bool nul,valid=true;
 if(DatumGetBool(geom_call(r->empty,d,&nul))||nul){valid=false;goto done;}
 Datum type=geom_call(r->type,d,&nul);
 if(nul){valid=false;goto done;}
 bool point=strcmp(TextDatumGetCString(type),"ST_Point")==0;
 int flags=DatumGetInt16(geom_call(r->zm,d,&nul));
 if(point||!(flags&2)){
  Datum obj=point?d:geom_call(r->centroid,d,&nul);
  if(nul||DatumGetBool(geom_call(r->empty,obj,&nul))||nul){valid=false;goto done;}
  v->x=DatumGetFloat8(geom_call(r->x,obj,&nul));
  v->y=DatumGetFloat8(geom_call(r->y,obj,&nul));
  if(point&&(flags&2))v->z=DatumGetFloat8(geom_call(r->z,obj,&nul));
  if(point&&(flags&1))v->m=DatumGetFloat8(geom_call(r->m,obj,&nul));
 }else if(!cached_xyz_box(d,v)){
  Datum box=geom_call(r->box,d,&nul);
  if(nul){valid=false;goto done;}
  double c[3];for(int i=0;i<3;i++){
   double lo=DatumGetFloat8(geom_call(r->min[i],box,&nul));
   double hi=DatumGetFloat8(geom_call(r->max[i],box,&nul));
   c[i]=(lo+hi)/2;
  }
  v->x=c[0];v->y=c[1];v->z=c[2];
 }
done:
 MemoryContextSwitchTo(old);MemoryContextReset(r->scratch);
 if(!valid){v->m=0;return false;}
validate:
 if(!isfinite(v->x)||!isfinite(v->y)||!isfinite(v->z)||!isfinite(v->m)||v->m<=0)
  elog(ERROR,"GeoMeans requires finite coordinates and strictly positive point weights");
 return true;
}
static void reader_free(GeometryReader*r){if(r->scratch)MemoryContextDelete(r->scratch);}
