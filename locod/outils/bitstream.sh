#!/bin/bash
# Convertit le résultat du placement (top.fasm) en bitstream : fpga.bit, et fpga.bin pour Linux.
# usage : FPGA=dossier_des_outils bitstream.sh application
set -e  # arrêt à la première erreur
F=${FPGA:?dossier des outils, voir README}
cd $1
DB=$F/ox/opt/nextpnr-xilinx/external/prjxray-db/zynq7  # base de données de la puce
# Texte FASM vers trames de configuration, puis trames vers fichier .bit.
PYTHONPATH=$F/ox/opt/prjxray:$F/ox/lib/python3.8/site-packages python3 $F/ox/opt/prjxray/utils/fasm2frames.py --db-root $DB --part xc7z020clg400-1 top.fasm >top.frames
$F/xc7frames2bit.sh --part_file $DB/xc7z020clg400-1/part.yaml --part_name xc7z020clg400-1 --frm_file top.frames --output_file fpga.bit
# fpga_manager attend le .bit sans son en-tête et avec les octets inversés dans chaque mot de 32 bits.
python3 - <<'P'
# AA995566 : mot de synchronisation ; on garde aussi les mots de remplissage qui le précèdent
d=open('fpga.bit','rb').read(); i=d.index(b'\xaa\x99\x55\x66'); j=i
while d[j-4:j]!=b'' and j>=4 and (d[j-4:j]==b'\xff\xff\xff\xff' or d[j-4:j] in(b'\x00\x00\x00\xbb',b'\x11\x22\x00\x44')): j-=4
# inverse les octets de chaque mot de 4 octets
b=d[j:]; b+=b'\0'*(-len(b)%4); o=bytearray(len(b)); o[0::4],o[1::4],o[2::4],o[3::4]=b[3::4],b[2::4],b[1::4],b[0::4]; open('fpga.bin','wb').write(o)
# affiche l'identifiant de la puce visée, écrit dans le bitstream
k=d.index(b'\x30\x01\x80\x01'); print('taille',len(o),'IDCODE',d[k+4:k+8].hex())
P
