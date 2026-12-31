// Z80 interpreter (full base/CB/ED/DD/FD set, IM0/1/2 frame interrupt).
#include "vz.h"
#define F_S 0x80
#define F_Z 0x40
#define F_Y 0x20
#define F_H 0x10
#define F_X 0x08
#define F_P 0x04
#define F_N 0x02
#define F_C 0x01
// Fast inline memory (v0.4.0): vz_read/vz_write per byte was a call
// plus exp_base() per access. Same map as vz.c; keyboard/latch slow
// paths still go through vz_read/vz_write. Keep the two in sync.
static inline uint8_t rd(vz_t*v,uint16_t a){
 if(a<0x4000)return v->rom[a];
 if(a<0x6800)return v->dos[v->dos_bank&1][a-0x4000];
 if(a<0x7000)return vz_read(v,a);
 if(a>=0x9000){
   uint16_t base=(v->bv_rammap&1)?0xB800:0x9000;
   if(a>=base)return v->exp[(v->bv_ctrl>>2)&1][a-0x9000];
 }
 return v->ram[a];
}
static inline void wr(vz_t*v,uint16_t a,uint8_t x){
 if(a<0x4000)return;
 if(a<0x6800){v->dos[v->dos_bank&1][a-0x4000]=x;return;}
 if(a<0x7800){vz_write(v,a,x);return;} // latch + VRAM dirty marking
 if(a>=0x9000&&a<0xB800){v->ram[a]=x;v->exp[(v->bv_ctrl>>2)&1][a-0x9000]=x;return;}
 if(a>=0x9000){
   uint16_t base=(v->bv_rammap&1)?0xB800:0x9000;
   if(a>=base){v->exp[(v->bv_ctrl>>2)&1][a-0x9000]=x;return;}
 }
 v->ram[a]=x;
}
static inline uint8_t fetch(vz_t*v){uint8_t x=rd(v,v->pc++);v->r=(v->r&0x80)|((v->r+1)&0x7F);return x;}
static inline uint16_t fetch16(vz_t*v){uint8_t lo=fetch(v);return lo|(fetch(v)<<8);}
static inline uint16_t getBC(vz_t*v){return (v->b<<8)|v->c;}
static inline uint16_t getDE(vz_t*v){return (v->d<<8)|v->e;}
static inline uint16_t getHL(vz_t*v){return (v->h<<8)|v->l;}
static inline void setBC(vz_t*v,uint16_t x){v->b=x>>8;v->c=x;}
static inline void setDE(vz_t*v,uint16_t x){v->d=x>>8;v->e=x;}
static inline void setHL(vz_t*v,uint16_t x){v->h=x>>8;v->l=x;}
static inline void push(vz_t*v,uint16_t x){wr(v,--v->sp,x>>8);wr(v,--v->sp,x);}
static inline uint16_t pop(vz_t*v){uint8_t lo=rd(v,v->sp++);return lo|(rd(v,v->sp++)<<8);}
static inline int parity(uint8_t x){x^=x>>4;x^=x>>2;x^=x>>1;return !(x&1);}
static inline void szp(vz_t*v,uint8_t x){v->f=(v->f&F_C)|(x&0xA8)|(x?0:F_Z)|(parity(x)?F_P:0);}
static inline uint8_t add8(vz_t*v,uint8_t a,uint8_t b,int carry){
 int r=a+b+carry; v->f=((r&0x80)?F_S:0)|((r&0xFF)?0:F_Z)|(r&0x28)|
  (((a^b^r)&0x10)?F_H:0)|(((a^r)&(b^r)&0x80)?F_P:0)|(r>0xFF?F_C:0); return r;}
static inline uint8_t sub8(vz_t*v,uint8_t a,uint8_t b,int carry,int keepa){
 int r=a-b-carry; uint8_t f=((r&0x80)?F_S:0)|((r&0xFF)?0:F_Z)|(b&0x28)|
  (((a^b^r)&0x10)?F_H:0)|(((a^b)&(a^r)&0x80)?F_P:0)|F_N|(r<0?F_C:0);
 if(keepa) f=(f&~0x28)|(b&0x28);
 v->f=f; return r;}
