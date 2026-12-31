#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void boot(const char*rom){vz_init(&v);FILE*f=fopen(rom,"rb");fread(v.rom,1,16384,f);fclose(f);v.rom_loaded=true;vz_boot_basic(&v);for(int i=0;i<200;i++)vz_run_frame(&v);}
int main(int argc,char**argv){
 for(int r=0;r<8;r++)for(int c=0;c<6;c++){
   boot(argv[1]);
   vz_set_key(&v,r,c,true); for(int i=0;i<6;i++)vz_run_frame(&v);
   vz_set_key(&v,r,c,false); for(int i=0;i<6;i++)vz_run_frame(&v);
   // typed char is on line 4 col0 usually
   uint8_t cell=v.ram[0x7000+4*32]&0x3F; char ch=cell<32?cell+64:cell;
   printf("row%d col%d -> %c (%02X) line4:",r,c,(ch>=32&&ch<127)?ch:'?',cell);
   for(int x=0;x<10;x++){uint8_t cc=v.ram[0x7000+4*32+x]&0x3F;char h=cc<32?cc+64:cc;printf("%c",(h>=32&&h<127)?h:'.');}
   printf("\n");
 }
 return 0;}
