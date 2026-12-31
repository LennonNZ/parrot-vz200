// Real-ROM BASIC test: usage vz300_basic_test rom prompt.png program.png
// ROM is user-supplied at runtime, never bundled.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
static uint32_t crc32_(const uint8_t*p,size_t n){uint32_t c=0xFFFFFFFF;for(size_t i=0;i<n;i++){c^=p[i];for(int k=0;k<8;k++)c=(c>>1)^(0xEDB88320&(0-(c&1)));}return ~c;}
static void chunk(FILE*f,const char*t,const uint8_t*d,uint32_t n){
 uint8_t h[4]={n>>24,n>>16,n>>8,n};fwrite(h,1,4,f);fwrite(t,1,4,f);if(n)fwrite(d,1,n,f);
 uint32_t cc=0xFFFFFFFF;const uint8_t*parts[2]={(const uint8_t*)t,d};size_t lens[2]={4,n};
 for(int pi=0;pi<2;pi++)for(size_t i=0;i<lens[pi];i++){cc^=parts[pi][i];for(int k=0;k<8;k++)cc=(cc>>1)^(0xEDB88320&(0-(cc&1)));}
 uint8_t cb[4]={(~cc)>>24,(~cc)>>16,(~cc)>>8,~cc};fwrite(cb,1,4,f);}
static void write_png(const char*path,vz_t*v){
 static uint8_t raw[192*(1+256*3)];int p=0;
 for(int y=0;y<192;y++){raw[p++]=0;for(int x=0;x<256;x++){uint8_t c=vz_pixel(v,x,y);memcpy(raw+p,vz_palette[c],3);p+=3;}}
 static uint8_t z[200000];int zp=0;z[zp++]=0x78;z[zp++]=0x01;
 for(int off=0;off<p;){int n=p-off>65535?65535:p-off;z[zp++]=(off+n>=p)?1:0;z[zp++]=n;z[zp++]=n>>8;z[zp++]=~n;z[zp++]=~(n>>8);memcpy(z+zp,raw+off,n);zp+=n;off+=n;}
 uint32_t a=1,b=0;for(int i=0;i<p;i++){a=(a+raw[i])%65521;b=(b+a)%65521;}uint32_t ad=(b<<16)|a;
 z[zp++]=ad>>24;z[zp++]=ad>>16;z[zp++]=ad>>8;z[zp++]=ad;
 FILE*f=fopen(path,"wb");uint8_t sig[8]={137,80,78,71,13,10,26,10};fwrite(sig,1,8,f);
 uint8_t ihdr[13]={0,0,1,0,0,0,0,192,8,2,0,0,0};chunk(f,"IHDR",ihdr,13);
 chunk(f,"IDAT",z,zp);chunk(f,"IEND",NULL,0);fclose(f);}
static void dump_screen(vz_t*v,const char*tag){
 printf("--- %s pc=%04X sp=%04X latch=%02X ---\n",tag,v->pc,v->sp,v->latch);
 for(int y=0;y<16;y++){char line[33];
  for(int x=0;x<32;x++){uint8_t cell=v->ram[0x7000+y*32+x]&0x3F;
   line[x]=cell<32?cell+64:cell; if(line[x]<32||line[x]>126)line[x]='.';}
  line[32]=0; printf("|%s|\n",line);}}
static void type_char(vz_t*v,char ch){
 int r,c,shift; if(!vz_key_for_char_shift(ch,&r,&c,&shift)){printf("no key for %c (%d)\n",ch,ch);return;}
 // BASIC scans/debounces: hold several frames, release several
 if(shift)vz_set_key(v,2,2,true);
 vz_set_key(v,r,c,true);
 for(int i=0;i<12;i++)vz_run_frame(v);
 vz_set_key(v,r,c,false);
 if(shift)vz_set_key(v,2,2,false);
 for(int i=0;i<12;i++)vz_run_frame(v);}
static void type_str(vz_t*v,const char*s){for(;*s;s++)type_char(v,*s);}
int main(int argc,char**argv){
 if(argc<4){fprintf(stderr,"usage: %s rom prompt.png program.png\n",argv[0]);return 1;}
 static vz_t v; vz_init(&v);
 FILE*f=fopen(argv[1],"rb"); if(!f){perror("rom");return 1;}
 int n=fread(v.rom,1,16384,f); fclose(f);
 printf("rom bytes=%d first=%02X %02X %02X %02X\n",n,v.rom[0],v.rom[1],v.rom[2],v.rom[3]);
 if(n!=16384)return 2;
 v.rom_loaded=true;
 vz_boot_basic(&v);
 for(int i=0;i<250;i++)vz_run_frame(&v);
 dump_screen(&v,"prompt");
 write_png(argv[2],&v);
 type_str(&v,"PRINT 2+3\r");
 for(int i=0;i<100;i++)vz_run_frame(&v);
 dump_screen(&v,"print");
 type_str(&v,"10 FOR I=1 TO 3\r");
 type_str(&v,"20 PRINT I*I\r");
 type_str(&v,"30 NEXT I\r");
 type_str(&v,"RUN\r");
 for(int i=0;i<150;i++)vz_run_frame(&v);
 dump_screen(&v,"program");
 write_png(argv[3],&v);
 // success if screen contains a standalone 5 and 9 somewhere
 int found5=0,found9=0;
 for(int i=0;i<512;i++){uint8_t cell=v.ram[0x7000+i]&0x3F;
  if(cell=='5')found5=1; if(cell=='9')found9=1;}
 printf("found5=%d found9=%d pc=%04X\n",found5,found9,v.pc);
 return (found5&&found9)?0:3;
}
