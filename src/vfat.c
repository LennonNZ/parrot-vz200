#include <stdio.h>
#include "vfat.h"
#include <string.h>
#include <ctype.h>
#define RESERVED 32
#define PART_LBA 2048
#define SPC 8
#define NFATS 2
void vfat_init(vfat_t*f,vfat_read_fn fn,void*ctx){memset(f,0,sizeof*f);f->read_file=fn;f->ctx=ctx;}
static void to83(const char*name,char out[11]){
  memset(out,' ',11);
  const char*base=strrchr(name,'/'); base=base?base+1:name;
  const char*dot=strrchr(base,'.');
  int n=0; for(const char*p=base;p!=(dot?dot:base+strlen(base))&&n<8;p++)
    if(isalnum((unsigned char)*p))out[n++]=toupper((unsigned char)*p);
  if(dot){int m=0;for(const char*p=dot+1;*p&&m<3;p++)if(isalnum((unsigned char)*p))out[8+m++]=toupper((unsigned char)*p);}
}
int vfat_add(vfat_t*f,const char*name,uint32_t size){
  if(f->nfiles>=VFAT_MAX_FILES)return -1;
  vfat_file_t*file=&f->files[f->nfiles];
  to83(name,file->name83); file->size=size;
  // dedupe 8.3 names with ~n in last base char
  for(int i=0;i<f->nfiles;i++)if(!memcmp(f->files[i].name83,file->name83,11)){
    file->name83[7]='1'+(f->nfiles%9); break;}
  return f->nfiles++;
}
void vfat_finish(vfat_t*f){
  uint32_t clusters=1; // root dir
  for(int i=0;i<f->nfiles;i++)clusters+=(f->files[i].size+SPC*512-1)/(SPC*512);
  f->fat_secs=(clusters*4+511)/512+1;
  f->data_start=PART_LBA+RESERVED+NFATS*f->fat_secs;
  uint32_t clus=2;
  for(int i=0;i<f->nfiles;i++){
    f->files[i].first_cluster=clus+1; // root is cluster 2
    f->files[i].first_lba=f->data_start+(clus+1-2)*SPC;
    clus+=(f->files[i].size+SPC*512-1)/(SPC*512);
  }
  f->total_sectors=f->data_start+clusters*SPC+16;
}
static void put16(uint8_t*p,uint16_t x){p[0]=x;p[1]=x>>8;}
static void put32(uint8_t*p,uint32_t x){p[0]=x;p[1]=x>>8;p[2]=x>>16;p[3]=x>>24;}
bool vfat_sector(void*ctx,uint32_t lba,uint8_t*buf,bool write){
  vfat_t*f=ctx; if(write)return true; // writes to virtual volume are dropped (see README)
  memset(buf,0,512);
  if(lba==0){ // MBR with one FAT32 partition at PART_LBA
    buf[446]=0x80; buf[450]=0x0C;
    put32(buf+454,PART_LBA); put32(buf+458,f->total_sectors-PART_LBA);
    buf[510]=0x55;buf[511]=0xAA;return true;
  }
  if(lba==PART_LBA){ // FAT32 BPB
    buf[0]=0xEB;buf[1]=0x58;buf[2]=0x90;memcpy(buf+3,"VZPARROT",8);
    put16(buf+11,512);buf[13]=SPC;put16(buf+14,RESERVED);buf[16]=NFATS;
    put16(buf+17,0);put16(buf+19,0);buf[21]=0xF8;put16(buf+22,0);
    put16(buf+24,63);put16(buf+26,255);put32(buf+28,0);put32(buf+32,f->total_sectors-PART_LBA);
    put32(buf+36,f->fat_secs);put16(buf+40,0);put16(buf+42,0);
    put32(buf+44,2);put16(buf+48,1);put16(buf+50,6);
    buf[64]=0x80;buf[66]=0x29;put32(buf+67,0x565A3230);
    memcpy(buf+71,"VZ200      ",11);memcpy(buf+82,"FAT32   ",8);
    buf[510]=0x55;buf[511]=0xAA;return true;
  }
  if(lba==PART_LBA+1){put32(buf,0x41615252);put32(buf+484,0x61417272);put32(buf+508,0xAA550000);return true;}
  if(lba>=PART_LBA+RESERVED&&lba<PART_LBA+RESERVED+NFATS*f->fat_secs){ // FATs
    uint32_t base=((lba-PART_LBA-RESERVED)%f->fat_secs)*128;
    for(int i=0;i<128;i++){
      uint32_t clus=base+i,val=0;
      if(clus==0)val=0x0FFFFFF8; else if(clus==1)val=0xFFFFFFFF; else if(clus==2)val=0x0FFFFFFF;
      else{
        for(int j=0;j<f->nfiles;j++){
          uint32_t first=f->files[j].first_cluster;
          uint32_t count=(f->files[j].size+SPC*512-1)/(SPC*512); if(!count)count=1;
          if(clus>=first&&clus<first+count){val=(clus+1<first+count)?clus+1:0x0FFFFFFF;break;}
        }
      }
      put32(buf+i*4,val);
    }
    return true;
  }
  if(lba>=f->data_start&&lba<f->data_start+SPC){ // root dir cluster 2, all 8 sectors
    int base=(lba-f->data_start)*16;
    for(int i=0;i<16&&base+i<f->nfiles;i++){
      uint8_t*e=buf+i*32;memcpy(e,f->files[base+i].name83,11);e[11]=0x20;
      put16(e+20,f->files[base+i].first_cluster>>16);put16(e+26,f->files[base+i].first_cluster&0xFFFF);
      put32(e+28,f->files[base+i].size);
    }
    return true;
  }
  for(int i=0;i<f->nfiles;i++){
    uint32_t first=f->files[i].first_lba;
    uint32_t count=(f->files[i].size+511)/512;
    if(lba>=first&&lba<first+count)
      return f->read_file?f->read_file(f->ctx,i,(lba-first)*512,buf):false;
  }
  return true; // unallocated: zeros
}
uint32_t vfat_find_lba(vfat_t*f,const char*name,uint32_t*size_out){
  const char*exts[3]={"",".DAT",".VZ"};
  for(int e=0;e<3;e++){
    char tmp[64];snprintf(tmp,sizeof tmp,"%s%s",name,exts[e]);
    char n83[11];to83(tmp,n83);
    for(int i=0;i<f->nfiles;i++)if(!memcmp(f->files[i].name83,n83,11)){
      if(size_out)*size_out=f->files[i].size;
      return f->files[i].first_lba;
    }
  }
  return 0;
}
