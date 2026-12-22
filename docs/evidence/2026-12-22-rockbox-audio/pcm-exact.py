import sys, numpy as np
g=np.frombuffer(open(sys.argv[1],'rb').read(),dtype='<i2').reshape(-1,2).astype(np.int64)
r=np.frombuffer(open(sys.argv[2],'rb').read(),dtype='<i2').reshape(-1,2).astype(np.int64)
nz=np.nonzero(np.abs(g).sum(1))[0]; st=nz[0]; en=nz[-1]+1
print('non-silent guest frames %d..%d = %.3f s; reference %.3f s'%(st,en,(en-st)/44100,len(r)/44100))
# find offset of guest start in ref (exact level ratio unknown: use correlation over 4096 frames)
seg=g[st:st+4096,0].astype(float)
best=max(range(0,1024),key=lambda d: np.dot(seg,r[d:d+4096,0])/np.sqrt(np.dot(r[d:d+4096,0],r[d:d+4096,0])+1))
x=g[st:en,0].astype(float); y=r[best:best+len(x),0].astype(float); n=min(len(x),len(y)); x=x[:n]; y=y[:n]
k=np.dot(x,y)/np.dot(y,y); res=x-k*y
print('ref offset %d, gain %.4f (%.1f dB), residual rms %.2f vs signal %.1f'%(best,k,20*np.log10(k),np.sqrt((res**2).mean()),np.sqrt((x**2).mean())))
B=4410; bad=[i for i in range(n//B) if np.sqrt((res[i*B:(i+1)*B]**2).mean())>3]
print('0.1 s windows with residual > 3 LSB:',len(bad),'of',n//B, bad[:10])
