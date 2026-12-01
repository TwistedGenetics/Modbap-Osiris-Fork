// Writes 17 recipes x 10 seeds (53..530) x 2 settings x 32 x 256 float32 samples to argv[1], for compare.py.
// run_audit.sh links it against copies of the generator with different oversampling lengths.
#include "generator.hpp"
#include <stdio.h>
int main(int, char**argv){FILE*f=fopen(argv[1],"wb");
 for(int t=0;t<gen::TYPE_COUNT;t++)for(int seed=1;seed<=10;seed++)for(int v=0;v<2;v++){gen::Params p=gen::defaults((gen::Type)t);p.seed=seed*53;if(v){p.brightness=p.movement=p.grit=1;p.keyframes=8;}
  auto a=gen::generate(p);fwrite(a.data(),4,a.size(),f);}fclose(f);}
