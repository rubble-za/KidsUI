"""Draws the KidsUI splash and the ring that runs around the little console's screen. usage: make_splash.py <output folder>
Makes bootlogo.bmp (shown by the handheld itself at power-on), logo.png (install screen) and one raw picture per
message for the start file. All have the same drawing in the same place, so nothing jumps while it starts."""
import os,sys,math,struct
from PIL import Image,ImageDraw,ImageFont
W,H,Z=640,480,4; HERE=os.path.dirname(os.path.abspath(__file__))
NIGHT=(24,19,62); BODY=(255,200,61); SHADE=(232,163,38); INK=(35,27,84); EDGE=(62,51,130); PINK=(255,107,139); MINT=(70,214,170); SKY=(94,178,255); WHITE=(255,255,255)
MESSAGES={'start':'','install':'Installing KidsUI','update':'Updating KidsUI','card':'Please put in the games card','missing':'KidsUI is missing. Copy it to the card again.','stock':'Please switch to the Anbernic system'}
font=lambda s: ImageFont.truetype(HERE+'/Fredoka-SemiBold.ttf',s*Z)
DROP=40 # how far everything sits below where it is drawn, so the picture is balanced without a message under it
RING,RADIUS,THICK=(35,25,165,139),21,5.5 # along the edge of the screen, in the console's own drawing
def around(n=6000):
    "points along the middle of the ring, clockwise from the top left, as they end up on the tilted console"
    x0,y0,x1,y1=(v+o for v,o in zip(RING,(THICK/2,THICK/2,-THICK/2,-THICK/2))); r=RADIUS-THICK/2; a,b=x1-x0-2*r,y1-y0-2*r; q=math.pi*r/2; total=2*(a+b)+4*q; out=[]
    for k in range(n):
        d=k/n*total
        for side,(length,f) in enumerate(((a,lambda t:(x0+r+t,y0)),(q,lambda t:(x1-r+r*math.sin(t/r),y0+r-r*math.cos(t/r))),(b,lambda t:(x1,y0+r+t)),(q,lambda t:(x1-r+r*math.cos(t/r),y1-r+r*math.sin(t/r))),(a,lambda t:(x1-r-t,y1)),(q,lambda t:(x0+r-r*math.sin(t/r),y1-r+r*math.cos(t/r))),(b,lambda t:(x0,y1-r-t)),(q,lambda t:(x0+r-r*math.cos(t/r),y0+r-r*math.sin(t/r))))):
            if d<=length: x,y=f(d); break
            d-=length
        c,s=math.cos(math.radians(7)),math.sin(math.radians(7)); x-=100; y-=125
        out.append((220+100+x*c+y*s,22+DROP+125-x*s+y*c))
    return out
