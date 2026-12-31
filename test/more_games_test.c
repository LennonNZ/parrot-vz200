#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
static vz_t v;
static void ppm(const char *path){
  FILE *f=fopen(path,"wb"); if(!f)return;
  fprintf(f,"P6\n256 192\n255\n");
  for(int y=0;y<192;y++)for(int x=0;x<256;x++)
    fwrite(vz_palette[vz_pixel(&v,x,y)],1,3,f);
  fclose(f);
}
static void run(int n){for(int i=0;i<n;i++)vz_run_frame(&v);}
static void key(char ch,int frames){
  int r,c; if(!vz_key_for_char(ch,&r,&c))return;
  vz_set_key(&v,r,c,true); run(frames);
  vz_set_key(&v,r,c,false); run(5);
}
static void report(const char *label){
  int nz=0; for(int i=0;i<2048;i++) if(v.ram[0x7000+i]) nz++;
  int seen[11]={0},cols=0;
  for(int y=0;y<192;y+=4)for(int x=0;x<256;x+=4){int c=vz_pixel(&v,x,y); if(c<11&&!seen[c]){seen[c]=1;cols++;}}
  printf("%s pc=%04X latch=%02X halted=%d vram_nz=%d colours=%d edges=%u\n",
    label,v.pc,v.latch,v.halted,nz,cols,v.speaker_edges);
  if(!(v.latch&8)){ /* text mode: dump */
    for(int cy=0;cy<16;cy++){char line[33];
      for(int cx=0;cx<32;cx++){uint8_t cell=v.ram[0x7000+cy*32+cx];
        if(cell&0x80)line[cx]='#';
        else{int code=cell&0x3F;int ch=code<32?code+64:code;
          line[cx]=(ch>=32&&ch<127)?ch:'.';}}
      line[32]=0; printf("|%s|\n",line);}
  }
}
int main(int argc,char**argv){
  if(argc<3){printf("usage: %s file.VZ out_prefix\n",argv[0]);return 1;}
  vz_init(&v);
  FILE *f=fopen(argv[1],"rb"); if(!f){perror("open");return 1;}
  static uint8_t data[1048576];
  int n=fread(data,1,sizeof data,f); fclose(f);
  const char *err=vz_load_vz(&v,data,n);
  printf("load name=%s type=%02X addr=%04X len=%d err=%s\n",
    v.boot_name,v.file_type,v.load_addr,n,err?err:"ok");
  if(err)return 2;
  char path[512];
  run(150);
  snprintf(path,sizeof path,"%s-title.ppm",argv[2]); ppm(path);
  report("title(3s)");
  /* common start keys, spaced out */
  key(' ',10); run(50);
  key('\r',10); run(50);
  key('1',10); run(100);
  snprintf(path,sizeof path,"%s-play.ppm",argv[2]); ppm(path);
  report("after-start");
  /* poke movement/fire keys */
  const char *keys="WASDEOPZ"; /* no Q: quit-to-BASIC in some games */
  for(const char *p=keys;*p;p++){key(*p,8);}
  key(' ',10); run(50);
  snprintf(path,sizeof path,"%s-keys.ppm",argv[2]); ppm(path);
  report("after-keys");
  return 0;
}
