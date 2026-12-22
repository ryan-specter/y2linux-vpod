import sys, numpy as np
g=np.frombuffer(open(sys.argv[1],'rb').read(),dtype='<i2').reshape(-1,2).astype(np.float64)
r=np.frombuffer(open(sys.argv[2],'rb').read(),dtype='<i2').reshape(-1,2).astype(np.float64)
B=4410; W=3000; out=[]
for i in range(0, len(g)//B - 1):
    x=g[i*B:(i+1)*B,0]
    if np.dot(x,x) < 1: out.append(None); continue
    lo=max(0,i*B-W); hi=min(len(r)-B, i*B+W)
    best=None
    for s0 in range(lo,hi):
        y=r[s0:s0+B,0]; k=np.dot(x,y)/(np.dot(y,y)+1e-9); e=np.sqrt(((x-k*y)**2).mean())
        if best is None or e<best[1]: best=(s0-i*B,e,k)
    out.append(best)
prev=None
for i,b in enumerate(out):
    if b is None: continue
    if prev is None or b[0]!=prev or b[1]>2: print('t %5.1fs lag %+5d resid %.2f gain %.4f'%(i*B/44100,b[0],b[1],b[2]))
    prev=b[0]
