// Writes one table to a file: dump_one <type> <seed> <0 = defaults | 1 = sliders at 1, 8 keyframes> <out.bin>.
// Used to check a table in a fresh process against the same table from a bulk dump (no hidden state between calls).
#include "generator.hpp"
#include <stdio.h>
#include <stdlib.h>
// Generate one table (type, seed, variant) in a fresh process
int main(int, char**argv){int t=atoi(argv[1]),seed=atoi(argv[2]),v=atoi(argv[3]);gen::Params p=gen::defaults((gen::Type)t);p.seed=seed;if(v){p.brightness=p.movement=p.grit=1;p.keyframes=8;}
 auto a=gen::generate(p);FILE*f=fopen(argv[4],"wb");fwrite(a.data(),4,a.size(),f);fclose(f);}
