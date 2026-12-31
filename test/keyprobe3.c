#include <stdio.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void boot(const char*rom){vz_init(&v);FILE*f=fopen(rom,"rb");size_t n=fread(v.rom,1,16384,f);(void)n;fclose(f);v.rom_loaded=true;vz_boot_basic(&v);for(int i=0;i<200;i++)vz_run_frame(&v);}
static void press(int r,int c,int frames){vz_set_key(&v,r,c,true);for(int i=0;i<frames;i++)vz_run_frame(&v);vz_set_key(&v,r,c,false);for(int i=0;i<frames;i++)vz_run_frame(&v);}
int main(int argc,char**argv){
 printf("SHIFT(row2col2)+key:\n");
 for(int r=0;r<8;r++)for(int c=0;c<6;c++){
   boot(argv[1]); vz_set_key(&v,2,2,true); press(r,c,6); vz_set_key(&v,2,2,false);
   for(int i=0;i<6;i++)vz_run_frame(&v);
   uint8_t cell=v.ram[0x7000+4*32]&0x3F; char ch=cell<32?cell+64:cell;
   printf("r%dc%d=%c ",r,c,(ch>=32&&ch<127)?ch:'?');
   if(c==5)printf("\n");
 }
 printf("RETURN candidates after typing 5 (long press):\n");
 for(int r=0;r<8;r++)for(int c=0;c<6;c++){
   boot(argv[1]); press(3,0,6); press(r,c,15);
   for(int i=0;i<30;i++)vz_run_frame(&v);
   // executed if line5 has READY or error
   char line[17]; for(int x=0;x<16;x++){uint8_t cc=v.ram[0x7000+5*32+x]&0x3F;char h=cc<32?cc+64:cc;line[x]=(h>=32&&h<127)?h:'.';} line[16]=0;
   if(strstr(line,"READY")||strstr(line,"ERROR"))printf("r%dc%d executes line5=[%s]\n",r,c,line);
 }
 return 0;}
