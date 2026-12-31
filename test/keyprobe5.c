#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void boot(const char*rom){vz_init(&v);FILE*f=fopen(rom,"rb");size_t n=fread(v.rom,1,16384,f);(void)n;fclose(f);v.rom_loaded=true;vz_boot_basic(&v);for(int i=0;i<200;i++)vz_run_frame(&v);}
static void typec(char ch,int hold,int rel){
 int r,c,s; vz_key_for_char_shift(ch,&r,&c,&s);
 if(s)vz_set_key(&v,2,2,true);
 vz_set_key(&v,r,c,true); for(int i=0;i<hold;i++)vz_run_frame(&v);
 vz_set_key(&v,r,c,false); if(s)vz_set_key(&v,2,2,false);
 for(int i=0;i<rel;i++)vz_run_frame(&v);}
static void line(char*out){for(int x=0;x<20;x++){uint8_t cc=v.ram[0x7000+4*32+x]&0x3F;char h=cc<32?cc+64:cc;out[x]=(h>=32&&h<127)?h:'.';}out[20]=0;}
int main(int argc,char**argv){
 for(int hold=2;hold<=16;hold+=2)for(int rel=2;rel<=16;rel+=2){
   boot(argv[1]); const char*s="PRINT 2+3 NEXT 30";
   for(int i=0;s[i];i++)typec(s[i],hold,rel);
   char l[21];line(l); printf("hold%d rel%d [%s]\n",hold,rel,l);
 }
 return 0;}
