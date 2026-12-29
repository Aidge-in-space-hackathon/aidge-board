"""Bloc réel de la conv 2 de ft98 : 16 canaux d'entrée, 16 de sortie, INT8 symétrique ; écrit donnees.h.
usage : prep.py models/ft98_encodeur.onnx pret_a_tester/flottant_ft98/tuiles.bin"""
import sys, numpy as np, onnx, onnxruntime as ort
from onnx import numpy_helper, helper, TensorProto
f=sys.argv[1]; m=onnx.load(f); g=m.graph
ini={i.name:numpy_helper.to_array(i) for i in g.initializer}
convs=[n for n in g.node if n.op_type=='Conv' and ini[n.input[1]].shape[-1]==5]; c=convs[1]; w=ini[c.input[1]]
print([ (ini[n.input[1]].shape) for n in convs], [a for a in c.attribute if a.name in('pads','strides')])
g.output.append(helper.make_tensor_value_info(c.input[0],TensorProto.FLOAT,None))
s=ort.InferenceSession(m.SerializeToString()); t=np.fromfile(sys.argv[2],np.float32).reshape(-1,3,64,64)
a=s.run([c.input[0]],{'image':t[3:4]})[0][0]; print('entree conv2',a.shape)
W=w[:16,:16]; sw=np.abs(w).max()/127; qa=np.clip(np.round(a[:16]/(np.abs(a).max()/127)),-127,127).astype(np.int8); qw=np.clip(np.round(W/sw),-127,127).astype(np.int8)
x=np.zeros((16,36,36),np.int8); x[:,2:34,2:34]=qa
ref=np.zeros((16,16,16),np.int64)
for oy in range(16):
  for ox in range(16): ref[:,oy,ox]=np.einsum('oikl,ikl->o',qw.astype(int),x[:,2*oy:2*oy+5,2*ox:2*ox+5].astype(int))
print('max |sortie|',abs(ref).max())
h=lambda n,t,v:f"static const {t} {n}[{v.size}] = {{{','.join(map(str,v.ravel()))}}};\n"
# entrée rangée (y, x, canal), poids (sortie, ky, kx, canal d'entrée)
open('donnees.h','w').write(h('ENTREE','signed char',x.transpose(1,2,0))+h('POIDS','signed char',qw.transpose(0,2,3,1))+h('ATTENDU','int',ref.transpose(1,2,0)))
np.concatenate([x.transpose(1,2,0).ravel().view(np.uint8),qw.transpose(0,2,3,1).ravel().view(np.uint8)]).tofile('p.bin'); ref.transpose(1,2,0).astype('<i4').tofile('ref.bin')
