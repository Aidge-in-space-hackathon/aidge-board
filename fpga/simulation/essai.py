"""Essais du moteur : données aléatoires extrêmes, toutes les formes de couche de l'encodeur."""
import numpy as np, subprocess, sys
r=np.random.default_rng(int(sys.argv[3]) if len(sys.argv)>3 else 1); B=0x10000000; mem=np.zeros(6<<20,np.uint8); pos=0; cmds=[]; att=[]
def place(b):
    global pos; b=np.frombuffer(np.ascontiguousarray(b).tobytes(),np.uint8); a=pos; mem[a:a+len(b)]=b; pos+=(len(b)+4095)&~4095; return a
def poids(W):                                    # W : sorties, lignes, 16 entrées -> octets rangés par ligne de 256
    w0,w1=W[0::2],W[1::2]; wm=(w1.astype(int)-(w0<0)).astype(np.int8); a=np.stack([w0,wm],-1).astype(np.int8)      # 8*np, lignes, 16, 2
    n=W.shape[0]//16; return a.reshape(n,8,-1,16,2).transpose(0,2,1,3,4)                                            # passe, ligne, paire, c, 2
def cmd(op,src=0,dst=0,raf=0,wb=0,tw=0,th=0,ow=0,oh=0,g=0,k=1,pas=1,bord=0,vide=0,gm=0,np_=0,dpos=0):
    cmds.append([B+src,B+dst,0,0,op,raf,wb,tw|th<<8|ow<<16|oh<<24,g|k<<8|pas<<12|bord<<14|(vide&255)<<16|gm<<24,np_|dpos<<16,(tw*g)|(pas*tw*g)<<16])
def couche(nom,tw,th,g,k,pas,npa,wb=0,gm=0,vide=0,ext=False):
    global pos
    no=16*npa; W=r.integers(-127,128,(no,k*k*g,16)); X=r.integers(0 if gm else -127,128,(th,tw,g,16))
    if ext: W[:]=127*np.sign(W+.5); X[:]=127 if gm else -127*np.sign(X+.5)
    if gm: W[:,gm:]=W[:,:gm]
    a=place(poids(W)); assert poids(W).size%128==0; cmd(1,a,raf=poids(W).size//128,wb=wb)
    x=place(X.astype(np.int8)); ow,oh=tw//pas,th//pas; y=pos; pos+=ow*oh*no*4; pos=(pos+4095)&~4095
    p=2 if k==5 else 0; cmd(6,x,y,X.size//128,wb,tw,th,ow,oh,g,k,pas,p,vide,gm,npa,no*4)
    Z=np.full((th+2*p,tw+2*p,g,16),vide,np.int64); Z[p:p+th,p:p+tw]=X; ref=np.zeros((oh,ow,no),np.int64); Wk=W.reshape(no,k,k,g,16)
    for i in range(oh):
        for j in range(ow):
            v=Z[pas*i:pas*i+k,pas*j:pas*j+k]; ref[i,j]=np.einsum('okqgc,kqgc->o',Wk[:,:,:,:gm],v[:,:,:gm])*128+np.einsum('okqgc,kqgc->o',Wk[:,:,:,gm:],v[:,:,gm:]) if gm else np.einsum('okqgc,kqgc->o',Wk,v)
    att.append((nom,y,ref))
couche('conv1 (1x1, g5)',32,8,5,1,1,8,wb=900); couche('gdn1',32,4,16,1,1,8,wb=800,gm=8); couche('conv2',16,16,8,5,2,4); couche('conv5x5 vide -128',8,8,1,5,2,2,vide=-128); couche('conv4',8,8,8,5,2,4,ext=True); couche('gdn3',8,8,16,1,1,8,gm=8,ext=True)
mem.tofile('mem.bin'); np.array(cmds,'<u4').tofile('cmds.bin')
print(subprocess.run(['./obj/Vmoteur_top','mem.bin','cmds.bin','sortie.bin',sys.argv[1],sys.argv[2]],capture_output=True,text=True).stdout)
m=np.fromfile('sortie.bin',np.uint8); ok=True
for n,y,ref in att: z=np.frombuffer(m[y:y+ref.size*4].tobytes(),'<i4').reshape(ref.shape); e=int((z!=ref).sum()); ok&=e==0; print(n,'erreurs',e,'sur',ref.size)
print('TOUT EXACT' if ok else 'ERREURS')
