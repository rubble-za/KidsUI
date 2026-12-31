"""dmenu.bin is a script with an archive behind it. Makes ours: our script, splash program and pictures, NextUI's unzip.
usage: make_start_file.py <official dmenu.bin> <patched boot.sh> <splash program> <picture folder> <out>"""
import gzip,glob,io,os,sys,tarfile
old,script,prog,pics,out=sys.argv[1:]; d=open(old,'rb').read(); s=open(script,'rb').read()
i=d.index(b'\nBINARY\n')+8; assert b'\nBINARY\n' not in s and s.endswith(b'\n')
src=tarfile.open(fileobj=io.BytesIO(d[i:]),mode='r:gz'); files={n:(src.extractfile(n).read(),0o755) for n in ('unzip','shim-common.sh')}
files['fbsplash']=(open(prog,'rb').read(),0o755)
for p in sorted(glob.glob(pics+'/*.rgb')+[pics+'/ring.bin']): files[os.path.basename(p)]=(open(p,'rb').read(),0o644)
b=io.BytesIO()
with tarfile.open(fileobj=b,mode='w',format=tarfile.USTAR_FORMAT) as t:
    for n,(data,mode) in files.items(): e=tarfile.TarInfo(n); e.size=len(data); e.mode=mode; t.addfile(e,io.BytesIO(data))
open(out,'wb').write(s+b'BINARY\n'+gzip.compress(b.getvalue(),9,mtime=0))
