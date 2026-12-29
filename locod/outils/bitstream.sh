#!/bin/bash
# usage : bitstream.sh app -> app/fpga.bit et app/fpga.bin (mots inversés, format attendu par fpga_manager)
set -e; F=${FPGA:?dossier des outils, voir README}; cd $1; DB=$F/ox/opt/nextpnr-xilinx/external/prjxray-db/zynq7
PYTHONPATH=$F/ox/opt/prjxray:$F/ox/lib/python3.8/site-packages python3 $F/ox/opt/prjxray/utils/fasm2frames.py --db-root $DB --part xc7z020clg400-1 top.fasm > top.frames
$F/xc7frames2bit.sh --part_file $DB/xc7z020clg400-1/part.yaml --part_name xc7z020clg400-1 --frm_file top.frames --output_file fpga.bit
python3 - <<'P'
d=open('fpga.bit','rb').read(); i=d.index(b'\xaa\x99\x55\x66'); j=i
while d[j-4:j]!=b'' and j>=4 and (d[j-4:j]==b'\xff\xff\xff\xff' or d[j-4:j] in(b'\x00\x00\x00\xbb',b'\x11\x22\x00\x44')): j-=4
b=d[j:]; b+=b'\0'*(-len(b)%4); o=bytearray(len(b)); o[0::4],o[1::4],o[2::4],o[3::4]=b[3::4],b[2::4],b[1::4],b[0::4]; open('fpga.bin','wb').write(o)
k=d.index(b'\x30\x01\x80\x01'); print('taille',len(o),'IDCODE',d[k+4:k+8].hex())
P
