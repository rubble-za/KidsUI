"""Draws the welcome pages for the RG40XX V. usage: make_welcome.py <output folder>"""
import os,sys
from PIL import Image,ImageDraw
from make_splash import W,H,Z,NIGHT,BODY,SHADE,INK,PINK,MINT,SKY,WHITE,font
SOFT=(190,184,228); CARD=(38,31,88); GREY=(120,112,170)
class Page:
    def __init__(s,title,at,last=False):
        s.i=Image.new('RGB',(W*Z,H*Z),NIGHT); s.d=ImageDraw.Draw(s.i); s.text(320,34,title,30,WHITE)
        for k in range(3): s.dot(296+k*24,452,5,BODY if k==at else (70,62,120))
        s.pill(546,452,'Play!' if last else 'Next','A',MINT)
        if at: s.pill(94,452,'Back','B',PINK)
    z=staticmethod(lambda *a: [round(v*Z) for v in a])
    def box(s,x0,y0,x1,y1,r,c): s.d.rounded_rectangle(s.z(x0,y0,x1,y1),r*Z,fill=c)
    def dot(s,x,y,r,c): s.d.ellipse(s.z(x-r,y-r,x+r,y+r),fill=c)
    def text(s,x,y,t,size,c,a='mm'): s.d.text(s.z(x,y),t,font=font(size),fill=c,anchor=a)
    def line(s,*p,c=WHITE): s.d.line(s.z(*p),fill=c,width=3*Z,joint='curve'); s.dot(p[-2],p[-1],4.5,c)
    def pill(s,x,y,t,b,c): s.dot(x-30,y,15,c); s.text(x-30,y,b,19,INK); s.text(x-8,y,t,22,WHITE,'lm')
    def label(s,x,y,head,lines,c,a='lm'):
        s.text(x,y,head,24,c,a)
        for k,t in enumerate(lines): s.text(x,y+24+k*21,t,18,SOFT,a)
    def plus(s,x,y,r,t,c): s.box(x-r,y-t,x+r,y+t,t*.6,c); s.box(x-t,y-r,x+t,y+r,t*.6,c)
def face(p,x,y,k=1):
    for e in (-1,1): p.dot(x+e*24*k,y-6*k,9*k,WHITE); p.dot(x+e*24*k+1.5*k,y-5*k,4*k,INK); p.dot(x+e*42*k,y+12*k,6*k,PINK)
    p.d.arc(p.z(x-16*k,y-6*k,x+16*k,y+24*k),25,155,fill=WHITE,width=round(5*k*Z))
def controls(p,x,y,k):
    "the lower half: x,y is its middle, k its size. 1 is as wide as the small drawing"
    d=lambda a,b: (x+a*k,y+b*k); R=dict(pad=d(-66,-38),x=d(66,-62),y=d(43,-39),a=d(89,-39),b=d(66,-16),m=d(0,-58),sel=d(-17,-12),start=d(17,-12),stick=d(-52,46))
    p.plus(*R['pad'],26*k,8.5*k,INK)
    for n,c in (('x',SKY),('y',MINT),('a',MINT),('b',PINK)): p.dot(*R[n],11.5*k,dict(x=SKY,y=(255,240,190),a=MINT,b=PINK)[n]); p.text(*R[n],n.upper(),13*k,INK)
    p.dot(*R['m'],8*k,INK); p.text(*R['m'],'M',10*k,WHITE)
    for n in ('sel','start'): a,b=R[n]; p.box(a-10*k,b-4*k,a+10*k,b+4*k,4*k,INK)
    p.dot(*R['stick'],23*k,PINK); p.dot(*R['stick'],20*k,INK); p.dot(*R['stick'],13*k,GREY)
    for q in range(4): a,b=d(52+q*10,44+q*2); p.box(a-2*k,b-11*k,a+2*k,b+11*k,2*k,SHADE)
    return R
