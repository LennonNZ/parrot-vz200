#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vz.h"
int main(int argc,char**argv){
 static vz_t v; vz_init(&v);
 FILE*f=fopen(argv[1],"rb"); static uint8_t data[65536];
 int n=fread(data,1,sizeof data,f); fclose(f);
 const char*err=vz_load_vz(&v,data,n);
 fprintf(stderr,"load %s err=%s\n",v.boot_name,err?err:"ok");
 int frames=atoi(argv[2]);
 for(int i=0;i<frames;i++){
   vz_run_frame(&v);
   for(int y=0;y<192;y++)for(int x=0;x<256;x++){
     uint8_t c=vz_pixel(&v,x,y); fwrite(vz_palette[c],1,3,stdout);
   }
 }
 fprintf(stderr,"final pc=%04X latch=%02X speaker_edges=%u\n",v.pc,v.latch,v.speaker_edges);
 return 0;
}
