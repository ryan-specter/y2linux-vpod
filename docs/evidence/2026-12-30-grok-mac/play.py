#!/usr/bin/env python3
# play.py name runner [env...]: boot, try to start music, report dsp jobs
import os, sys, time, subprocess, threading, re, struct, zlib
W='/tmp/gmac'; R='/Users/ryan/Documents/GitHub/vpod-port'
name, runner = sys.argv[1], sys.argv[2]
run=f'{W}/pl-{name}/'; os.makedirs(run, exist_ok=True)
for f in os.listdir(run): os.unlink(run+f)
drive=W+'/data/Drive'
env=dict(os.environ)
env.update(RUNNER_TMP=run, FRAMES_FIFO=run+'frames.fifo', AUDIO_OUT='-', CLICKER='0', VPOD_MACHINE='classic',
  VPOD_USB_VBUS='1', VPOD_EMU_MODE='performance', VPOD_CLASSIC_RAM_MB='96', VPOD_VPU='0',
  VDISK=drive, VDISK_SECTOR_SIZE='4096', VDISK_FIRMWARE=R+'/firmware/.cache/classic/qemu/Firmware-38.9.0.5',
  PODIUM_GUID=os.environ['TEST_GUID'], HIBERNATE_ON_EOF='1', VDISK_READONLY='1')
body=R+'/firmware/guest/classic-2.0.5/reprise.bin'; disk=None; keys=os.environ.get('KEYS','P')
for e in sys.argv[3:]:
    k,v=e.split('=',1)
    if k=='BODY': body=v
    elif k=='DISK': disk=v
    elif k=='KEYS': keys=v
    elif v=='': env.pop(k,None)
    else: env[k]=v
p=subprocess.Popen([runner,body,disk or env.get('VDISK',drive)],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=open(run+'log','w'),env=env,cwd=R,bufsize=0)
st={'last':b'','loud':0}
def rd(fd,n):
    b=bytearray()
    while len(b)<n:
        c=os.read(fd,n-len(b))
        if not c: raise EOFError
        b+=c
    return bytes(b)
def fr():
    while not os.path.exists(run+'frames.fifo'): time.sleep(0.05)
    fd=os.open(run+'frames.fifo',os.O_RDONLY)
    try:
        while True:
            h=rd(fd,16); m,w,hh,seq=struct.unpack('<4sHHI',h[:12])
            if m==b'IPF1': st['last']=rd(fd,w*hh*2)
    except EOFError: pass
def au():
    while True:
        c=os.read(p.stdout.fileno(),65536)
        if not c: return
        if any(c[::32]): st['loud']+=len(c)
for fn in (fr,au): threading.Thread(target=fn,daemon=True).start()
def png(path, data):
    rows=bytearray()
    for y in range(240):
        rows.append(0)
        for (v,) in struct.iter_unpack('<H', data[y*640:(y+1)*640]):
            rows += bytes(((v>>11)*255//31, ((v>>5)&63)*255//63, (v&31)*255//31))
    def ch(t,d): return struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
    open(path,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',320,240,8,2,0,0,0))+ch(b'IDAT',zlib.compress(bytes(rows)))+ch(b'IEND',b''))
t0=time.time()
while not st['last'] and time.time()-t0<60 and p.poll() is None: time.sleep(0.2)
time.sleep(8)
p.stdin.write(b'~s')
st['loud']=0
for k in keys.split(','):
    if k in 'eq': p.stdin.write(b'T'+k.encode()); time.sleep(0.2); p.stdin.write(b'&'); time.sleep(0.5)
    elif k=='w': time.sleep(2)
    else:
        k='C' if k=='S' else k
        p.stdin.write(k.encode()); time.sleep(0.1); p.stdin.write(k.lower().encode()); time.sleep(2)
time.sleep(10)
if st['last']: png(f'{W}/pl-{name}.png', st['last'])
p.terminate()
try: p.wait(5)
except Exception: p.kill()
log=open(run+'log',errors='replace').read()
d=[int(x) for x in re.findall(r'dspjobs=(\d+)',log)]
ata=re.findall(r'ata=(\d+/\d+)',log)
print(name,'dspjobs',sum(d),'loudKB',st['loud']//1024,'ata',ata[-8:-7],ata[-1:], [l for l in log.splitlines() if l.startswith(('dsp','vdisk','audio'))][:4])