def outside():
    p=Page('Hello! This is your handheld',0); L,T,Rr,B=212,68,428,404
    p.box(L-7,96,L+10,150,6,SKY); p.box(Rr-10,96,Rr+7,128,6,MINT); p.box(Rr-10,142,Rr+5,156,6,PINK); p.box(Rr-10,300,Rr+4,328,3,GREY)
    p.box(L,T+6,Rr,B,24,SHADE); p.box(L,T,Rr,B-6,24,BODY); p.box(L+12,T+12,Rr-12,T+156,10,INK); face(p,320,T+82,1.15); controls(p,320,T+248,1.0)
    p.box(292,B-4,318,B+3,2,INK); p.box(330,B-4,342,B+3,2,INK)
    p.line(178,123,200,123,c=SKY); p.label(172,112,'Volume',['louder or','quieter'],SKY,'rm')
    p.line(462,112,440,112,c=MINT); p.label(468,101,'Power',['press: sleep','hold: on or off'],MINT)
    p.line(462,190,446,190,446,149,436,149,c=PINK); p.label(468,190,'Reset',["please don't",'press this one'],PINK)
    p.line(462,314,437,314,c=SOFT); p.label(468,303,'Memory card',['leave it inside'],WHITE)
    p.label(172,226,'L and R',['four buttons','on the back'],WHITE,'rm')
    p.line(178,375,196,375,196,416,305,416,305,410,c=BODY); p.label(172,352,'Underneath',['charger and','headphones'],BODY,'rm')
    return p.i
def buttons():
    p=Page('What the buttons do',1); p.box(150,112,490,398,30,SHADE); p.box(150,106,490,390,30,BODY); R=controls(p,320,250,1.5)
    e=lambda n,dx,dy: (R[n][0]+dx,R[n][1]+dy)
    p.line(140,176,*e('pad',-36,-17),c=WHITE); p.label(134,164,'Move',['up, down,','left, right'],WHITE,'rm')
    p.line(140,320,*e('stick',-33,0),c=WHITE); p.label(134,308,'Move too',['in some','games'],WHITE,'rm')
    x,y=e('m',0,-14); p.line(320,104,x,y,c=INK); p.d.line(p.z(320,92,320,106),fill=WHITE,width=3*Z); p.text(320,76,'Menu: colours, or leave a game',20,WHITE)
    p.line(500,192,*e('a',19,0),c=MINT); p.label(506,180,'A is yes',['open and','choose'],MINT)
    p.line(500,300,*e('b',17,6),c=PINK); p.label(506,290,'B is back',['or no'],PINK)
    p.text(320,416,'Every game uses the buttons in its own way',18,SOFT)
    return p.i
def stopping():
    p=Page('Before you stop playing',2,True)
    for k,(c,head,t) in enumerate(((BODY,'Save inside your game','Look for "Save" in the game itself'),(SKY,'Press M, then choose Quit','That takes you back to your games'),(MINT,'Press Power to sleep','Your game waits for you'))):
        y=128+k*104; p.box(60,y-44,580,y+44,20,CARD); p.dot(112,y,30,c); p.text(164,y-13,head,26,WHITE,'lm'); p.text(164,y+17,t,19,SOFT,'lm')
    y=128; p.box(97,y-15,127,y+15,4,INK); p.box(104,y-15,120,y-4,1,WHITE); p.box(103,y+2,121,y+15,1,GREY)
    p.dot(112,232,17,INK); p.text(112,232,'M',22,WHITE)
    y=336; p.d.arc(p.z(98,y-13,126,y+15),-55,235,fill=INK,width=5*Z); p.box(109.5,y-19,114.5,y-1,2,INK)
    return p.i
if __name__=='__main__':
    os.makedirs(sys.argv[1],exist_ok=True)
    for n,f in enumerate((outside,buttons,stopping),1): f().resize((W,H),Image.LANCZOS).save(f'{sys.argv[1]}/welcome{n}.png')
