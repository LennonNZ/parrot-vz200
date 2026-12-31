#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void boot(const char*rom){vz_init(&v);FILE*f=fopen(rom,"rb");size_t n=fread(v.rom,1,16384,f);(void)n;fclose(f);v.rom_loaded=true;vz_boot_basic(&v);for(int i=0;i<200;i++)vz_run_frame(&v);}
static void show(const char*tag){printf("%s:",tag);for(int y=4;y<7;y++){printf(" [");for(int x=0;x<16;x++){uint8_t cc=v.ram[0x7000+y*32+x]&0x3F;char h=cc<32?cc+64:cc;printf("%c",(h>=32&&h<127)?h:'.');}printf("]");}printf("\n");}
int main(int argc,char**argv){
 // col2 each row + '1' key (row3col4) and + 'A'(1,4): shifted symbols?
 for(int r=0;r<8;r++){
   boot(argv[1]); vz_set_key(&v,r,2,true); vz_set_key(&v,3,4,true);
   for(int i=0;i<6;i++)vz_run_frame(&v);
   vz_set_key(&v,3,4,false); vz_set_key(&v,r,2,false);
   for(int i=0;i<6;i++)vz_run_frame(&v);
   char tag[32];snprintf(tag,32,"row%dcol2+1",r);show(tag);
 }
 // return candidates: type PRINT then col2 row r alone
 for(int r=0;r<8;r++){
   boot(argv[1]);
   // type 5
   vz_set_key(&v,3,0,true);for(int i=0;i<6;i++)vz_run_frame(&v);vz_set_key(&v,3,0,false);for(int i=0;i<6;i++)vz_run_frame(&v);
   vz_set_key(&v,r,2,true);for(int i=0;i<6;i++)vz_run_frame(&v);vz_set_key(&v,r,2,false);for(int i=0;i<20;i++)vz_run_frame(&v);
   char tag[32];snprintf(tag,32,"5+row%dcol2",r);show(tag);
 }
 return 0;}
