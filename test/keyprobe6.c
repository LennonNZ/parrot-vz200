#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void boot(const char*rom){vz_init(&v);FILE*f=fopen(rom,"rb");size_t n=fread(v.rom,1,16384,f);(void)n;fclose(f);v.rom_loaded=true;vz_boot_basic(&v);for(int i=0;i<200;i++)vz_run_frame(&v);}
static void typec(char ch){
 int r,c,s; vz_key_for_char_shift(ch,&r,&c,&s);
 if(s)vz_set_key(&v,2,2,true);
 vz_set_key(&v,r,c,true); for(int i=0;i<6;i++)vz_run_frame(&v);
 vz_set_key(&v,r,c,false); if(s)vz_set_key(&v,2,2,false);
 for(int i=0;i<6;i++)vz_run_frame(&v);
 printf(" after %c pc=%04X keys=%02X %02X %02X %02X %02X %02X %02X %02X line4=[",ch,v.pc,v.keys[0],v.keys[1],v.keys[2],v.keys[3],v.keys[4],v.keys[5],v.keys[6],v.keys[7]);
 for(int x=0;x<20;x++){uint8_t cc=v.ram[0x7000+4*32+x]&0x3F;char h=cc<32?cc+64:cc;printf("%c",(h>=32&&h<127)?h:'.');}
 printf("]\n");}
int main(int argc,char**argv){
 const char*seqs[]={"E","AE","EA","3","A3","3A","NEXT","PRINT 2+3",0};
 for(int i=0;seqs[i];i++){boot(argv[1]);printf("seq %s\n",seqs[i]);for(int j=0;seqs[i][j];j++)typec(seqs[i][j]);}
 return 0;}
