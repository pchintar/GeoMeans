#include <stdbool.h>
#include <stdio.h>
#include <time.h>
#define Min(a,b) ((a)<(b)?(a):(b))
#define palloc malloc
#define palloc0(n) calloc(1,n)
#define pfree free
#define CHECK_FOR_INTERRUPTS() ((void)0)
#define ERROR 0
#define elog(l,...) do{fprintf(stderr,__VA_ARGS__);abort();}while(0)
#include "core_trace.h"
#include "cache_stand_extra.h"
#include "packed_search_final.h"
#include "solver_trace.h"
#include "lazy_init.h"
static double start;
static unsigned step;
static void trace(const POINT4D*c,uint32_t k,const char*event){
 double dt=sec()-start;
 for(uint32_t i=0;i<k;i++)printf("%u,%.9f,%s,%u,%.17g,%.17g,%.17g\n",step,dt,event,i,c[i].x,c[i].y,c[i].z);
 step++;
}
int main(int argc,char**argv){
 if(argc!=4)return 1;FILE*f=fopen(argv[1],"rb");if(!f)return 2;
 fseek(f,0,SEEK_END);long length=ftell(f);rewind(f);
 if(length<=0||length%sizeof(POINT4D))return 3;
 uint32_t n=length/sizeof(POINT4D),k=atoi(argv[2]);
 POINT4D*x=malloc((size_t)n*sizeof(*x)),*c=calloc(k,sizeof(*c));
 uint32_t*a=calloc(n,sizeof(*a));double*r=calloc(k,sizeof(*r));
 if(!x||!c||!a||!r||!k||k>n||fread(x,sizeof(*x),n,f)!=n)return 4;
 fclose(f);puts("step,elapsed_s,event,cluster,x,y,z");
 start=sec();
 if(!strcmp(argv[3],"grouped")){
  if(n>=4096&&k>=8)lazy_seed(x,n,c,k,n>=1000000?256:64);else kmeans_init(x,n,c,k);
  trace(c,k,"init");packed_request=3;Phases p={0};weighted_emeans(x,n,k,c,a,3,.0625,1234,0,3,&p);trace(c,k,"done");
 }else if(!strcmp(argv[3],"lloyd")){kmeans(x,a,n,c,r,k,0);}
 else return 5;
 free(x);free(c);free(a);free(r);return 0;
}
