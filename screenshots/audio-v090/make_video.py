import struct,sys,subprocess
lists,wav,out=sys.argv[1:4]
data=open(lists,'rb').read(); vram=bytearray(16384)
pal=[(0,0,0),(0,0,0),(33,200,66),(94,220,120),(84,85,237),(125,118,252),(212,82,77),(66,235,245),(252,85,84),(255,121,120),(212,193,84),(230,206,128),(33,176,59),(201,91,186),(204,204,204),(255,255,255)]
def render():
    img=bytearray(256*192*3)
    for ty in range(24):
        for tx in range(32):
            name=vram[0x1800+ty*32+tx]; base=(ty//8)*2048+name*8
            for r in range(8):
                bits=vram[base+r]; col=vram[0x2000+base+r]; fg=pal[col>>4]; bg=pal[col&15]
                o=((ty*8+r)*256+tx*8)*3
                for b in range(8):
                    c=fg if bits>>(7-b)&1 else bg; img[o+b*3:o+b*3+3]=bytes(c)
    return bytes(img)
ff=subprocess.Popen(['ffmpeg','-y','-loglevel','error','-f','rawvideo','-pix_fmt','rgb24','-s','256x192','-r','59.94','-i','-','-i',wav,'-vf','scale=768:576:flags=neighbor','-c:v','libx264','-pix_fmt','yuv420p','-c:a','aac','-shortest',out],stdin=subprocess.PIPE)
i=0; count=0
while i+9<=len(data):
    n=data[i+3]|data[i+4]<<8; s=data[i+9:i+9+n]; i+=9+n
    if not s: continue
    if len(s)>2 and s[0]==0 and s[1]==4:
        sn=s[2]; p=3
        for k in range(sn):
            a=(s[p+3]|s[p+4]<<8)&0x3fff
            for b in range(4): vram[(a+b)&0x3fff]=s[p+5+b]
            p+=9
    else:
        p=0; vblank=True
        while p<len(s):
            op=s[p]
            if op==1 and p+3<len(s):
                a=(s[p+1]|s[p+2]<<8)&0x3fff; m=s[p+3]
                for b in range(m): vram[(a+b)&0x3fff]=s[p+4+b]
                p+=4+m
            elif op==2 and p+1<len(s): p+=2+s[p+1]
            elif op==3 and vblank: p+=3
            elif op in (3,4) and p+1<len(s): p+=2+2*s[p+1]
            elif op==0:
                if vblank: vblank=False; p+=1
                else: break
            else: break
    ff.stdin.write(render()); count+=1
ff.stdin.close(); ff.wait(); print(out,count,'frames')
