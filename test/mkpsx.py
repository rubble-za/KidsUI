"""A tiny PlayStation disc, made from nothing: a program of our own that fills the screen with one colour and loops.
No BIOS, licence text or logo: the emulator's own stand-in BIOS starts it. Raw MODE2/2352 sectors, for a .cue."""
import struct
def program(rgb):
    "MIPS machine code"
    T0,T1,T2=8,9,10; code=[]
    lui=lambda r,v: 0x3C000000|r<<16|v
    ori=lambda r,s,v: 0x34000000|s<<21|r<<16|v
    def put(value,port): code.extend([lui(T1,value>>16),ori(T1,T1,value&0xffff),0xAC000000|T0<<21|T1<<16|port])
    GP0,GP1=0x1810,0x1814; r,g,b=rgb
    code.append(lui(T0,0x1F80))
    for v in (0x00000000,0x08000001,0x06C60260,0x07040010,0x03000000): put(v,GP1) # reset, 320x240, picture ranges, on
    loop=len(code)
    for v in (0x02000000|b<<16|g<<8|r,0,240<<16|320): put(v,GP0) # fill the whole picture
    code.extend([lui(T2,1),0x24000000|T2<<21|T2<<16|0xffff,0x14000000|T2<<21|0xfffe,0]) # wait a while
    code.extend([0x08000000|((0x80010000+4*loop)>>2&0x3ffffff),0])
    return struct.pack(f'<{len(code)}I',*code)
def exe(rgb):
    h=bytearray(2048); h[:8]=b'PS-X EXE'; struct.pack_into('<IIII',h,0x10,0x80010000,0,0x80010000,2048); struct.pack_into('<I',h,0x30,0x801FFFF0)
    return bytes(h)+program(rgb).ljust(2048,b'\0')
def both(v,size=4): f='I' if size==4 else 'H'; return struct.pack('<'+f,v)+struct.pack('>'+f,v)
def record(name,lba,size,folder=False):
    r=bytes([0])+both(lba)+both(size)+bytes(7)+bytes([2 if folder else 0,0,0])+both(1,2)+bytes([len(name)])+name
    r+=bytes((len(r)+1)%2); return bytes([len(r)+1])+r
def disc(rgb,sectors=200):
    program_file=exe(rgb); cnf=b'BOOT = cdrom:\\PSX.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFFF0\r\n'
    ROOT,CNF,EXE=20,21,22; data={}
    pvd=bytearray(2048); pvd[:7]=b'\x01CD001\x01'; pvd[8:40]=b'PLAYSTATION'.ljust(32); pvd[40:72]=b'KIDSTEST'.ljust(32)
    pvd[80:88]=both(sectors); pvd[120:124]=both(1,2); pvd[124:128]=both(1,2); pvd[128:132]=both(2048,2); pvd[132:140]=both(10)
    struct.pack_into('<I',pvd,140,18); struct.pack_into('>I',pvd,148,19); pvd[156:190]=record(b'\0',ROOT,2048,True); data[16]=bytes(pvd)
    data[17]=b'\xffCD001\x01'
    data[18]=bytes([1,0])+struct.pack('<IH',ROOT,1)+bytes(2); data[19]=bytes([1,0])+struct.pack('>IH',ROOT,1)+bytes(2)
    data[ROOT]=record(b'\0',ROOT,2048,True)+record(b'\1',ROOT,2048,True)+record(b'PSX.EXE;1',EXE,len(program_file))+record(b'SYSTEM.CNF;1',CNF,len(cnf))
    data[CNF]=cnf
    for i in range(len(program_file)//2048): data[EXE+i]=program_file[i*2048:(i+1)*2048]
    bcd=lambda v: v//10*16+v%10
    out=bytearray()
    for n in range(sectors):
        a=n+150; head=bytes([bcd(a//4500),bcd(a//75%60),bcd(a%75),2])
        out+=b'\0'+b'\xff'*10+b'\0'+head+bytes([0,0,8,0])*2+data.get(n,b'').ljust(2048,b'\0')+bytes(280)
    return bytes(out)
def cue(*files):
    "the sheet for a data track and any audio tracks"
    return ''.join(f'FILE "{f}" BINARY\r\n  TRACK {i+1:02d} {"AUDIO" if i else "MODE2/2352"}\r\n    INDEX 01 00:00:00\r\n' for i,f in enumerate(files))
