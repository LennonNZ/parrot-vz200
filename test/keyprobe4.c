#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void boot(const char*rom){vz_init(&v);FILE*f=fopen(rom,"rb");size_t n=fread(v.rom,1,16384,f);(void)n;fclose(f);v.rom_loaded=true;vz_boot_basic(&v);for(int i=0;i<200;i++)vz_run_frame(&v);}
static void press(int r,int c){vz_set_key(&v,r,c,true);for(int i=0;i<6;i++)vz_run_frame(&v);vz_set_key(&v,r,c,false);for(int i=0;i<6;i++)vz_run_frame(&v);}
int main(int argc,char**argv){
 // PRINT 5 using empirical: P6,4 R0,5 I6,3 N4,0 T0,0 space4,4 5=3,0
 int keys[][2]={{6,4},{0,5},{6,3},{4,0},{0,0},{4,4},{3,0}};
 for(int r=0;r<8;r++){
   boot(argv[1]); for(int i=0;i<7;i++)press(keys[i][0],keys[i][1]);
   press(r,2); for(int i=0;i<40;i++)vz_run_frame(&v);
   printf("col2 row%d:",r);
   for(int y=4;y<8;y++){printf(" [");for(int x=0;x<16;x++){uint8_t cc=v.ram[0x7000+y*32+x]&0x3F;char h=cc<32?cc+64:cc;printf("%c",(h>=32&&h<127)?h:'.');}printf("]");}
   printf("\n");
 }
 return 0;}