static inline uint8_t inc8(vz_t*v,uint8_t x){uint8_t r=x+1;v->f=(v->f&F_C)|(r&0xA8)|(r?0:F_Z)|((r&0xF)?0:F_H)|(r==0x80?F_P:0);return r;}
static inline uint8_t dec8(vz_t*v,uint8_t x){uint8_t r=x-1;v->f=(v->f&F_C)|(r&0xA8)|(r?0:F_Z)|(((r&0xF)==0xF)?F_H:0)|(r==0x7F?F_P:0)|F_N;return r;}
static inline uint16_t add16(vz_t*v,uint16_t a,uint16_t b){
 int r=a+b; v->f=(v->f&(F_S|F_Z|F_P))|(((a^b^r)&0x1000)?F_H:0)|((r>>8)&0x28)|(r>0xFFFF?F_C:0);return r;}
static inline int cond(vz_t*v,int c){switch(c){case 0:return!(v->f&F_Z);case 1:return v->f&F_Z;
 case 2:return!(v->f&F_C);case 3:return v->f&F_C;case 4:return!(v->f&F_P);
 case 5:return v->f&F_P;case 6:return!(v->f&F_S);default:return v->f&F_S;}}
static uint8_t *regp(vz_t*v,int i,uint16_t idx,int useidx){(void)idx;
 switch(i){case 0:return&v->b;case 1:return&v->c;case 2:return&v->d;case 3:return&v->e;
 case 4:return useidx?(uint8_t*)&v->ix+1:&v->h; // little-endian host assumed (ARM/x86)
 case 5:return useidx?(uint8_t*)&v->ix:&v->l;
 case 7:return&v->a;default:return NULL;}}
static inline uint8_t getr(vz_t*v,int i,uint16_t hl){return i==6?rd(v,hl):*regp(v,i,hl,0);}
static inline void setr(vz_t*v,int i,uint16_t hl,uint8_t x){if(i==6)wr(v,hl,x);else *regp(v,i,hl,0)=x;}
static inline void alu(vz_t*v,int op,uint8_t x){
 switch(op){case 0:v->a=add8(v,v->a,x,0);break;case 1:v->a=add8(v,v->a,x,v->f&F_C);break;
 case 2:v->a=sub8(v,v->a,x,0,0);break;case 3:v->a=sub8(v,v->a,x,v->f&F_C,0);break;
 case 4:v->a&=x;szp(v,v->a);v->f=(v->f&~F_C)|F_H;break;case 5:v->a^=x;szp(v,v->a);v->f&=~F_C;break;
 case 6:v->a|=x;szp(v,v->a);v->f&=~F_C;break;case 7:sub8(v,v->a,x,0,1);break;}}
static inline uint8_t rot(vz_t*v,int op,uint8_t x){
 int c; switch(op){
  case 0:c=x>>7;x=(x<<1)|c;break; case 1:c=x&1;x=(x>>1)|(c<<7);break;
  case 2:c=x>>7;x=(x<<1)|(v->f&F_C);break; case 3:c=x&1;x=(x>>1)|((v->f&F_C)<<7);break;
  case 4:c=x>>7;x=x<<1;break; case 5:c=x&1;x=(x>>1)|(x&0x80);break;
  case 6:c=x>>7;x=(x<<1)|1;break; default:c=x&1;x=x>>1;break;}
 szp(v,x); v->f&=~F_C; if(c)v->f|=F_C; return x;}

