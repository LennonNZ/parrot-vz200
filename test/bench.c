// armcount bench: one list's work (100 Z80 slices + encode + list)
#include <stdint.h>
#include <string.h>
#include "benchclock.h"
#include "../src/vz.h"
#include "../src/frame.h"
const uint8_t cvfont[95][8] = {{0}};
uint8_t bench_data[32768];
static vz_t vz;
static uint8_t list[4096];
static uint16_t levels[100];
static const uint8_t cmap[11]={1,3,11,4,9,15,7,13,10,12,10};
static uint64_t vt,next_irq;
static void bench_list(void){
  for(int k=0;k<100;k++){
    int slice=60216*(k+1)/100-60216*k/100; vt+=slice;
    if(vt>=next_irq){vz_frame_irq(&vz);next_irq+=71600;}
    vz_run_cycles(&vz,slice);
    int avg=vz_speaker_take(&vz);
    int level=256+avg*220/256;
    levels[k]=(uint16_t)(level<0?0:level>511?511:level);
  }
  if(vz.vram_dirty){vz_encode_frame(&vz,frame_want,frame_want+6144,cmap);vz.vram_dirty=false;frame_dirty=true;}
  frame_build_sample_list(list,levels);
}
#ifdef BENCH_HOST
void bench_mark(void){}
#include <stdio.h>
#include <stdlib.h>
int main(void){
  bench_load(bench_data,sizeof bench_data);
  vz_init(&vz); vz_load_vz(&vz,bench_data,BENCH_LEN);
  int n=600; const char*e=getenv("BENCH_LISTS"); if(e)n=atoi(e);
  for(int i=0;i<n;i++)bench_list();
  printf("pc=%04X edges=%u\n",vz.pc,vz.speaker_edges);
  return 0;
}
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
int main(void){
  vz_init(&vz); vz_load_vz(&vz,bench_data,BENCH_LEN);
  next_irq=71600;
  for(;;){bench_list();bench_mark();}
}
extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) {
    __asm volatile("ldr sp, =__stack_top\n bl main\n b .");
}
void *_sbrk(int n) { (void)n; return (void *)-1; }
#endif
