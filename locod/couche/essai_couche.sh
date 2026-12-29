#!/bin/bash
# essai_couche.sh dossier : charge les poids puis calcule les deux couches, compare à la référence
cd $1; ./gen/obj/Vlocod_top 25 pw0.bin 4 o pw1.bin 4 o pw2.bin 4 o pw3.bin 4 o px0.bin 32768 y0.bin px1.bin 8192 y1.bin px0.bin 32768 y0b.bin | grep -v pw[123]
/usr/bin/python3 -c "
import numpy as np
for a,b in(('y0.bin','ref0.bin'),('y1.bin','ref1.bin'),('y0b.bin','ref0.bin')):
    u,v=np.fromfile(a,'<i2'),np.fromfile(b,'<i2'); print(a,'erreurs',(u!=v).sum(),'sur',v.size)"
