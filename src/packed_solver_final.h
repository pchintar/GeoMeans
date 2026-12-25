static int packed_request=0;
static uint64_t rng;
static double uniform01(void) {rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return (rng>>11)*0x1.0p-53;}
static void weighted_emeans(POINT4D*x,uint32_t n,uint32_t k,POINT4D*c,uint32_t*a,int epochs,double factor,uint64_t seed,int polish,int mode,Phases *ph){
 POINT4D *m=palloc0(k*sizeof(*m)),*b=palloc0(k*sizeof(*b)),*last=palloc0(k*sizeof(*last));
 double *r=palloc0(k*sizeof(*r));
 double t;int method=mode&3;bool verify=mode&4;int requested=packed_request;int kernel=method==3?packed_select(requested,k):0;PackedSearch ps={0};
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
   if(method){if(kernel)packed_prepare(&ps,&sr,c,k);else if(method==3)init_search_warm(&sr,c,k);else init_search(&sr,c,k,method);}
   #if PACKED_X86
   if(kernel==3)packed_batch_avx(&ps,&sr,x,b,order,begin,end,k,verify);
   else if(kernel==2)packed_batch_sse(&ps,&sr,x,b,order,begin,end,k,verify);
   else
   #endif
   for(uint32_t ii=begin;ii<end;ii++){
    #if defined(__GNUC__) || defined(__clang__)
    if(ii+8<end)__builtin_prefetch(x+order[ii+8],0,1);
#endif
    const POINT4D*v=x+order[ii];
    uint32_t id=kernel?packed_scalar(&ps,&sr,v,k):method?search_nearest(&sr,v,k,method):near_scalar(v,c,k);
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
 if(method){if(kernel)packed_prepare(&ps,&sr,c,k);else if(method==3)init_search_warm(&sr,c,k);else init_search(&sr,c,k,method);}
 #if PACKED_X86
 if(kernel==3)packed_final_avx(&ps,&sr,x,a,n,k,verify);
 else if(kernel==2)packed_final_sse(&ps,&sr,x,a,n,k,verify);
 else
 #endif
 for(uint32_t i=0;i<n;i++){
  uint32_t id=kernel?packed_scalar(&ps,&sr,x+i,k):method?search_nearest(&sr,x+i,k,method):near_scalar(x+i,c,k);
  if(verify&&id!=near_scalar(x+i,c,k))elog(ERROR,"portable final mismatch");
  a[i]=id;
 }
 for(int p=0;p<polish;p++){CHECK_FOR_INTERRUPTS();update_means(x,a,n,c,k);if(update_r(x,a,n,c,r,k))break;}
 ph->closing=sec()-t;
 pfree(m);pfree(b);pfree(last);pfree(r);if(method){pfree(sr.idx);if(sr.nodes)pfree(sr.nodes);if(sr.sorted)pfree(sr.sorted);if(sr.axisvals)pfree(sr.axisvals);}
}
