#!/bin/bash
# Simule couche.h : charge les poids en quatre fois, calcule les deux couches, puis refait la première pour vérifier que les poids
# sont restés dans le FPGA. Compare chaque sortie à la référence.
# usage : essai_couche.sh dossier   (après sim.sh, et donnees.py lancé dans ce dossier)
cd $1
# 25 : latence de la mémoire. Puis, pour chaque appel : paramètres, taille du résultat, fichier de sortie.
./gen/obj/Vlocod_top 25 pw0.bin 4 o pw1.bin 4 o pw2.bin 4 o pw3.bin 4 o px0.bin 32768 y0.bin px1.bin 8192 y1.bin px0.bin 32768 y0b.bin | grep -v pw[123]
# 0 erreur attendue sur les trois lignes.
/usr/bin/python3 -c "
import numpy as np
for a,b in(('y0.bin','ref0.bin'),('y1.bin','ref1.bin'),('y0b.bin','ref0.bin')):
    u,v=np.fromfile(a,'<i2'),np.fromfile(b,'<i2'); print(a,'erreurs',(u!=v).sum(),'sur',v.size)"
