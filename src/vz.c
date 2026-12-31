// VZ200/VZ300 core. Hardware facts and sources: see README.md.
#include "vz.h"

// MC6847 colours: 0 black,1 green,2 yellow,3 blue,4 red,5 buff,6 cyan,
// 7 magenta,8 orange,9 dark green (text bg CSS0),10 dark orange (text bg CSS1)
const uint8_t vz_palette[11][3] = {
 {0,0,0},{40,220,70},{240,220,60},{60,80,240},{230,60,50},{240,235,200},
 {60,220,230},{220,70,200},{240,130,40},{0,90,30},{140,60,10}};

void vz_init(vz_t *v){ memset(v,0,sizeof *v); v->joy=0xFF; vz_reset(v); }
void vz_reset(vz_t *v){
  v->pc=0; v->sp=0xFFFF; v->ix=v->iy=0; v->a=v->f=v->b=v->c=v->d=v->e=v->h=v->l=0;
  v->im=0; v->iff1=v->iff2=false; v->halted=false; v->irq_pending=false;
  v->latch=0; v->speaker=false; v->speaker_level=0; v->speaker_area=0;
  v->speaker_area_cycle=v->speaker_take_cycle=v->cycles; v->speaker_take_area=0;
  v->vram_dirty=true; v->bv_rammap=0; v->bv_cfg=0xFF; v->bv_ctrl=0; v->dos_bank=0;
  v->frame_start_cycle=v->cycles; v->frame_latch0=0; v->latch_n=0;
  v->snap_seq++;
  v->spi_cmdlen=0; v->spi_outlen=v->spi_outpos=0; v->spi_state=0; v->spi_last=0xFF;
  if(!v->rom_loaded){ // HLE stub: RETs, RST38 = EI;RET, boot = HALT loop
    memset(v->rom,0xC9,sizeof v->rom);
    v->rom[0]=0xFB; v->rom[1]=0x76; v->rom[2]=0x18; v->rom[3]=0xFD; // EI HALT JR -3
    v->rom[0x38]=0xFB; v->rom[0x39]=0xC9;
  }
}
void vz_boot_basic(vz_t *v){
  // Cold boot into the user-supplied BASIC ROM: clear RAM/VRAM/exp,
  // latch to text mode, PC=$0000 like power-on. Keyboard/speaker/SD
  // callbacks stay wired; ROM does its own stack/IRQ setup.
  memset(v->ram,0,sizeof v->ram); memset(v->exp,0,sizeof v->exp);
  memset(v->dos,0,sizeof v->dos); memset(v->keys,0,sizeof v->keys);
  vz_reset(v);
  v->pc=0x0000; v->sp=0xB500; v->im=1; v->iff1=v->iff2=true;
  strcpy(v->boot_name,"BASIC"); v->file_type=0xF0; v->load_addr=0;
}
static uint16_t exp_base(vz_t *v){ return (v->bv_rammap&1)?0xB800:0x9000; }
uint8_t vz_read(vz_t *v,uint16_t a){
  if(a<0x4000) return v->rom[a];
  if(a<0x6800) return v->dos[v->dos_bank&1][a-0x4000];
  if(a<0x7000){ // keyboard rows selected by low address bits (0 = selected)
    uint8_t cols=0x3F;
    for(int row=0;row<8;row++) if(!(a&(1u<<row))) cols&=~v->keys[row];
    uint8_t r=cols|0x40; // cassette in idle high
    if(v->vsync_bit) r|=0x80;
    return r;
  }
  if(a>=exp_base(v)) return v->exp[(v->bv_ctrl>>2)&1][a-0x9000];
  return v->ram[a];
}
void vz_write(vz_t *v,uint16_t a,uint8_t x){
  if(a<0x4000) return;
  if(a<0x6800){ v->dos[v->dos_bank&1][a-0x4000]=x; return; } // SRAM write always (BennVenn)
  if(a<0x7000){
    if(x!=v->latch) v->vram_dirty=true; // mode/colour-set may change
    if(((x^v->latch)&0x18) && v->latch_n<160){
      uint64_t off=(v->cycles-v->frame_start_cycle)/4;
      v->latch_off[v->latch_n]=(uint16_t)(off>0xFFFF?0xFFFF:off);
      v->latch_val[v->latch_n++]=(uint8_t)(x&0x18);
    }
    v->latch=x;
    // Speaker is differential: bit0 and bit5 drive opposite ends.
    // Level = bit0-bit5. Toggling 0x01<->0x20 (BASIC SOUND, most
    // music) flips +1<->-1; the old XOR test stayed true through
    // that, counting no edges at all -- silence/wrong pitch.
    int lvl=(x&1)-((x>>5)&1);
    if(lvl!=v->speaker_level){
      v->speaker_area+=(int64_t)v->speaker_level*
        (int64_t)(v->cycles-v->speaker_area_cycle);
      v->speaker_area_cycle=v->cycles;
      v->speaker_level=lvl; v->speaker=lvl>0;
      v->speaker_edges++; v->last_edge_cycle=v->cycles;
    }
    return;
  }
  if(a<0x7800) v->vram_dirty=true;
  if(a>=0x9000&&a<0xB800){
    // $9000-$B7FF is base RAM under the VZ300 map (port55 bit0=1,
    // exp from $B800) and expansion RAM under the VZ200 map (bit0=0,
    // exp from $9000). Programs unpack across $9000 then set
    // port55=1/3 (Forgotten Depths): flipping the map must not hide
    // what was written under the other map, so mirror to both.
    v->ram[a]=x; v->exp[(v->bv_ctrl>>2)&1][a-0x9000]=x; return;
  }
  if(a>=exp_base(v)){ v->exp[(v->bv_ctrl>>2)&1][a-0x9000]=x; return; }
  v->ram[a]=x;
}
// ---- BennVenn SD SPI (ports 55-58 decimal = $37-$3A) ----
static void spi_queue(vz_t *v,const uint8_t *p,int n){
  for(int i=0;i<n&&v->spi_outlen<600;i++) v->spi_out[v->spi_outlen++]=p[i];
}
static void spi_r1(vz_t *v,uint8_t r){ uint8_t b[2]={0xFF,r}; spi_queue(v,b,2); }
static void spi_send_sector(vz_t *v){
  // CMD17/18 first sector: R1(00) + FE token; CMD18 later sectors: FE only.
  // Extra pad bytes desync hosts that discard a fixed 514 bytes to skip a sector.
  if(v->spi_first){ uint8_t r1=0x00; spi_queue(v,&r1,1); v->spi_first=false; }
  uint8_t tok=0xFE; spi_queue(v,&tok,1);
  memset(v->spi_buf,0,512);
  if(v->sector) v->sector(v->sector_ctx,v->spi_lba,v->spi_buf,false);
  spi_queue(v,v->spi_buf,512);
  uint8_t crc[2]={0xFF,0xFF}; spi_queue(v,crc,2);
}
static void spi_command(vz_t *v){
  uint8_t cmd=v->spi_cmd[0]&0x3F;
  uint32_t arg=((uint32_t)v->spi_cmd[1]<<24)|((uint32_t)v->spi_cmd[2]<<16)|((uint32_t)v->spi_cmd[3]<<8)|v->spi_cmd[4];
  v->spi_outlen=v->spi_outpos=0;
  switch(cmd){
   case 0: spi_r1(v,0x01); break;
   case 8: { uint8_t r[6]={0xFF,0x01,0,0,0x01,0xAA}; spi_queue(v,r,6); } break;
   case 55: spi_r1(v,0x01); break;
   case 41: spi_r1(v,0x00); break;
   case 58: { uint8_t r[6]={0xFF,0x00,0xC0,0xFF,0x80,0x00}; spi_queue(v,r,6); } break;
   case 16: case 59: spi_r1(v,0x00); break;
   case 9: case 10: { spi_r1(v,0x00); uint8_t h[2]={0xFF,0xFE}; spi_queue(v,h,2);
      uint8_t csd[16]={0x40,0x0E,0,0x32,0x5B,0x59,0,0,0,0,0,0,0,0,0,0xFF};
      // capacity in CSD v2: (C_SIZE+1)*512KB ; encode sector_count/1024-1
      uint32_t cs=(v->sector_count/1024); if(cs)cs--;
      csd[7]=(cs>>16)&0x3F; csd[8]=(cs>>8)&0xFF; csd[9]=cs&0xFF;
      spi_queue(v,csd,16); uint8_t c[2]={0xFF,0xFF}; spi_queue(v,c,2); } break;
   case 17: v->spi_lba=arg; v->spi_multi=false; v->spi_first=true; spi_send_sector(v); break;
   case 18: v->spi_lba=arg; v->spi_multi=true; v->spi_state=1; v->spi_first=true; spi_send_sector(v); break;
   case 12: v->spi_state=0; v->spi_multi=false; spi_r1(v,0x00); break;
   case 24: v->spi_lba=arg; v->spi_multi=false; spi_r1(v,0x00); v->spi_state=2; break;
   case 25: v->spi_lba=arg; v->spi_multi=true; spi_r1(v,0x00); v->spi_state=2; break;
   default: spi_r1(v,0x00); break;
  }
}
static uint8_t spi_exchange(vz_t *v,uint8_t x){
  if(v->spi_state==2){ // waiting write token
    if(x==0xFE||x==0xFC){ v->spi_state=3; v->spi_bufpos=0; }
    else if(x==0xFD){ v->spi_state=0; }
    return 0xFF;
  }
  if(v->spi_state==3){
    v->spi_buf[v->spi_bufpos++]=x;
    if(v->spi_bufpos>=512) v->spi_state=4;
    return 0xFF;
  }
  if(v->spi_state==4){ // CRC bytes, count via bufpos
    if(++v->spi_bufpos>=514){
      if(v->sector) v->sector(v->sector_ctx,v->spi_lba,v->spi_buf,true);
      v->spi_lba++; v->spi_outlen=v->spi_outpos=0;
      uint8_t r[3]={0x05,0x00,0xFF}; spi_queue(v,r,3);
      v->spi_state=v->spi_multi?2:0;
    }
    return 0xFF;
  }
  if(v->spi_outpos<v->spi_outlen){
    uint8_t r=v->spi_out[v->spi_outpos++];
    if(v->spi_outpos>=v->spi_outlen){
      v->spi_outlen=v->spi_outpos=0;
      if(v->spi_state==1&&v->spi_multi){ v->spi_lba++; spi_send_sector(v); }
    }
    // Collect a command arriving while output is still draining
    // (e.g. CMD18 sent right after CMD12 response): losing its first
    // byte desyncs the whole stream.
    if(v->spi_state==5){
      v->spi_cmd[v->spi_cmdlen++]=x;
      if(v->spi_cmdlen>=6){ v->spi_cmdlen=0; v->spi_state=0; spi_command(v); }
    } else if((x&0xC0)==0x40){ v->spi_cmd[0]=x; v->spi_cmdlen=1; v->spi_state=5; }
    return r;
  }
  if(v->spi_cmdlen==0&&(x&0xC0)!=0x40) return 0xFF;
  v->spi_cmd[v->spi_cmdlen++]=x;
  if(v->spi_cmdlen>=6){ v->spi_cmdlen=0; if(v->spi_state==5)v->spi_state=0; spi_command(v); }
  return 0xFF;
}
uint8_t vz_in(vz_t *v,uint16_t port){
  switch(port&0xFF){
   case 55: return v->bv_rammap;
   case 56: return v->bv_cfg;
   case 57: if(v->spi_fresh){v->spi_fresh=false;return v->spi_last;}
             { uint8_t r=spi_exchange(v,0xFF); v->spi_last=r; return r; }
   case 58: return v->bv_ctrl;
   default: return 0xFF;
  }
}
void vz_out(vz_t *v,uint16_t port,uint8_t x){
  switch(port&0xFF){
   case 55: v->bv_rammap=x; v->dos_bank=(x>>1)&1;
     // bit0 RAM map, bit1 $4000 SRAM bank (VZ-TYPE), bit2 expanded-RAM
     // bank (HALCYON: loads to $C000 with 55=7, extent table at $F800
     // must stay in bank 0; ignoring bit2 overwrote it and the next
     // extent lookup read LBA 69/768 zeros, sliding into $0000).
     // Same physical bank as port 58 bit2, so keep bv_ctrl in sync.
     if(x&4)v->bv_ctrl|=4; else v->bv_ctrl&=~4; break;
   case 56: v->bv_cfg=x; if(!(x&1)){ v->spi_cmdlen=0; } break; // bit0=CS asserted, bit1=fast (HALCYON loader)
   case 57: v->spi_last=spi_exchange(v,x); v->spi_fresh=true; break;
   case 58: v->bv_ctrl=x; v->dos_bank=(x>>1)&1;
     if(x&4)v->bv_rammap|=4; else v->bv_rammap&=~4; break; // exp bank, see port 55
   default: break;
  }
}
// ---- .VZ loading ----
const char *vz_load_vz(vz_t *v,const uint8_t *d,uint32_t len){
  if(len<25) return "FILE TOO SMALL";
  uint16_t addr; const uint8_t *payload; uint32_t plen; uint8_t type;
  if(!memcmp(d,"VZF0",4)||!memcmp(d,"VZF1",4)){
    // 24-byte header: "VZF0"/"VZF1" (both seen in the wild; VZDOOM
    // homebrew uses VZF1), 17-byte name, type byte, load address LE
    memcpy(v->boot_name,d+4,17); v->boot_name[17]=0;
    type=d[21]; addr=d[22]|(d[23]<<8); payload=d+24; plen=len-24;
  } else { // raw binary assumed $8000 machine code
    strcpy(v->boot_name,"RAW"); type=0xF1; addr=0x8000; payload=d; plen=len;
  }
  if((uint32_t)addr+plen>0x10000) plen=0x10000-addr;
  for(uint32_t i=0;i<plen;i++){
    uint16_t a=(uint16_t)(addr+i);
    vz_write(v,a,payload[i]);
    // Mirror into both RAM maps: a program may switch the BennVenn
    // RAM map (port 55, exp RAM at $9000 vs $B800) after loading, and
    // its payload must be present under either map (VZTYPE does this:
    // loaded at $8000, sets map=3, then reads $9000-$B7FF).
    if(a>=0x7000) v->ram[a]=payload[i];
    if(a>=0x9000) v->exp[0][a-0x9000]=payload[i];
  }
  v->load_addr=addr; v->file_type=type;
  v->sp=0xB500; v->halted=false; v->im=1;
  // F1 autostart entry: interrupts OFF, like a loader jump. With IFF
  // on, the first frame IRQ pushed its return address at $B4FE into
  // the loaded program (Forgotten Depths packed data) before its DI
  // ran, corrupting the cold-bank checksum. Programs EI themselves.
  v->iff1=v->iff2=(type!=0xF1);
  if(type==0xF1){ v->pc=addr; }
  else { // BASIC F0: needs real ROM; set program pointers, jump ROM warm start-ish
    // BASIC text start/end pointers (communications region)
    vz_write(v,0x78A4,addr&0xFF); vz_write(v,0x78A5,addr>>8);
    uint16_t end=(uint16_t)(addr+plen);
    vz_write(v,0x78F9,end&0xFF); vz_write(v,0x78FA,end>>8);
    v->pc=0x0000;
    if(!v->rom_loaded) return "BASIC FILE NEEDS VZ ROM IN /BIOS";
  }
  return NULL;
}
// ---- keyboard matrix: rows 68FE,68FD,68FB,68F7,68EF,68DF,68BF,687F; bits 5..0 ----
void vz_set_key(vz_t *v,int row,int col,bool down){
  if(row<0||row>7||col<0||col>5)return;
  if(down)v->keys[row]|=(1u<<col); else v->keys[row]&=~(1u<<col);
}
int vz_key_for_char_shift(char ch,int *row,int *col,int *shift){
  *shift=0;
  if(ch>='a'&&ch<='z')ch-=32;
  if(ch==' '){*row=4;*col=4;return 1;} // before table: blanks there are not space
  // Matrix verified empirically against a real VZ300 BASIC ROM
  // (test/keyprobe*.c, 2026-12-30): strings are bit5..bit0, col2 is
  // CTRL(row1)/SHIFT(row2)/RETURN(row6), space row4 col4. The old
  // manual-derived table had R/E, F, digits etc swapped (PRINT typed
  // as PEINT).
  const char *rows[8]={"RQE WT","FAD SG","VZC XB","413 25","M , .N","708-96","UPI OY","J;K:LH"};
  for(int r=0;r<8;r++)for(int c=0;c<6;c++){
    char k=rows[r][5-c];
    if(k==ch&&k!=' '){*row=r;*col=c;return 1;}
  }
  // Shifted symbols, also probed against the real ROM:
  // !1 "2 #3 $4 %5 &6 '7 (8 )9 @0 =- [E ]W \T ^Q <, >. ?L /K +; *: _J
  const char *sym="!\"#$%&'()@=[]\\^<>?/+*_";
  const char *base="1234567890-EWTQ,.LK;:J";
  for(int i=0;sym[i];i++)if(sym[i]==ch){
    for(int r=0;r<8;r++)for(int c=0;c<6;c++)
      if(rows[r][5-c]==base[i]){*row=r;*col=c;*shift=1;return 1;}
  }
  if(ch==1){*row=2;*col=2;return 1;} // SHIFT
  if(ch==2){*row=1;*col=2;return 1;} // CTRL
  if(ch=='\r'||ch=='\n'){*row=6;*col=2;return 1;} // RETURN
  return 0;
}
int vz_key_for_char(char ch,int *row,int *col){
  int shift; return vz_key_for_char_shift(ch,row,col,&shift);
}
static void encode_common(const uint8_t *vram,const uint8_t *row_latch,
                          uint8_t latch_const,uint8_t *pattern,
                          uint8_t *colour,const uint8_t colour_map[11]);
