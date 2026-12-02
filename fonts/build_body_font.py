# SPDX-License-Identifier: GPL-3.0-or-later
"""Build fonts/font_body_14.ttf: Liberation Sans with music-note glyphs from Bravura Text.

Both source fonts are SIL OFL 1.1. The five note glyphs replace the characters
\\ ] ^ _ ` (codes 92-96), which tempoeffect.cpp uses for note-value labels.
Requires: pip install fonttools. Run from the fonts/ directory:
    python build_body_font.py [scale]
Then generate font_body_14.h from the output with TTFont2Bitmap (14 pt).
"""
import sys
from pathlib import Path
HERE=Path(__file__).resolve().parent
from fontTools.ttLib import TTFont
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.boundsPen import BoundsPen

SRC=str(HERE/'Liberation Sans'/'LiberationSans-Regular.ttf')
BRA=str(HERE/'Bravura'/'BravuraText.otf')
OUT=str(HERE/'font_body.ttf')
SCALE=float(sys.argv[1]) if len(sys.argv)>1 else 1.15   # relative to a straight em-to-em mapping
BOTTOM_PX=-3.0          # old header: note bottom sits 3 px below the baseline
DOT_BOOST=2.2
PX=2048/23.7            # font units per pixel at the generator's 14pt size

lib=TTFont(SRC); bra=TTFont(BRA)
upm=lib['head'].unitsPerEm
k=upm/bra['head'].unitsPerEm*SCALE
bgs=bra.getGlyphSet(); bcmap=bra.getBestCmap()
glyf=lib['glyf']; hmtx=lib['hmtx']; lcmap=lib.getBestCmap()

def bounds(name):
    bp=BoundsPen(bgs); bgs[name].draw(bp); return bp.bounds

# note head bottom in Bravura units (use quarter note head): common baseline reference
ref=bounds(bcmap[0xE1D5]); head_bottom=ref[1]
shift_y=BOTTOM_PX*PX - head_bottom*k

slots={ '\\':(0xE1D3,1.0), ']':(0xE1D5,1.0), '^':(0xE1D7,1.0), '_':(0xE1D9,1.0), '`':(0xE1E7,DOT_BOOST) }
SB=0.55*PX   # side bearing each side, font units
for ch,(cp,boost) in slots.items():
    gname=lcmap[ord(ch)]; src=bcmap[cp]
    b=bounds(src)
    s=k*boost
    if boost!=1.0:
        # scale about the dot centre, then place that centre where the unboosted dot centre would be
        cx=(b[0]+b[2])/2; cy=(b[1]+b[3])/2
        tx=cx*k+0 - cx*s ; ty=cy*k+shift_y - cy*s
        t=(s,0,0,s,tx,ty)
        minx=b[0]*s+tx; maxx=b[2]*s+tx
    else:
        t=(s,0,0,s,0,shift_y)
        minx=b[0]*s; maxx=b[2]*s
    # move so left edge sits at SB
    dx=SB-minx
    t=(t[0],0,0,t[3],t[4]+dx,t[5])
    pen=TTGlyphPen(None)
    bgs[src].draw(Cu2QuPen(TransformPen(pen,t),max_err=1.0,reverse_direction=True))
    g=pen.glyph(); glyf[gname]=g
    adv=int(round(maxx-minx+2*SB))
    g.recalcBounds(glyf)
    hmtx[gname]=(adv,g.xMin)
# rename: new family, original licence notices retained
fam='DaisyFX Body'
for rec in lib['name'].names:
    if rec.nameID in (1,16): rec.string=fam
    elif rec.nameID in (4,): rec.string=fam+' Regular'
    elif rec.nameID==6: rec.string='DaisyFXBody-Regular'
    elif rec.nameID==3: rec.string='DaisyFXBody-Regular;modified'
    elif rec.nameID in (17,2): rec.string='Regular'
lib['name'].setName('Derived from Liberation Sans (SIL OFL 1.1) with note glyphs from Bravura Text (Copyright 2021 Steinberg Media Technologies GmbH, SIL OFL 1.1).',7,3,1,0x409)
for tbl in ('hdmx','LTSH','VDMX','cvt ','fpgm','prep'):
    if tbl in lib: del lib[tbl]
lib['maxp'].maxSizeOfInstructions=0
lib.save(OUT)
print('saved',OUT,'k=',k,'shift_y_px',shift_y/PX)
