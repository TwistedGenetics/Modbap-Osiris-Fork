// Generator audit (WavPak Phase 1 review): how much each slider changes the sound, per-frame RMS spread after peak
// normalisation, bass fundamental energy share, seed collisions in the existing bulk loop, and generation time.
// Built and run by tools/audit/run_audit.sh. Reads the generator only; writes nothing.
#include "generator.hpp"
#include <math.h>
#include <stdio.h>
#include <chrono>
#include <set>
#include <algorithm>
static float sd(const std::vector<float>&a,const std::vector<float>&b){float s=0;float A[129],B[129],p[129];int W=a.size()/256;for(int w=0;w<W;w++){gen::analyse(&a[w*256],A,p);gen::analyse(&b[w*256],B,p);float ea=0,eb=0;for(int k=1;k<128;k++){ea+=A[k]*A[k];eb+=B[k]*B[k];}for(int k=1;k<128;k++)s+=fabsf(A[k]/sqrtf(ea)-B[k]/sqrtf(eb));}return s/W;}
int main(){
 const char* sl[3]={"brightness","movement","grit"};
 printf("== Slider effect (normalised harmonic-magnitude distance, slider 0 vs 1, mean of 5 seeds) ==\n");
 for(int t=0;t<gen::TYPE_COUNT;t++){printf("%-9s",gen::typeName((gen::Type)t));
  for(int s=0;s<3;s++){float d=0;for(int seed=1;seed<=5;seed++){gen::Params a=gen::defaults((gen::Type)t);a.seed=seed*97;gen::Params b=a;float*fa=s==0?&a.brightness:s==1?&a.movement:&a.grit;float*fb=s==0?&b.brightness:s==1?&b.movement:&b.grit;*fa=0;*fb=1;d+=sd(gen::generate(a),gen::generate(b));}printf("  %s %.3f",sl[s],d/5);}printf("\n");}
 printf("\n== Per-frame RMS spread after peak normalisation (defaults, 10 seeds): worst max/min RMS ratio, worst adjacent-frame RMS step (dB) ==\n");
 for(int t=0;t<gen::TYPE_COUNT;t++){float worst=1,step=0;for(int seed=1;seed<=10;seed++){gen::Params p=gen::defaults((gen::Type)t);p.seed=seed*131;auto x=gen::generate(p);std::vector<float> r;for(int w=0;w<32;w++){float e=0;for(int i=0;i<256;i++)e+=x[w*256+i]*x[w*256+i];r.push_back(sqrtf(e/256));}
  worst=std::max(worst,*std::max_element(r.begin(),r.end())/ *std::min_element(r.begin(),r.end()));for(int w=1;w<32;w++)step=std::max(step,fabsf(20*log10f(r[w]/r[w-1])));}
  printf("%-9s ratio %.2f (%.1f dB)  max adjacent step %.2f dB\n",gen::typeName((gen::Type)t),worst,20*log10f(worst),step);}
 printf("\n== Bass fundamental energy share (energy of harmonic 1 / total), defaults, 10 seeds: min over frames ==\n");
 gen::Type bass[]={gen::SUB,gen::REESE,gen::NEURO,gen::WOBBLE,gen::TALKING};
 for(gen::Type t:bass){float mn=1,mx=0;for(int seed=1;seed<=10;seed++){gen::Params p=gen::defaults(t);p.seed=seed*131;auto x=gen::generate(p);float A[129],P[129];for(int w=0;w<32;w++){gen::analyse(&x[w*256],A,P);float e=0;for(int k=1;k<128;k++)e+=A[k]*A[k];float f=A[1]*A[1]/e;mn=std::min(mn,f);mx=std::max(mx,f);}}printf("%-9s %.1f%% .. %.1f%%\n",gen::typeName(t),mn*100,mx*100);}
 printf("\n== Seed collisions in the existing bulk loop (nextSeed chain, 4-digit seeds) ==\n");
 int trials=0,withDup=0;for(unsigned start=0;start<2000;start++){std::set<unsigned> s;unsigned seed=start;bool dup=false;for(int i=0;i<128;i++){seed=gen::nextSeed(seed);if(!s.insert(seed).second)dup=true;}trials++;withDup+=dup;}
 printf("128 tables: %d of %d starting seeds hit a repeated seed (%.0f%%)\n",withDup,trials,100.f*withDup/trials);
 withDup=0;for(unsigned start=0;start<2000;start++){std::set<unsigned> s;unsigned seed=start;bool dup=false;for(int i=0;i<32;i++){seed=gen::nextSeed(seed);if(!s.insert(seed).second)dup=true;}withDup+=dup;}
 printf("32 tables: %d of 2000 (%.0f%%)\n",withDup,100.f*withDup/2000);
 printf("\n== Timing (this machine, -O2, single thread; platform in the header above) ==\n");
 auto t0=std::chrono::steady_clock::now();int n=0;for(int r=0;r<8;r++)for(int t=0;t<gen::TYPE_COUNT;t++){gen::Params p=gen::defaults((gen::Type)t);p.seed=r*7+1;gen::generate(p);n++;}
 double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();printf("%d tables in %.0f ms: %.1f ms per table; 128 tables ~ %.0f ms\n",n,ms,ms/n,ms/n*128);
 for(int t=0;t<gen::TYPE_COUNT;t++){auto a=std::chrono::steady_clock::now();for(int r=0;r<5;r++){gen::Params p=gen::defaults((gen::Type)t);p.seed=r+1;gen::generate(p);}printf("  %-9s %.1f ms\n",gen::typeName((gen::Type)t),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-a).count()/5);}
}