int vz_step(vz_t*v){
 int cycles=4;
 if(v->irq_pending&&v->iff1){
   v->irq_pending=false; v->halted=false; v->iff1=v->iff2=false; push(v,v->pc);
   if(v->im==2){uint16_t a=(v->i<<8)|0xFF;v->pc=rd(v,a)|(rd(v,a+1)<<8);}
   else v->pc=0x0038;
   v->cycles+=13; return 13;
 }
 if(v->halted){v->cycles+=4;return 4;}
 // Only a CALL $5F00/$5F03 is VZDOS. A program that copies its own
 // code into the DOS SRAM can execute *through* those addresses
 // (PLUMMET's SD routine starts at $5EFC, so $5F00/$5F03 are its
 // LD B,5 / CALL $5F2A bytes); intercepting fall-through there
 // popped a data word as the return address and crashed to BASIC.
 // A real call leaves CD 00 5F / CD 03 5F just before the return
 // address on the stack.
 uint16_t dos_ret=rd(v,v->sp)|(rd(v,v->sp+1)<<8);
 bool dos_call=!v->dos_loaded&&(v->pc==0x5F00||v->pc==0x5F03)&&
   rd(v,dos_ret-3)==0xCD&&rd(v,dos_ret-2)==(v->pc&0xFF)&&rd(v,dos_ret-1)==0x5F;
 if(dos_call){
   // BennVenn VZDOS HLE: $5F00 open file named at HL (quoted), $5F03 continue.
   // Results the loader checks: ($FB03)=1, ($FB05)=1, LBA at $FB06..$FB08.
   if(v->pc==0x5F00){
     char name[32];int n=0;uint16_t hl=getHL(v);
     for(int i=0;i<31;i++){uint8_t ch=rd(v,hl+i);if(!ch)break;if(ch=='"')continue;name[n++]=ch;}
     name[n]=0; uint32_t size=0,lba=0;
     if(v->find_file)lba=v->find_file(v->find_ctx,name,&size);
     wr(v,0xFB03,lba?1:0);wr(v,0xFB05,0);
     wr(v,0xFB06,lba);wr(v,0xFB07,lba>>8);wr(v,0xFB08,lba>>16);
     wr(v,0xFB09,size);wr(v,0xFB0A,size>>8);wr(v,0xFB0B,size>>16);wr(v,0xFB0C,size>>24);
     if(lba&&v->sector){static uint8_t sec[512];uint16_t buf=rd(v,0xFB80)|(rd(v,0xFB81)<<8);
       if(!buf)buf=0xF800;
       if(v->sector(v->sector_ctx,lba,sec,false))
         for(int i=0;i<512;i++)wr(v,buf+i,sec[i]);}
     v->a=lba?0:1; v->f&=~F_C; if(!lba)v->f|=F_C;
   }
   v->pc=pop(v); v->cycles+=20; return 20;
 }
 uint16_t idx=getHL(v); int useidx=0; uint8_t op=fetch(v);
 // DD/FD prefixes (possibly repeated / before CB)
 while(op==0xDD||op==0xFD){
   useidx=op==0xDD?1:2; idx=(op==0xDD?v->ix:v->iy);
   op=fetch(v); cycles+=4;
   if(op==0xCB){
     int8_t disp=(int8_t)fetch(v); uint16_t a=idx+disp; uint8_t cb=fetch(v);
     int r=cb&7, bit=(cb>>3)&7;
     if(cb<0x40){uint8_t x=rot(v,bit,rd(v,a));wr(v,a,x);if(r!=6)setr(v,r,0,x);}
     else if(cb<0x80){uint8_t x=rd(v,a);v->f=(v->f&F_C)|F_H|((x&(1<<bit))?0:(F_Z|F_P))|((bit==7&&(x&0x80))?F_S:0)|(((a>>8))&0x28);}
     else if(cb<0xC0){uint8_t x=rd(v,a)&~(1<<bit);wr(v,a,x);if(r!=6)setr(v,r,0,x);}
     else{uint8_t x=rd(v,a)|(1<<bit);wr(v,a,x);if(r!=6)setr(v,r,0,x);}
     v->cycles+=23; return 23;
   }
   if(op!=0xDD&&op!=0xFD)break;
 }
 uint16_t hl=idx;
 // For DD/FD, (HL) becomes (IX+d): displacement fetched when operand uses it.
 // We handle by pre-fetching disp for opcodes that reference (HL) or H/L.
 int8_t disp=0; bool hasdisp=false;
 if(useidx){
   bool memop=(op&0xC7)==0x46||(op&0xC7)==0x86||((op&0xF8)==0x70&&op!=0x76)||
     op==0x34||op==0x35||op==0x36||op==0xCB;
   if(memop){disp=(int8_t)fetch(v);hl=idx+disp;hasdisp=true;}
 }
 (void)hasdisp;
 // With an (IX+d)/(IY+d) operand, H/L are the real H/L, not IXH/IXL
 // (e.g. LD L,(IX+2), LD (IY+0),L -- VZ-TYPE build_cache).
 #define GETR(i) ((i)==6?rd(v,hl):(useidx&&!hasdisp&&((i)==4||(i)==5)?(uint8_t)(((i)==4?idx>>8:idx)&0xFF):getr(v,i,hl)))
 #define SETR(i,x) do{uint8_t _x=(x); if((i)==6)wr(v,hl,_x); else if(useidx&&!hasdisp&&(i)==4){idx=(idx&0xFF)|(_x<<8); if(useidx==1)v->ix=idx;else v->iy=idx;} else if(useidx&&!hasdisp&&(i)==5){idx=(idx&0xFF00)|_x; if(useidx==1)v->ix=idx;else v->iy=idx;} else setr(v,i,hl,_x);}while(0)
 #define SETIDX(x) do{idx=(x); if(useidx==1)v->ix=idx;else if(useidx==2)v->iy=idx;else setHL(v,idx);}while(0)
 if(op>=0x40&&op<0x80&&op!=0x76){int d=(op>>3)&7,s=op&7;SETR(d,GETR(s));cycles=(d==6||s==6)?7:4;}
 else if(op>=0x80&&op<0xC0){alu(v,(op>>3)&7,GETR(op&7));cycles=(op&7)==6?7:4;}
 else if((op&0xC7)==0x06){int d=(op>>3)&7;SETR(d,fetch(v));cycles=d==6?10:7;}
 else if((op&0xC7)==0x04){int d=(op>>3)&7;SETR(d,inc8(v,GETR(d)));cycles=d==6?11:4;}
 else if((op&0xC7)==0x05){int d=(op>>3)&7;SETR(d,dec8(v,GETR(d)));cycles=d==6?11:4;}
 else if((op&0xCF)==0x01){int p=(op>>4)&3;uint16_t x=fetch16(v);
   if(p==0)setBC(v,x);else if(p==1)setDE(v,x);else if(p==2)SETIDX(x);else v->sp=x;cycles=10;}
 else if((op&0xCF)==0x03){int p=(op>>4)&3;
   if(p==0)setBC(v,getBC(v)+1);else if(p==1)setDE(v,getDE(v)+1);else if(p==2)SETIDX(idx+1);else v->sp++;cycles=6;}
 else if((op&0xCF)==0x0B){int p=(op>>4)&3;
   if(p==0)setBC(v,getBC(v)-1);else if(p==1)setDE(v,getDE(v)-1);else if(p==2)SETIDX(idx-1);else v->sp--;cycles=6;}
 else if((op&0xCF)==0x09){int p=(op>>4)&3;uint16_t x=p==0?getBC(v):p==1?getDE(v):p==2?idx:v->sp;
   SETIDX(add16(v,idx,x));cycles=11;}
 else if((op&0xC7)==0xC7){push(v,v->pc);v->pc=op&0x38;cycles=11;}
 else if((op&0xC7)==0xC0){if(cond(v,(op>>3)&7)){v->pc=pop(v);cycles=11;}else cycles=5;}
 else if((op&0xC7)==0xC2){uint16_t a=fetch16(v);if(cond(v,(op>>3)&7))v->pc=a;cycles=10;}
 else if((op&0xC7)==0xC4){uint16_t a=fetch16(v);if(cond(v,(op>>3)&7)){push(v,v->pc);v->pc=a;cycles=17;}else cycles=10;}
 else if((op&0xCF)==0xC1){int p=(op>>4)&3;uint16_t x=pop(v);
   if(p==0)setBC(v,x);else if(p==1)setDE(v,x);else if(p==2)SETIDX(x);else{v->a=x>>8;v->f=x&0xFF;}cycles=10;}
 else if((op&0xCF)==0xC5){int p=(op>>4)&3;
   push(v,p==0?getBC(v):p==1?getDE(v):p==2?idx:((v->a<<8)|v->f));cycles=11;}
 else switch(op){
  case 0x00:break;
  case 0x02:wr(v,getBC(v),v->a);cycles=7;break;
  case 0x12:wr(v,getDE(v),v->a);cycles=7;break;
  case 0x0A:v->a=rd(v,getBC(v));cycles=7;break;
  case 0x1A:v->a=rd(v,getDE(v));cycles=7;break;
  case 0x22:{uint16_t a=fetch16(v);wr(v,a,idx);wr(v,a+1,idx>>8);cycles=16;}break;
  case 0x2A:{uint16_t a=fetch16(v);SETIDX(rd(v,a)|(rd(v,a+1)<<8));cycles=16;}break;
  case 0x32:{uint16_t a=fetch16(v);wr(v,a,v->a);cycles=13;}break;
  case 0x3A:{uint16_t a=fetch16(v);v->a=rd(v,a);cycles=13;}break;
  case 0x07:{int c=v->a>>7;v->a=(v->a<<1)|c;v->f=(v->f&(F_S|F_Z|F_P))|(v->a&0x28)|(c?F_C:0);}break;
  case 0x0F:{int c=v->a&1;v->a=(v->a>>1)|(c<<7);v->f=(v->f&(F_S|F_Z|F_P))|(v->a&0x28)|(c?F_C:0);}break;
  case 0x17:{int c=v->a>>7;v->a=(v->a<<1)|(v->f&F_C);v->f=(v->f&(F_S|F_Z|F_P))|(v->a&0x28)|(c?F_C:0);}break;
  case 0x1F:{int c=v->a&1;v->a=(v->a>>1)|((v->f&F_C)<<7);v->f=(v->f&(F_S|F_Z|F_P))|(v->a&0x28)|(c?F_C:0);}break;
  case 0x08:{uint8_t t; t=v->a;v->a=v->a2;v->a2=t;t=v->f;v->f=v->f2;v->f2=t;}break;
  case 0x10:{int8_t d=(int8_t)fetch(v);if(--v->b){v->pc+=d;cycles=13;}else cycles=8;}break;
  case 0x18:{int8_t d=(int8_t)fetch(v);v->pc+=d;cycles=12;}break;
  case 0x20:case 0x28:case 0x30:case 0x38:{int8_t d=(int8_t)fetch(v);
    if(cond(v,(op>>3)&3)){v->pc+=d;cycles=12;}else cycles=7;}break;
  case 0x27:{uint8_t a=v->a;int c=v->f&F_C;
    if(!(v->f&F_N)){if((v->f&F_H)||(a&0xF)>9)a+=6;if(c||a>0x9F){a+=0x60;c=1;}}
    else{if(v->f&F_H)a-=6;if(c)a-=0x60;}
    v->a=a;v->f=(a&0xA8)|(a?0:F_Z)|(parity(a)?F_P:0)|(v->f&F_N)|(c?F_C:0);}break;
  case 0x2F:v->a=~v->a;v->f=(v->f&(F_S|F_Z|F_P|F_C))|(v->a&0x28)|F_H|F_N;break;
  case 0x37:v->f=(v->f&(F_S|F_Z|F_P))|(v->a&0x28)|F_C;break;
  case 0x3F:{int c=v->f&F_C;v->f=(v->f&(F_S|F_Z|F_P))|(v->a&0x28)|(c?F_H:F_C);}break;
  case 0x76:v->halted=true;break;
  case 0xC3:v->pc=fetch16(v);cycles=10;break;
  case 0xC9:v->pc=pop(v);cycles=10;break;
  case 0xCD:{uint16_t a=fetch16(v);push(v,v->pc);v->pc=a;cycles=17;}break;
  case 0xD3:{uint8_t p=fetch(v);vz_out(v,(v->a<<8)|p,v->a);cycles=11;}break;
  case 0xDB:{uint8_t p=fetch(v);v->a=vz_in(v,(v->a<<8)|p);cycles=11;}break;
  case 0xD9:{uint8_t t;
    t=v->b;v->b=v->b2;v->b2=t;t=v->c;v->c=v->c2;v->c2=t;
    t=v->d;v->d=v->d2;v->d2=t;t=v->e;v->e=v->e2;v->e2=t;
    t=v->h;v->h=v->h2;v->h2=t;t=v->l;v->l=v->l2;v->l2=t;}break;
  case 0xE3:{uint16_t x=rd(v,v->sp)|(rd(v,v->sp+1)<<8);
    wr(v,v->sp,idx);wr(v,v->sp+1,idx>>8);SETIDX(x);cycles=19;}break;
  case 0xE9:v->pc=idx;cycles=4;break;
  case 0xEB:{uint16_t t=getDE(v);setDE(v,getHL(v));setHL(v,t);}break;
  case 0xF3:v->iff1=v->iff2=false;break;
  case 0xF9:v->sp=idx;cycles=6;break;
  case 0xFB:v->iff1=v->iff2=true;break;
  case 0xC6:case 0xCE:case 0xD6:case 0xDE:case 0xE6:case 0xEE:case 0xF6:case 0xFE:
    alu(v,(op>>3)&7,fetch(v));cycles=7;break;
  case 0xCB:{uint8_t cb=fetch(v);int r=cb&7,bit=(cb>>3)&7;
    if(cb<0x40)SETR(r,rot(v,bit,GETR(r)));
    else if(cb<0x80){uint8_t x=GETR(r);
      v->f=(v->f&F_C)|F_H|((x&(1<<bit))?0:(F_Z|F_P))|((bit==7&&(x&0x80))?F_S:0)|(x&0x28);}
    else if(cb<0xC0)SETR(r,GETR(r)&~(1<<bit));
    else SETR(r,GETR(r)|(1<<bit));
    cycles=r==6?15:8;}break;
  case 0xED:{uint8_t e=fetch(v);cycles=8;
    if((e&0xC7)==0x40){int r=(e>>3)&7;uint8_t x=vz_in(v,getBC(v));
      if(r!=6)SETR(r,x);
      szp(v,x);cycles=12;}
    else if((e&0xC7)==0x41){int r=(e>>3)&7;vz_out(v,getBC(v),r==6?0:GETR(r));cycles=12;}
    else if((e&0xCF)==0x42){int p=(e>>4)&3;uint16_t x=p==0?getBC(v):p==1?getDE(v):p==2?getHL(v):v->sp;
      int r=getHL(v)-x-(v->f&F_C);
      v->f=((r&0x8000)?F_S:0)|((r&0xFFFF)?0:F_Z)|(((getHL(v)^x^r)&0x1000)?F_H:0)|
        (((getHL(v)^x)&(getHL(v)^r)&0x8000)?F_P:0)|F_N|(r<0?F_C:0)|((r>>8)&0x28);
      setHL(v,r);cycles=15;}
    else if((e&0xCF)==0x4A){int p=(e>>4)&3;uint16_t x=p==0?getBC(v):p==1?getDE(v):p==2?getHL(v):v->sp;
      int r=getHL(v)+x+(v->f&F_C);
      v->f=((r&0x8000)?F_S:0)|((r&0xFFFF)?0:F_Z)|(((getHL(v)^x^r)&0x1000)?F_H:0)|
        (((getHL(v)^r)&(x^r)&0x8000)?F_P:0)|(r>0xFFFF?F_C:0)|((r>>8)&0x28);
      setHL(v,r);cycles=15;}
    else if((e&0xCF)==0x43){int p=(e>>4)&3;uint16_t a=fetch16(v);
      uint16_t x=p==0?getBC(v):p==1?getDE(v):p==2?getHL(v):v->sp;
      wr(v,a,x);wr(v,a+1,x>>8);cycles=20;}
    else if((e&0xCF)==0x4B){int p=(e>>4)&3;uint16_t a=fetch16(v);
      uint16_t x=rd(v,a)|(rd(v,a+1)<<8);
      if(p==0)setBC(v,x);else if(p==1)setDE(v,x);else if(p==2)setHL(v,x);else v->sp=x;cycles=20;}
    else switch(e){
     case 0x44:v->a=sub8(v,0,v->a,0,0);break;
     case 0x45:case 0x4D:v->pc=pop(v);v->iff1=v->iff2;cycles=14;break;
     case 0x46:case 0x4E:case 0x66:case 0x6E:v->im=0;break;
     case 0x56:case 0x76:v->im=1;break;
     case 0x5E:case 0x7E:v->im=2;break;
     case 0x47:v->i=v->a;cycles=9;break;
     case 0x4F:v->r=v->a;cycles=9;break;
     case 0x57:v->a=v->i;v->f=(v->f&F_C)|(v->a&0xA8)|(v->a?0:F_Z)|(v->iff2?F_P:0);cycles=9;break;
     case 0x5F:v->a=v->r;v->f=(v->f&F_C)|(v->a&0xA8)|(v->a?0:F_Z)|(v->iff2?F_P:0);cycles=9;break;
     case 0x67:{uint8_t x=rd(v,getHL(v));wr(v,getHL(v),(x<<4)|(v->a&0xF));
       v->a=(v->a&0xF0)|(x>>4);szp(v,v->a);cycles=18;}break;
     case 0x6F:{uint8_t x=rd(v,getHL(v));wr(v,getHL(v),(x>>4)|(v->a<<4));
       v->a=(v->a&0xF0)|(x&0xF);szp(v,v->a);cycles=18;}break;
     case 0xA0:case 0xA8:case 0xB0:case 0xB8:{ // LDI/LDD/LDIR/LDDR
       int dir=(e&8)?-1:1;uint8_t x=rd(v,getHL(v));wr(v,getDE(v),x);
       setHL(v,getHL(v)+dir);setDE(v,getDE(v)+dir);setBC(v,getBC(v)-1);
       v->f=(v->f&(F_S|F_Z|F_C))|(((x+v->a)&2)?F_Y:0)|(((x+v->a)&8)?F_X:0)|(getBC(v)?F_P:0);
       if((e&0x10)&&getBC(v)){v->pc-=2;cycles=21;}else cycles=16;}break;
     case 0xA1:case 0xA9:case 0xB1:case 0xB9:{ // CPI/CPD/CPIR/CPDR
       int dir=(e&8)?-1:1;uint8_t x=rd(v,getHL(v));uint8_t keep=v->f&F_C;
       sub8(v,v->a,x,0,0);v->f=(v->f&~(F_C|F_P))|keep|(getBC(v)-1?F_P:0);
       setHL(v,getHL(v)+dir);setBC(v,getBC(v)-1);
       if((e&0x10)&&getBC(v)&&!(v->f&F_Z)){v->pc-=2;cycles=21;}else cycles=16;}break;
     case 0xA2:case 0xAA:case 0xB2:case 0xBA:{ // INI/IND/INIR/INDR
       int dir=(e&8)?-1:1;wr(v,getHL(v),vz_in(v,getBC(v)));
       setHL(v,getHL(v)+dir);v->b=dec8(v,v->b);
       if((e&0x10)&&v->b){v->pc-=2;cycles=21;}else cycles=16;}break;
     case 0xA3:case 0xAB:case 0xB3:case 0xBB:{ // OUTI/OTD/OTIR/OTDR
       int dir=(e&8)?-1:1;v->b--;vz_out(v,getBC(v),rd(v,getHL(v)));
       setHL(v,getHL(v)+dir);
       if((e&0x10)&&v->b){v->pc-=2;cycles=21;}else cycles=16;}break;
     default:break;
    }}break;
  default:break;
 }
 if(useidx&&cycles<8)cycles+=4;
 v->cycles+=cycles; return cycles;
}
