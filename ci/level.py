import sys,subprocess,numpy as np,imageio_ffmpeg
def ld(f,spdif):
    if spdif:
        b=subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(),'-v','error','-f','spdif','-i',f,'-ac','6','-f','f32le','-'],capture_output=True).stdout
        return np.frombuffer(b[:len(b)//24*24],'<f4').reshape(-1,6)
    b=open(f,'rb').read(); return np.frombuffer(b[:len(b)//24*24],'<f4').reshape(-1,6)
a=ld(sys.argv[1],sys.argv[3]=='1'); b=ld(sys.argv[2],sys.argv[3]=='1'); r=48000
def lev(x,c,t0,t1):
    x=x[int(t0*r):int(t1*r),c]; X=abs(np.fft.rfft(x))**2; f=np.fft.rfftfreq(len(x),1/r); return 10*np.log10(X[(f>700)&(f<4000)].sum()+1e-9)
print('seconds',len(a)/r,len(b)/r)
for t0,t1 in ((0.5,3),(7,15)): print('%g-%g s:'%(t0,t1),'  '.join('%s %+.1f dB'%(n,lev(b,c,t0,t1)-lev(a,c,t0,t1)) for n,c in (('FL',0),('FR',1),('C',2),('Ls',4),('Rs',5))))
