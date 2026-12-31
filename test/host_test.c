#include <stdio.h>
#include <stdlib.h>
#include "../src/vz.h"
// minimal PNG writer (stored zlib blocks)
static uint32_t crc32_(const uint8_t*p,size_t n){uint32_t c=0xFFFFFFFF;for(size_t i=0;i<n;i++){c^=p[i];for(int k=0;k<8;k++)c=(c>>1)^(0xEDB88320&(0-(c&1)));}return ~c;}
static void chunk(FILE*f,const char*t,const uint8_t*d,uint32_t n){
 uint8_t h[4]={n>>24,n>>16,n>>8,n};fwrite(h,1,4,f);fwrite(t,1,4,f);if(n)fwrite(d,1,n,f);
 uint32_t c=crc32_((const uint8_t*)t,4); // combine: recompute over t+d via temp crc state
 {uint32_t cc=0xFFFFFFFF;const uint8_t*parts[2]={(const uint8_t*)t,d};size_t lens[2]={4,n};
  for(int pi=0;pi<2;pi++)for(size_t i=0;i<lens[pi];i++){cc^=parts[pi][i];for(int k=0;k<8;k++)cc=(cc>>1)^(0xEDB88320&(0-(cc&1)));}
  c=~cc;}
 uint8_t cb[4]={c>>24,c>>16,c>>8,c};fwrite(cb,1,4,f);}
static void write_png(const char*path,vz_t*v){
 static uint8_t raw[192*(1+256*3)];int p=0;
 for(int y=0;y<192;y++){raw[p++]=0;for(int x=0;x<256;x++){uint8_t c=vz_pixel(v,x,y);memcpy(raw+p,vz_palette[c],3);p+=3;}}
 static uint8_t z[200000];int zp=0;z[zp++]=0x78;z[zp++]=0x01;
 for(int off=0;off<p;){int n=p-off>65535?65535:p-off;z[zp++]=(off+n>=p)?1:0;z[zp++]=n;z[zp++]=n>>8;z[zp++]=~n;z[zp++]=~(n>>8);memcpy(z+zp,raw+off,n);zp+=n;off+=n;}
 uint32_t ad=1;for(int i=0;i<p;i++){ad=(ad+raw[i])%65521;} // placeholder replaced below
 uint32_t a=1,b=0;for(int i=0;i<p;i++){a=(a+raw[i])%65521;b=(b+a)%65521;}ad=(b<<16)|a;
 z[zp++]=ad>>24;z[zp++]=ad>>16;z[zp++]=ad>>8;z[zp++]=ad;
 FILE*f=fopen(path,"wb");uint8_t sig[8]={137,80,78,71,13,10,26,10};fwrite(sig,1,8,f);
 uint8_t ihdr[13]={0,0,1,0,0,0,0,192,8,2,0,0,0};chunk(f,"IHDR",ihdr,13);
 chunk(f,"IDAT",z,zp);chunk(f,"IEND",NULL,0);fclose(f);
}
// virtual FAT32-ish sector device for BennVenn SPI test: pattern sectors
static uint8_t disk[64*512];
static bool sector(void*ctx,uint32_t lba,uint8_t*buf,bool write){
 (void)ctx; if(lba>=64)return false;
 if(write)memcpy(disk+lba*512,buf,512); else memcpy(buf,disk+lba*512,512); return true;}
static uint8_t spi(vz_t*v,uint8_t x){vz_out(v,57,x);return vz_in(v,57);}
int main(int argc,char**argv){
 static vz_t v; vz_init(&v);
 FILE*f=fopen(argv[1],"rb"); if(!f){perror("open");return 1;}
 static uint8_t data[262144]; int n=fread(data,1,sizeof data,f); fclose(f);
 const char*err=vz_load_vz(&v,data,n);
 printf("load %s type=%02X addr=%04X err=%s\n",v.boot_name,v.file_type,v.load_addr,err?err:"ok");
 for(int i=0;i<300;i++)vz_run_frame(&v);
 printf("pc=%04X latch=%02X cycles=%llu speaker_edges=%u vram_nonzero=",
  v.pc,v.latch,(unsigned long long)v.cycles,v.speaker_edges);
 int nz=0;for(int i=0;i<2048;i++)if(v.ram[0x7000+i])nz++;printf("%d\n",nz);
 write_png(argv[2],&v);
 // BennVenn: ports, RAM banking, SPI CMD17/24 roundtrip
 vz_out(&v,55,1); vz_out(&v,58,0x05); // SRAM dos bank0? bit0+bit2 exp bank1
 vz_write(&v,0x4000,0xAB); vz_write(&v,0x9000,0xCD);
 printf("bv rammap=%d ctrl=%d dos=%02X exp=%02X\n",vz_in(&v,55),vz_in(&v,58),vz_read(&v,0x4000),vz_read(&v,0x9000));
 v.sector=sector;v.sector_count=64;memset(disk,0x5A,sizeof disk);
 vz_out(&v,56,0); // CS on
 uint8_t cmd[6]={0x40|17,0,0,0,3,0xFF}; for(int i=0;i<6;i++)spi(&v,cmd[i]);
 uint8_t got[600];int gn=0;for(int i=0;i<600&&gn<520;i++){uint8_t r=spi(&v,0xFF);got[gn++]=r;}
 int fe=-1;for(int i=0;i<gn;i++)if(got[i]==0xFE){fe=i;break;}
 printf("spi cmd17 token_at=%d data=%02X %02X\n",fe,fe>=0?got[fe+1]:0,fe>=0?got[fe+2]:0);
 // write sector 4
 uint8_t cmdw[6]={0x40|24,0,0,0,4,0xFF};for(int i=0;i<6;i++)spi(&v,cmdw[i]);
 for(int i=0;i<4;i++)spi(&v,0xFF);
 spi(&v,0xFE);for(int i=0;i<512;i++)spi(&v,i&0xFF);spi(&v,0xFF);spi(&v,0xFF);
 for(int i=0;i<4;i++)spi(&v,0xFF);
 printf("spi cmd24 disk[4][0..3]=%02X %02X %02X %02X\n",disk[4*512],disk[4*512+1],disk[4*512+2],disk[4*512+3]);
 return (nz>100&&fe>=0&&disk[4*512+3]==3)?0:2;
}
