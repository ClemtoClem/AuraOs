#!/usr/bin/env python3
"""Lecteur minimal de polices console PSF1 / PSF2 (eventuellement gzip).

load(path) -> (largeur, hauteur, glyphes, table) ou `glyphes` est la liste des
octets bruts de chaque glyphe et `table` la liste, par glyphe, des points de
code qu'il represente (None si la police n'a pas de table Unicode). Les
sequences combinees de la table sont ignorees.

Utilise par gen_font_cp437.py ; lance seul, affiche un resume de chaque police.
"""
import gzip, os, struct, sys
def load(path):
    d = gzip.open(path).read() if path.endswith('.gz') else open(path,'rb').read()
    if d[:2] == b'\x36\x04':
        mode, h = d[2], d[3]; n = 512 if mode & 1 else 256; w=8; bpg=h; off=4
        glyphs=[d[off+i*h:off+(i+1)*h] for i in range(n)]
        table = None
        if mode & 2:
            p = off+n*h; table=[]
            for i in range(n):
                cps=[]
                while True:
                    v=struct.unpack_from('<H',d,p)[0]; p+=2
                    if v==0xFFFF: break
                    if v==0xFFFE:
                        # sequences: skip until ffff
                        while struct.unpack_from('<H',d,p)[0]!=0xFFFF: p+=2
                        continue
                    cps.append(v)
                table.append(cps)
        return w,h,glyphs,table
    magic,ver,hs,flags,n,bpg,h,w = struct.unpack_from('<8I',d,0)
    assert magic==0x864ab572
    glyphs=[d[hs+i*bpg:hs+(i+1)*bpg] for i in range(n)]
    table=None
    if flags & 1:
        p=hs+n*bpg; table=[]
        for i in range(n):
            cps=[]; seq=False
            while True:
                b=d[p]
                if b==0xFF: p+=1; break
                if b==0xFE: seq=True; p+=1; continue
                # utf8 char
                l = 1 if b<0x80 else 2 if b<0xE0 else 3 if b<0xF0 else 4
                ch=d[p:p+l].decode('utf-8'); p+=l
                if not seq: cps.append(ord(ch))
            table.append(cps)
    return w,h,glyphs,table
if __name__=='__main__':
    for f in sys.argv[1:]:
        w,h,g,t=load(f); print(os.path.basename(f),w,h,len(g), sum(len(x) for x in t) if t else None)
