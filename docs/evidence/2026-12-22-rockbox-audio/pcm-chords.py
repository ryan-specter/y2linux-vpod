import sys, numpy as np
g=np.frombuffer(open(sys.argv[1],'rb').read(),dtype='<i2').reshape(-1,2).astype(np.float64)
r=np.frombuffer(open(sys.argv[2],'rb').read(),dtype='<i2').reshape(-1,2).astype(np.float64)
base=223-259; B=1024; P=88200
R=np.concatenate([r[:P,0], r[:B,0]])   # one period plus wrap
E=np.sqrt(np.convolve(R*R,np.ones(B),'valid'))
seq=[]
for k in range(1, (len(g)-base)//B):
    s=base+k*B; x=g[s:s+B,0]
    if np.dot(x,x)<1: seq.append(('-',0,0)); continue
    c=np.correlate(R,x,'valid')/(E*np.sqrt(np.dot(x,x))+1e-9); j=int(np.argmax(c))
    seq.append((j*4//P, j, c[j]))
line=[]
for k,(q,j,cc) in enumerate(seq):
    exp=((k+1)*B)%P*4//P
    line.append(('%d'%q if cc>0.995 else 'x') + ('' if q==exp or cc<=0.995 else '!'))
for i in range(0,len(line),43): print('%6.2fs '%((i+1)*B/44100)+' '.join(line[i:i+43]))