def ring_file(path):
    "256 colours with strength, from the head of the ring to the end of its tail, then every pixel: x, y, coverage, place along the ring"
    import numpy as np
    pts=np.array(around()); stops=((0,(255,255,255),1),(10,(255,255,255),1),(34,MINT,1),(78,SKY,1),(122,PINK,1),(168,PINK,0),(255,PINK,0)); lut=b''
    for i in range(256):
        (p,c,a),(p2,c2,a2)=next((u,v) for u,v in zip(stops,stops[1:]) if u[0]<=i<=v[0]); t=(i-p)/(p2-p)
        lut+=bytes([round(c[k]+(c2[k]-c[k])*t) for k in range(3)]+[round(255*(a+(a2-a)*t))])
    rows=[]
    for y in range(int(pts[:,1].min())-5,int(pts[:,1].max())+6):
        for x in range(int(pts[:,0].min())-5,int(pts[:,0].max())+6):
            d=np.hypot(pts[:,0]-x-.5,pts[:,1]-y-.5); k=int(d.argmin()); cover=min(1,max(0,THICK/2+.5-d[k]))
            if cover>0: rows.append(struct.pack('<HHBB',x,y,round(cover*255),k*256//len(pts)))
    open(path,'wb').write(lut+struct.pack('<I',len(rows))+b''.join(rows))
def art():
    i=Image.new('RGB',(W*Z,H*Z),NIGHT); d=ImageDraw.Draw(i); z=lambda *a: [round(v*Z) for v in a]
    dot=lambda x,y,r,c: d.ellipse(z(x-r,y-r,x+r,y+r),fill=c)
    def plus(x,y,r,t,c):
        d.rounded_rectangle(z(x-r,y-t,x+r,y+t),t*Z*.6,fill=c); d.rounded_rectangle(z(x-t,y-r,x+t,y+r),t*Z*.6,fill=c)
    def ring(x,y,r,c): d.ellipse(z(x-r,y-r,x+r,y+r),outline=c,width=5*Z)
    # a few toys floating around, quiet enough to leave the middle alone
    dim=lambda c,a=.5: tuple(round(c[k]*a+NIGHT[k]*(1-a)) for k in range(3))
    dot(92,92,13,dim(PINK)); plus(166,196,15,5,dim(MINT)); ring(74,286,15,dim(SKY)); dot(178,64,6,dim(BODY)); dot(136,336,7,dim(MINT))
    plus(548,86,16,5.5,dim(SKY)); ring(486,190,12,dim(PINK)); dot(566,214,9,dim(BODY)); dot(470,58,7,dim(MINT)); plus(560,322,12,4,dim(PINK)); dot(502,334,5,dim(SKY))
    # the handheld, tipped a little to one side
    m=Image.new('RGBA',(200*Z,260*Z),(0,0,0,0)); e=ImageDraw.Draw(m); r=lambda x0,y0,x1,y1,q,c: e.rounded_rectangle(z(x0,y0,x1,y1),q*Z,fill=c)
    r(30,26,170,238,26,SHADE); r(30,20,170,230,26,BODY); e.rounded_rectangle(z(*RING),RADIUS*Z,fill=INK,outline=EDGE,width=round(THICK*Z)) # the ring is the edge of the screen itself
    for x in (78,122): e.ellipse(z(x-9,62,x+9,86),fill=WHITE); e.ellipse(z(x-3,67,x+6,78),fill=INK)
    e.arc(z(82,78,118,112),20,160,fill=WHITE,width=6*Z)
    for a in (20,160): x,y=100+15*math.cos(math.radians(a)),95+14*math.sin(math.radians(a)); e.ellipse(z(x-3,y-3,x+3,y+3),fill=WHITE)
    for x in (62,138): e.ellipse(z(x-7,90,x+7,99),fill=PINK)
    r(51,167,89,179,5,INK); r(64,154,76,192,5,INK)
    e.ellipse(z(112,168,132,188),fill=PINK); e.ellipse(z(132,151,152,171),fill=MINT)
    r(80,207,96,213,3,SHADE); r(104,207,120,213,3,SHADE)
    m=m.rotate(7,Image.BICUBIC,center=(100*Z,125*Z)); i.paste(m,(round(220*Z),round(22*Z)),m)
    a,b=d.textlength('Kids',font=font(84)),d.textlength('UI',font=font(84)); x=(W*Z-a-b)/2
    d.text((x,322*Z),'Kids',font=font(84),fill=WHITE,anchor='lm'); d.text((x+a,322*Z),'UI',font=font(84),fill=BODY,anchor='lm')
    low=Image.new('RGB',i.size,NIGHT); low.paste(i,(0,DROP*Z)); return low
def main(out):
    os.makedirs(out,exist_ok=True); ring_file(out+'/ring.bin'); base=art(); small=base.resize((W,H),Image.LANCZOS)
    small.save(out+'/bootlogo.bmp'); small.save(out+'/logo.png')
    for n,t in MESSAGES.items():
        i=base.copy(); d=ImageDraw.Draw(i)
        if t: d.text((W*Z/2,446*Z),t,font=font(23),fill=(190,184,228),anchor='mm')
        i.resize((W,H),Image.LANCZOS).save(f'{out}/{n}.png'); open(f'{out}/{n}.rgb','wb').write(i.resize((W,H),Image.LANCZOS).tobytes())
if __name__=='__main__': main(sys.argv[1])
