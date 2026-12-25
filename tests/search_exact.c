#include <stdbool.h>
#include <stdio.h>
#define Min(a,b) ((a)<(b)?(a):(b))
#define palloc malloc
#define palloc0(n) calloc(1,n)
#define pfree free
#define CHECK_FOR_INTERRUPTS() ((void)0)
#define ERROR 0
#define elog(l,...) do{fprintf(stderr,__VA_ARGS__);abort();}while(0)
#include "core.h"
#include "cache_stand_extra.h"
#include "packed_search_final.h"
static uint64_t rng=1234567;
static uint32_t rand32(void){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return (uint32_t)rng;}
static double val(void){return (double)((int)(rand32()%33)-16);}
int main(void){
 uint64_t n=0, ties=0;
 for(uint32_t k=2;k<=256;k*=2){
  POINT4D c[256],tmp[256];uint32_t idx[256];double av[256];Search s={0};s.idx=idx;s.sorted=tmp;s.axisvals=av;
  for(int t=0;t<100;t++){
   for(uint32_t j=0;j<k;j++){c[j]=(POINT4D){val(),val(),val(),1};if(j>0&&j%7==0)c[j]=c[j-1];}
   PackedSearch p={0};packed_prepare(&p,&s,c,k);
   for(int i=0;i<1000;i++){
    POINT4D v={val(),val(),val(),1};uint32_t ref=near_scalar(&v,c,k);
    double best=distance3d_sqr_pt4d_pt4d(&v,c+ref);for(uint32_t j=ref+1;j<k;j++)if(distance3d_sqr_pt4d_pt4d(&v,c+j)==best){ties++;break;}
    if(packed_scalar(&p,&s,&v,k)!=ref){fprintf(stderr,"scalar mismatch\n");return 1;}
    #if PACKED_X86
    if(k%4==0&&__builtin_cpu_supports("avx2")&&packed_avx(&p,&s,&v,k,DBL_MAX,0)!=ref){fprintf(stderr,"AVX2 mismatch\n");return 2;}
    if(k%2==0&&__builtin_cpu_supports("sse2")&&packed_sse(&p,&s,&v,k)!=ref){fprintf(stderr,"SSE2 mismatch\n");return 3;}
    #endif
    n++;
   }
  }
 }
 printf("queries=%llu tied=%llu mismatches=0\n",(unsigned long long)n,(unsigned long long)ties);
 return 0;
}
