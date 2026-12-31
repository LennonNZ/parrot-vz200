#include <stdio.h>
#include <stdlib.h>
#include "../src/vz.h"
#include "../src/vfat.h"
static FILE*dat;
static bool read_file(void*ctx,int idx,uint32_t off,uint8_t*buf){
 (void)ctx;(void)idx; if(fseek(dat,off,SEEK_SET))return false;
 int n=fread(buf,1,512,dat); if(n<512)memset(buf+n,0,512-n); return true;}
static uint32_t find(void*ctx,const char*name,uint32_t*size){return vfat_find_lba(ctx,name,size);}
extern void write_png_pub(const char*,vz_t*);
int main(int argc,char**argv){
 static vz_t v; static vfat_t fat;
 dat=fopen("/tmp/HALCYON.DAT","rb"); if(!dat){perror("dat");return 1;}
 fseek(dat,0,SEEK_END); long datsize=ftell(dat);
 vfat_init(&fat,read_file,NULL);
 vfat_add(&fat,"HALCYON.VZ",501);
 vfat_add(&fat,"HALCYON.DAT",(uint32_t)datsize);
 vfat_finish(&fat);
 printf("vfat total_sectors=%u data_start=%u dat_lba=%u\n",fat.total_sectors,fat.data_start,fat.files[1].first_lba);
 vz_init(&v); v.sector=vfat_sector; v.sector_ctx=&fat; v.sector_count=fat.total_sectors;
 v.find_file=find; v.find_ctx=&fat;
 FILE*f=fopen(argv[1],"rb"); static uint8_t data[4096]; int n=fread(data,1,sizeof data,f); fclose(f);
 const char*err=vz_load_vz(&v,data,n);
 printf("load %s addr=%04X err=%s\n",v.boot_name,v.load_addr,err?err:"ok");
 static uint16_t ring[64]; int rp=0;
 for(long i=0;i<20000000;i++){if(i%20000==0)vz_frame_irq(&v);
  ring[rp++&63]=v.pc; vz_step(&v);
  if(v.pc<0x100){printf("crash pc=%04X sp=%04X last:",v.pc,v.sp);
    for(int k=0;k<64;k++)printf(" %04X",ring[(rp+k)&63]);printf("
");break;}}
 for(int i=0;i<600;i++)vz_run_frame(&v); int nz=0;for(int i=0;i<2048;i++)if(v.ram[0x7000+i])nz++;
 printf("FB03=%d FB05=%d FB06=%02X%02X%02X 7F00=%02X%02X%02X%02X 7F04=%02X%02X%02X%02X mem8000=%02X%02X%02X%02X\n",
  vz_read(&v,0xFB03),vz_read(&v,0xFB05),vz_read(&v,0xFB08),vz_read(&v,0xFB07),vz_read(&v,0xFB06),
  vz_read(&v,0x7F03),vz_read(&v,0x7F02),vz_read(&v,0x7F01),vz_read(&v,0x7F00),
  vz_read(&v,0x7F07),vz_read(&v,0x7F06),vz_read(&v,0x7F05),vz_read(&v,0x7F04),
  vz_read(&v,0x8000),vz_read(&v,0x8001),vz_read(&v,0x8002),vz_read(&v,0x8003));
 {int sum=0;for(int i=0;i<0x800;i++)sum+=vz_read(&v,0x6000+i);
 printf("7BD0:");for(int k=0;k<16;k++)printf(" %02X",vz_read(&v,0x7BD0+k));printf("\n");printf("ctrl=%02X dos0[2000]=%02X dos1[2000]=%02X ram6000=%02X\n",v.bv_ctrl,v.dos[0][0x2000],v.dos[1][0x2000],v.ram[0x6000]);printf("mem6000 sum=%04X first=%02X%02X%02X%02X\n",sum&0xFFFF,vz_read(&v,0x6000),vz_read(&v,0x6001),vz_read(&v,0x6002),vz_read(&v,0x6003));}
 printf("final pc=%04X latch=%02X vram_nonzero=%d speaker_edges=%u\n",v.pc,v.latch,nz,v.speaker_edges);
 // reuse png writer from host_test by including? simple PPM instead, convert later
 FILE*o=fopen(argv[2],"wb");fprintf(o,"P6\n256 192\n255\n");
 for(int y=0;y<192;y++)for(int x=0;x<256;x++){uint8_t c=vz_pixel(&v,x,y);fwrite(vz_palette[c],1,3,o);}
 fclose(o);
 return nz>50?0:2;
}