// ---- MC6847 rendering to 256x192 ----
// 5x7 font for codes 32..95 (VZ alpha code &63: <32 means +64)
static const uint8_t font5x7[][5]={
{0,0,0,0,0},{0,0,0x5F,0,0},{0,7,0,7,0},{0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},
{0x23,0x13,8,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0,5,3,0,0},{0,0x1C,0x22,0x41,0},{0,0x41,0x22,0x1C,0},
{0x14,8,0x3E,8,0x14},{8,8,0x3E,8,8},{0,0x50,0x30,0,0},{8,8,8,8,8},{0,0x60,0x60,0,0},{0x20,0x10,8,4,2},
{0x3E,0x51,0x49,0x45,0x3E},{0,0x42,0x7F,0x40,0},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
{0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{1,0x71,9,5,3},
{0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1E},{0,0x36,0x36,0,0},{0,0x56,0x36,0,0},
{8,0x14,0x22,0x41,0},{0x14,0x14,0x14,0x14,0x14},{0,0x41,0x22,0x14,8},{2,1,0x51,9,6},
{0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,9,9,9,1},{0x3E,0x41,0x49,0x49,0x7A},
{0x7F,8,8,8,0x7F},{0,0x41,0x7F,0x41,0},{0x20,0x40,0x41,0x3F,1},{0x7F,8,0x14,0x22,0x41},
{0x7F,0x40,0x40,0x40,0x40},{0x7F,2,0x0C,2,0x7F},{0x7F,4,8,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
{0x7F,9,9,9,6},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,9,0x19,0x29,0x46},{0x26,0x49,0x49,0x49,0x32},
{1,1,0x7F,1,1},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
{0x63,0x14,8,0x14,0x63},{7,8,0x70,8,7},{0x61,0x51,0x49,0x45,0x43},{0,0x7F,0x41,0x41,0},
{2,4,8,0x10,0x20},{0,0x41,0x41,0x7F,0},{4,2,1,2,4},{0x40,0x40,0x40,0x40,0x40},{0,1,2,4,0}};
uint8_t vz_pixel(vz_t *v,int x,int y){
  bool css=(v->latch&0x10)!=0;
  if(v->latch&8){ // MODE1 128x64, 2bpp, scale x2, y3 (192)
    int sx=x/2, sy=y/3; if(sy>63)sy=63;
    uint8_t byte=v->ram[0x7000+sy*32+sx/4];
    int val=(byte>>(6-2*(sx&3)))&3;
    static const uint8_t set0[4]={1,2,3,4}, set1[4]={5,6,7,8};
    return css?set1[val]:set0[val];
  }
  // MODE0 text/SG4 32x16 cells, each 8x12
  int cx=x/8, cy=y/12, px=x&7, py=y%12;
  uint8_t cell=v->ram[0x7000+cy*32+cx];
  uint8_t bg=css?10:9;
  if(cell&0x80){ // SG4: colour bits6-4, quadrants bits3-0
    static const uint8_t sg[8]={1,2,3,4,5,6,7,8};
    int q=(py>=6?2:0)+(px>=4?1:0); // L3 L2 / L1 L0 mapping approx
    int bit=(q==0)?3:(q==1)?2:(q==2)?1:0;
    return (cell&(1u<<bit))?sg[(cell>>4)&7]:bg;
  }
  int code=cell&0x3F; int ch=code<32?code+64:code;
  bool inv=(cell&0x40)!=0;
  bool on=false;
  if(px>=1&&px<=5&&py>=2&&py<=8) on=(font5x7[ch-32][px-1]>>(py-2))&1;
  uint8_t fg=css?8:1;
  return (on!=inv)?fg:bg;
}
void vz_render_row(vz_t *v,int y,uint8_t *out){
  bool css=(v->latch&0x10)!=0;
  if(v->latch&8){ // MODE1 128x64, 2bpp, scale x2, y3 (192)
    int sy=y/3; if(sy>63)sy=63;
    static const uint8_t set0[4]={1,2,3,4}, set1[4]={5,6,7,8};
    const uint8_t *set=css?set1:set0;
    const uint8_t *row=&v->ram[0x7000+sy*32];
    for(int bx=0;bx<32;bx++){
      uint8_t byte=row[bx];
      for(int k=0;k<4;k++){
        uint8_t c=set[(byte>>(6-2*k))&3];
        out[bx*8+k*2]=c; out[bx*8+k*2+1]=c;
      }
    }
    return;
  }
  // MODE0 text/SG4 32x16 cells, each 8x12
  int cy=y/12, py=y%12;
  uint8_t bg=css?10:9, fg=css?8:1;
  static const uint8_t sg[8]={1,2,3,4,5,6,7,8};
  for(int cx=0;cx<32;cx++){
    uint8_t cell=v->ram[0x7000+cy*32+cx];
    uint8_t *o=out+cx*8;
    if(cell&0x80){ // SG4 quadrants
      uint8_t c=sg[(cell>>4)&7];
      int lb=(py>=6)?1:3, rb=(py>=6)?0:2; // L3 L2 / L1 L0
      uint8_t lc=(cell&(1u<<lb))?c:bg, rc=(cell&(1u<<rb))?c:bg;
      o[0]=o[1]=o[2]=o[3]=lc; o[4]=o[5]=o[6]=o[7]=rc;
    } else {
      int code=cell&0x3F; int ch=code<32?code+64:code;
      bool inv=(cell&0x40)!=0;
      o[0]=inv?fg:bg;
      for(int px=1;px<=5;px++){
        bool on=(py>=2&&py<=8)&&((font5x7[ch-32][px-1]>>(py-2))&1);
        o[px]=(on!=inv)?fg:bg;
      }
      o[6]=o[7]=inv?fg:bg;
    }
  }
}
void vz_frame_irq(vz_t *v){
  // Encode the frame that just ended, each row with the latch in
  // force at that row's centre (frame period 71600 cycles mapped
  // over 192 rows after ~1000 cycles of blanking; split position
  // approximate, but stable frame to frame, which is the point --
  // without the blanking offset FOX FORCE FIVE's first row caught
  // the CSS1 it holds through vsync). See vz.h.
  if(v->enc_pattern){
    uint8_t row_latch[176];
    uint8_t latch=v->frame_latch0;
    int t=0;
    for(int y=0;y<176;y++){
      int vy=y*192/176;
      uint32_t off=(uint32_t)((1000+(vy*2+1)*71600/384)/4); // cycles/4
      while(t<v->latch_n && v->latch_off[t]<=off) latch=v->latch_val[t++];
      row_latch[y]=latch;
    }
    encode_common(&v->ram[0x7000],row_latch,0,
                  v->enc_pattern,v->enc_colour,v->enc_map);
  }
  v->snap_seq++;
  v->frame_start_cycle=v->cycles;
  v->frame_latch0=(uint8_t)(v->latch&0x18); v->latch_n=0;
  v->irq_pending=true; v->vsync_bit=!v->vsync_bit; v->frame++;
}
void vz_run_cycles(vz_t *v,int budget){
  while(budget>0) budget-=vz_step(v);
}
void vz_run_frame(vz_t *v){
  vz_frame_irq(v);
  vz_run_cycles(v,3580000/50);
}

int vz_speaker_take(vz_t *v){
  int64_t area=v->speaker_area+(int64_t)v->speaker_level*
    (int64_t)(v->cycles-v->speaker_area_cycle);
  uint64_t dt=v->cycles-v->speaker_take_cycle;
  int64_t da=area-v->speaker_take_area;
  v->speaker_take_cycle=v->cycles; v->speaker_take_area=area;
  if(!dt) return v->speaker_level*256;
  // round to nearest: truncating toward zero biased quiet
  // sub-averages toward silence by up to a unit (v0.8.0)
  if(da>=0) return (int)((da*256+(int64_t)dt/2)/(int64_t)dt);
  return -(int)((-da*256+(int64_t)dt/2)/(int64_t)dt);
}
// Two-colour segment: colours c[4] each covering 2 pixels (MODE1) or
// an 8-pixel pattern with fg/bg. c1 = commonest (ties: lowest colour
// number, as the old counting encoder), c2 = next; pixels not c2
// take pattern 1 (third colours merge into c1, as before).
static void seg2(const uint8_t c[4], uint8_t *bits, uint8_t *col){
  int best=-1,bn=-1,second=-1,sn=-1;
  for(int i=0;i<4;i++){
    int n=0; for(int j=0;j<4;j++) if(c[j]==c[i]) n++;
    if(n>bn||(n==bn&&c[i]<best)){ second=best;sn=bn;best=c[i];bn=n; }
    else if(c[i]!=best&&(n>sn||(n==sn&&c[i]<second))){ second=c[i];sn=n; }
  }
  if(second<0) second=best;
  uint8_t b=0;
  if(best!=second)
    for(int k=0;k<4;k++) if(c[k]!=second) b|=(uint8_t)(0xC0>>(2*k));
  *bits=b;
  *col=(uint8_t)(((best==1?0:best)<<4)|(second==1?0:second));
}
static void seg_fg_bg(uint8_t pattern,uint8_t fg,uint8_t bg,
                      uint8_t *bits,uint8_t *col){
  if(fg==bg){ *bits=0; *col=(uint8_t)(((fg==1?0:fg)<<4)|(fg==1?0:fg)); return; }
  // count fg pixels vs bg: commonest is c1, ties to lowest colour
  int n=0; for(int i=0;i<8;i++) if(pattern&(0x80>>i)) n++;
  int c1,c2; bool invert;
  if(n>4||(n==4&&fg<bg)){ c1=fg;c2=bg;invert=false; }
  else { c1=bg;c2=fg;invert=true; }
  *bits=invert?(uint8_t)~pattern:pattern;
  *col=(uint8_t)(((c1==1?0:c1)<<4)|(c2==1?0:c2));
}
// Encode 176 rows from VRAM (2048 bytes at $7000). row_latch[y]
// (bits 0x18) picks mode/CSS per row for raster splits; NULL uses
// latch_const for every row (live encode, host tests).
static void encode_common(const uint8_t *vram,const uint8_t *row_latch,
                          uint8_t latch_const,uint8_t *pattern,
                          uint8_t *colour,const uint8_t colour_map[11]){
  static const uint8_t set0[4]={1,2,3,4},set1[4]={5,6,7,8};
  static const uint8_t sg[8]={1,2,3,4,5,6,7,8};
  static uint16_t tab[2][256]; static bool tab_built[2];
  static uint16_t tab0[2][256][12]; static bool tab0_built[2];
  for(int css=0;css<2;css++){
    if(!tab_built[css]){
      const uint8_t *set=css?set1:set0;
      uint8_t cmap[4]; for(int i=0;i<4;i++) cmap[i]=colour_map[set[i]];
      for(int b=0;b<256;b++){
        uint8_t c[4]={cmap[b>>6],cmap[(b>>4)&3],cmap[(b>>2)&3],cmap[b&3]};
        uint8_t bits,col; seg2(c,&bits,&col);
        tab[css][b]=bits|(col<<8);
      }
      tab_built[css]=true;
    }
    if(!tab0_built[css]){
      uint8_t bg=colour_map[css?10:9], fg=colour_map[css?8:1];
      for(int cell=0;cell<256;cell++) for(int py=0;py<12;py++){
        uint8_t pb,cb;
        if(cell&0x80){
          uint8_t c=colour_map[sg[(cell>>4)&7]];
          int lb=(py>=6)?1:3, rb=(py>=6)?0:2;
          uint8_t lc=(cell&(1u<<lb))?c:bg, rc=(cell&(1u<<rb))?c:bg;
          if(lc==rc){ pb=0; cb=(uint8_t)(((lc==1?0:lc)<<4)|(lc==1?0:lc)); }
          else {
            int c1=lc<rc?lc:rc, c2=lc<rc?rc:lc;
            pb=(uint8_t)(lc==c1?0xF0:0x0F);
            cb=(uint8_t)(((c1==1?0:c1)<<4)|(c2==1?0:c2));
          }
        } else {
          int code=cell&0x3F; int ch=code<32?code+64:code;
          bool inv=(cell&0x40)!=0;
          uint8_t pat=0;
          if(py>=2&&py<=8)
            for(int px=1;px<=5;px++)
              if((font5x7[ch-32][px-1]>>(py-2))&1) pat|=(uint8_t)(0x80>>px);
          if(inv) pat=(uint8_t)~pat;
          seg_fg_bg(pat,fg,bg,&pb,&cb);
        }
        tab0[css][cell][py]=pb|(cb<<8);
      }
      tab0_built[css]=true;
    }
  }
  for(int y=0;y<176;y++){
    uint8_t latch=row_latch?row_latch[y]:latch_const;
    int css=(latch&0x10)?1:0;
    int base=(y/8*32)*8+(y&7);
    if(latch&8){ // MODE1 128x64 2bpp
      int sy=(y*192/176)/3; if(sy>63)sy=63;
      const uint8_t *row=&vram[sy*32];
      for(int tx=0;tx<32;tx++){
        uint16_t e=tab[css][row[tx]];
        pattern[base+tx*8]=(uint8_t)e;
        colour[base+tx*8]=(uint8_t)(e>>8);
      }
    } else { // MODE0 text/SG4
      int vy=y*192/176, cy=vy/12, py=vy%12;
      for(int cx=0;cx<32;cx++){
        uint16_t e=tab0[css][vram[cy*32+cx]][py];
        pattern[base+cx*8]=(uint8_t)e;
        colour[base+cx*8]=(uint8_t)(e>>8);
      }
    }
  }
}
void vz_encode_frame(vz_t *v,uint8_t *pattern,uint8_t *colour,
                     const uint8_t colour_map[11]){
  encode_common(&v->ram[0x7000],NULL,v->latch,pattern,colour,colour_map);
}
