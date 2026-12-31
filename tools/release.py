#!/usr/bin/env python3
"""Signs a KidsUI update. Needs openssl 3.
  release.py newkey <signing-key.pem> <src/kids_key.h>          once, makes the key pair
  release.py sign <signing-key.pem> <version> <MinUI.zip> <output folder> [one line of notes]
The output folder then holds kidsui-update.txt and kidsui-update.zip. Upload both to the GitHub release."""
import hashlib,os,re,shutil,subprocess,sys,tempfile
run=lambda *a,**k: subprocess.run(a,check=True,capture_output=True,**k).stdout
def public(key): return run('openssl','pkey','-in',key,'-pubout','-outform','DER')[-32:]
def header(key): return '// Public half of the update signing key. The private half never goes into the repository.\n#define KIDS_PUBLIC_KEY {'+','.join('0x%02x'%b for b in public(key))+'}\n'
def sign(key,body):
    with tempfile.TemporaryDirectory() as t:
        open(t+'/b','wb').write(body); return run('openssl','pkeyutl','-sign','-inkey',key,'-rawin','-in',t+'/b')
def info(key,version,size,sha,notes,platform='h700'):
    assert re.fullmatch(r'\d+\.\d+\.\d+',version) and '\n' not in notes and len(notes)<=44, 'notes: one line, 44 characters at most'
    body=f'version={version}\nplatform={platform}\nsize={size}\nsha256={sha}\nnotes={notes}\n'.encode()
    return b'KIDSUI-UPDATE-1\nsignature='+sign(key,body).hex().encode()+b'\n'+body
if __name__=='__main__':
    if len(sys.argv)<4: sys.exit(__doc__)
    cmd,key=sys.argv[1:3]
    if cmd=='newkey':
        if os.path.exists(key): sys.exit('That key exists already. Replacing it would lock out every handheld that has KidsUI.')
        run('openssl','genpkey','-algorithm','ed25519','-out',key); os.chmod(key,0o600); open(sys.argv[3],'w').write(header(key))
    elif cmd=='sign':
        version,z,out=sys.argv[3:6]; notes=sys.argv[6] if len(sys.argv)>6 else ''
        os.makedirs(out,exist_ok=True); data=open(z,'rb').read(); shutil.copyfile(z,out+'/kidsui-update.zip')
        open(out+'/kidsui-update.txt','wb').write(info(key,version,len(data),hashlib.sha256(data).hexdigest(),notes))
        print('Signed',version,len(data),'bytes')
