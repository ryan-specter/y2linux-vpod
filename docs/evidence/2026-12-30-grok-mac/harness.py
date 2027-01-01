#!/usr/bin/env python3
# daemon harness: h.py start runner [env...] ; h.py cmd ...
import os, sys, time, struct, subprocess, threading, json, zlib, socket, re, signal
W='/tmp/gmac'; R='/Users/ryan/Documents/GitHub/vpod-port'; M=R+'/platform/macos'
SOCK=W+'/sock'
def png(path, data):
    rows=bytearray()
    for y in range(240):
        rows.append(0)
        for (v,) in struct.iter_unpack('<H', data[y*640:(y+1)*640]):
            rows += bytes(((v>>11)*255//31, ((v>>5)&63)*255//63, (v&31)*255//31))
    def ch(t,d): return struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
    open(path,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',320,240,8,2,0,0,0))+ch(b'IDAT',zlib.compress(bytes(rows)))+ch(b'IEND',b''))

def daemon(runner, extra):
    run=W+'/run/'; drive=W+'/data/Drive'
    for f in os.listdir(run): os.unlink(run+f)
    env=dict(os.environ)
    env.update(RUNNER_TMP=run, FRAMES_FIFO=run+'frames.fifo', AUDIO_OUT='-', CLICKER='1', VPOD_MACHINE='classic',
      VPOD_ROOT=R, VPOD_DATA_DIR=W+'/data', VPOD_DISK=drive, VPOD_USB_VBUS='1', VPOD_EMU_MODE='performance',
      VPOD_CLASSIC_RAM_MB='96', VPOD_VPU='0', VPOD_RADIO_CTL=M+'/vpod-host-ctl', VPOD_INSTALL_CTL=M+'/vpod-install-ctl',
      VPOD_LIBRARY_CTL=M+'/vpod-library-ctl', IRIDIUM_YT_LIB=M+'/vpod-library-ctl', VPOD_POWEROFF_FLAG=run+'poweroff.flag',
      VPOD_YOUTUBE_CTL=M+'/.build/iridium-youtube-ctl', IRIDIUM_YT_STATE_DIR=W+'/data/ytmusic',
      VDISK=drive, VDISK_SECTOR_SIZE='4096', VDISK_FIRMWARE=R+'/firmware/.cache/classic/qemu/Firmware-38.9.0.5',
      PATH='/opt/homebrew/sbin:/opt/homebrew/bin:'+env['PATH'])
    env['PODIUM_GUID']=os.environ['TEST_GUID']
    body=R+'/firmware/guest/classic-2.0.5/reprise.bin'
    for e in extra:
        k,v=e.split('=',1)
        if k=='BODY': body=v
        elif v=='': env.pop(k,None)
        else: env[k]=v
    t0=time.monotonic()
    now=lambda: time.monotonic()-t0
    p=subprocess.Popen([runner,body,env.get('VDISK',drive)],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=env,cwd=R,bufsize=0)
    frames=[]; st={'last':b''}; audio=[]; logs=[]; events=[]
    def rd(fd,n):
        b=bytearray()
        while len(b)<n:
            c=os.read(fd,n-len(b))
            if not c: raise EOFError
            b+=c
        return bytes(b)
    def fr():
        while not os.path.exists(run+'frames.fifo'): time.sleep(0.01)
        fd=os.open(run+'frames.fifo',os.O_RDONLY)
        try:
            while True:
                h=rd(fd,16); m,w,hh,seq=struct.unpack('<4sHHI',h[:12])
                if m==b'IPE1': events.append((now(),w,seq)); continue
                th=now(); d=rd(fd,w*hh*2); t=now()
                frames.append((t,seq,t-th)); st['last']=d
        except EOFError: pass
    def au():
        while True:
            c=os.read(p.stdout.fileno(),65536)
            if not c: return
            audio.append((now(),len(c),any(c[::64])))
    def lg():
        f=open(W+'/runner.log','w')
        for line in p.stderr:
            s=line.decode('utf8','replace'); t=now()
            f.write('%.3f %s'%(t,s)); f.flush(); logs.append((t,s))
    for fn in (fr,au,lg): threading.Thread(target=fn,daemon=True).start()
    def key(b): p.stdin.write(b)
    key(b'~s')
    def press(k):
        if k=="S": key(b"C"); time.sleep(0.085); key(b"c")
        elif k in 'MBFP': key(k.encode()); time.sleep(0.085); key(k.lower().encode())
        elif k in 'eq': key(b'T'+k.encode()); time.sleep(0.2); key(b'&')
        else: key(k.encode())
    def stats(a,b):
        fs=[f for f in frames if a<=f[0]<=b]
        iv=sorted((fs[i+1][0]-fs[i][0])*1000 for i in range(len(fs)-1))
        drop=sum(fs[i+1][1]-fs[i][1]-1 for i in range(len(fs)-1))
        o={'frames':len(fs),'fps':round(len(fs)/(b-a),1),'dropped':drop}
        if iv: o.update(med=round(iv[len(iv)//2],1),p95=round(iv[int(len(iv)*.95)],1),max=round(iv[-1],1),xfer=round(sum(f[2] for f in fs)/len(fs)*1000,1))
        au_=[x for x in audio if a<=x[0]<=b]
        if au_:
            o['audio_rate']=round(sum(x[1] for x in au_)/(b-a)/176400,3)
            o['audio_maxgap_ms']=round(max([(au_[i+1][0]-au_[i][0])*1000 for i in range(len(au_)-1)] or [0]),1)
            o['loud']=sum(1 for x in au_ if x[2])
            # simulate AudioEngine: 1536 frames per cb
            cb=6144; per=1536/44100; buf=0; i=0; t=a+per; und=0; n=0
            while t<b:
                while i<len(au_) and au_[i][0]<=t: buf+=au_[i][1]; i+=1
                if t>a+1:
                    n+=1
                    if buf<cb: und+=1
                buf=max(0,buf-cb); t+=per
            o['sim_underruns']='%d/%d'%(und,n)
            buf=0; i=0; t=a+per; und=0; n=0; prime=True; since=0
            while t<b:
                while i<len(au_) and au_[i][0]<=t: buf+=au_[i][1]; i+=1
                if prime and buf>0:
                    since=since or t
                    if buf>=5292*4 or t-since>0.15: prime=False; since=0
                if not prime:
                    if t>a+1: n+=1
                    if buf<cb:
                        prime=True
                        if t>a+1: und+=1
                    buf=max(0,buf-cb)
                t+=per
            o['sim_prebuf']='%d/%d'%(und,n)
        return o
    if os.path.exists(SOCK): os.unlink(SOCK)
    s=socket.socket(socket.AF_UNIX); s.bind(SOCK); s.listen(1)
    while True:
        c,_=s.accept(); cmd=c.makefile().readline().strip().split(); out=''
        try:
            k=cmd[0]
            if k=='wait':
                while not frames and now()<60 and p.poll() is None: time.sleep(0.05)
                out='first frame %.2f'%(frames[0][0] if frames else -1)
            elif k=='k':
                for x in cmd[1:]:
                    n=1
                    if '*' in x: x,n=x.split('*'); n=int(n)
                    for _ in range(n): press(x); time.sleep(0.15)
                out='ok'
            elif k=='slow':
                for x in cmd[1:]:
                    n=1
                    if '*' in x: x,n=x.split('*'); n=int(n)
                    for _ in range(n): press(x); time.sleep(0.45)
                out='ok'
            elif k=='raw': key(bytes.fromhex(cmd[1])); out='ok'
            elif k=='shot': png(cmd[1] if len(cmd)>1 else W+'/s.png', st['last']); out='ok'
            elif k=='lat':
                res=[]
                for i in range(int(cmd[1])):
                    time.sleep(0.6); n0=len(frames); t=now()
                    key(b'T'+(b'e' if i%2==0 else b'q'))
                    while len(frames)==n0 and now()-t<2: time.sleep(0.001)
                    res.append(round((frames[n0][0]-t)*1000) if len(frames)>n0 else -1)
                    time.sleep(0.2); key(b'&')
                out=json.dumps(res)
            elif k=='trans':
                # select/menu transitions
                res=[]
                for i in range(int(cmd[1])):
                    for kk in ('S','M'):
                        time.sleep(0.8); t=now(); press(kk); time.sleep(1.0)
                        fs=[f for f in frames if f[0]>=t]
                        if len(fs)>1:
                            iv=sorted((fs[j+1][0]-fs[j][0])*1000 for j in range(len(fs)-1))
                            res.append(dict(k=kk,n=len(fs),lat=round((fs[0][0]-t)*1000),span=round((fs[-1][0]-fs[0][0])*1000),fps=round((len(fs)-1)/(fs[-1][0]-fs[0][0]),1),med=round(iv[len(iv)//2],1),max=round(iv[-1],1),drop=fs[-1][1]-fs[0][1]-(len(fs)-1),xfer=round(sum(f[2] for f in fs)/len(fs)*1000,1)))
                        else: res.append(dict(k=kk,n=len(fs)))
                out='\n'.join(json.dumps(r) for r in res)
            elif k=='spin':
                dur=float(cmd[1]); t=now(); key(b'T'); i=0
                while now()-t<dur:
                    key(b'e' if (i//12)%2==0 else b'q'); i+=1; time.sleep(0.08)
                key(b'&'); out=json.dumps(stats(t,now()))
            elif k=='stats':
                d=float(cmd[1]); out=json.dumps(stats(now()-d,now()))
            elif k=='clock':
                g=[(t,int(re.search(r'gt=(\d+)',l).group(1))) for t,l in logs if l.startswith('st ')]
                out='guest/wall %.4f over %.1fs'%((g[-1][1]-g[0][1])/1000/(g[-1][0]-g[0][0]), g[-1][0]-g[0][0])
            elif k=='ev': out=str([e for e in events if e[1]!=1][-20:])
            elif k=='frames':
                d=float(cmd[1]); out=' '.join('%.0f'%(f[0]*1000) for f in frames if f[0]>now()-d)
            elif k=='pid': out=str(p.pid)
            elif k=='quit':
                key(b'Z')
                try: p.wait(5)
                except Exception: p.kill()
                c.sendall(b'bye'); c.close(); return
        except Exception as e: out='err %r'%e
        c.sendall(out.encode()); c.close()

if sys.argv[1]=='start':
    if os.path.exists(SOCK): os.unlink(SOCK)
    subprocess.Popen([sys.executable,W+"/h.py","d",os.path.abspath(sys.argv[2])]+sys.argv[3:],start_new_session=True,stdout=open(W+'/h.log','w'),stderr=subprocess.STDOUT)
    while not os.path.exists(SOCK): time.sleep(0.05)
elif sys.argv[1]=='d': daemon(sys.argv[2],sys.argv[3:])
else:
    s=socket.socket(socket.AF_UNIX); s.connect(SOCK); s.sendall((' '.join(sys.argv[1:])+'\n').encode())
    print(s.makefile().read())
