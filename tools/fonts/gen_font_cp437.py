#!/usr/bin/env python3
"""Genere la police bitmap integree du noyau depuis les polices console Terminus.

Ecrit kernel/include/gfx/font_cp437.hpp et kernel/src/gfx/font_cp437{,_24,_32}.cpp
a partir de /usr/share/consolefonts/*-Terminus{16,24x12,32x16}.psf.gz (paquet
console-setup / console-terminus sous Debian et Ubuntu).

Usage : python3 tools/fonts/gen_font_cp437.py [racine-du-depot]

Voir docs/FONTS.md.
"""
import glob, os, sys, unicodedata
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from psf import load  # noqa: E402
ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
CTRL = [0x0000,0x263A,0x263B,0x2665,0x2666,0x2663,0x2660,0x2022,0x25D8,0x25CB,0x25D9,0x2642,0x2640,0x266A,0x266B,0x263C,
        0x25BA,0x25C4,0x2195,0x203C,0x00B6,0x00A7,0x25AC,0x21A8,0x2191,0x2193,0x2192,0x2190,0x221F,0x2194,0x25B2,0x25BC]
CP437 = CTRL + list(range(0x20,0x7F)) + [0x2302] + [ord(bytes([b]).decode('cp437')) for b in range(0x80,0x100)]
ALIAS = {0x25BA: 0x25B6, 0x25C4: 0x25C0}   # absents de Terminus : triangles pleins equivalents
SIZES = [('16',8,16),('24x12',12,24),('32x16',16,32)]
def collect(suffix):
    fams = sorted(glob.glob('/usr/share/consolefonts/*-Terminus%s.psf.gz'%suffix))
    fams.sort(key=lambda f: (0 if 'Uni3' in f else 1 if 'Uni2' in f else 2, f))
    m={}
    for f in fams:
        w,h,g,t=load(f)
        for i,cps in enumerate(t):
            for c in cps: m.setdefault(c,g[i])
    return m
maps=[collect(s) for s,_,_ in SIZES]
cps = sorted(set(maps[0]) & set(maps[1]) & set(maps[2]))
for a,b in ALIAS.items():
    for m in maps: m[a]=m[b]
    if a not in cps: cps.append(a)
blank=[bytes(h*((w+7)//8)) for _,w,h in SIZES]
def triple(c):
    if c==0: return tuple(blank)
    return tuple(m[c] for m in maps)
glyphs=[]; owner=[]; index={}; bykey={}
for pos,c in enumerate(CP437):
    t=triple(c); glyphs.append(t); owner.append([c]); index[c]=pos; bykey.setdefault(t,pos)
for c in sorted(cps):
    if c in index: continue
    t=triple(c)
    if t in bykey: index[c]=bykey[t]; owner[bykey[t]].append(c); continue
    bykey[t]=len(glyphs); index[c]=len(glyphs); glyphs.append(t); owner.append([c])
N=len(glyphs)
table=sorted((c,i) for c,i in index.items() if c!=0)
def show(c):
    if c==0x5C: return '\\ (antislash)'
    if c<0x20 or c==0x7f: return unicodedata.name(chr(c),'') or 'CTRL'
    cat=unicodedata.category(chr(c))
    if cat.startswith('M'): return '◌'+chr(c)
    if cat in ('Zs','Cf','Cc','Zl','Zp'): return unicodedata.name(chr(c),'?')
    return chr(c)
def comment(i):
    cs=owner[i]
    s='0x%02X U+%04X %s'%(i,cs[0],'NUL' if cs[0]==0 else show(cs[0]))
    if len(cs)>1: s+=' (+ '+' '.join('U+%04X'%c for c in cs[1:])+')'
    return s
HDR='''// Généré depuis Terminus (polices console *-Terminus{16,24x12,32x16}), licence SIL OFL 1.1.
// Ne pas modifier à la main : voir docs/FONTS.md (régénération).
'''
out=[]
out.append(HDR+'''#pragma once

/**
 * @file font_cp437.hpp
 * @brief Police bitmap intégrée du système (Terminus), en trois tailles.
 *
 * Les %d glyphes sont communs aux trois tableaux : l'indice d'un caractère est le
 * même en 8x16, 12x24 et 16x32. Les 256 premiers suivent l'ordre CP437 (la
 * console et les anciens appelants indexent encore par octet CP437) ; les
 * suivants couvrent le reste d'Unicode disponible dans Terminus (latin étendu,
 * grec, cyrillique, hébreu, vietnamien, dessin de boîtes, symboles), triés par
 * premier point de code.
 *
 * `UNICODE_TO_GLYPH` associe chaque point de code (%d entrées, triées) à son
 * indice ; plusieurs caractères identiques à l'œil (A latin, А cyrillique, Α
 * grec) partagent le même glyphe.
 *
 * Format des lignes : 8x16 sur un octet (bit 7 = pixel de gauche) ; 12x24 et
 * 16x32 sur un mot de 16 bits (bit 15 = pixel de gauche).
 */

#include <cstdint>

namespace aura::kernel::gfx {

	inline constexpr std::uint32_t FONT_WIDTH  = 8;
	inline constexpr std::uint32_t FONT_HEIGHT = 16;
	inline constexpr std::uint32_t FONT_24_WIDTH  = 12;
	inline constexpr std::uint32_t FONT_24_HEIGHT = 24;
	inline constexpr std::uint32_t FONT_32_WIDTH  = 16;
	inline constexpr std::uint32_t FONT_32_HEIGHT = 32;
	/// Nombre de glyphes, identique pour les trois tailles.
	inline constexpr std::uint32_t FONT_GLYPHS = %d;

	/// Glyphe de remplacement pour un caractère absent.
	inline constexpr std::uint16_t GLYPH_REPLACEMENT = '?';
	/// Valeur renvoyée par FindGlyph pour un caractère absent.
	inline constexpr std::uint16_t GLYPH_MISSING = 0xFFFF;

	/// Octets d'un glyphe 8x16, ligne par ligne.
	extern const std::uint8_t FONT_DATA[FONT_GLYPHS][FONT_HEIGHT];
	/// Lignes d'un glyphe 12x24 (bits 15..4 utilisés).
	extern const std::uint16_t FONT_DATA_24[FONT_GLYPHS][FONT_24_HEIGHT];
	/// Lignes d'un glyphe 16x32.
	extern const std::uint16_t FONT_DATA_32[FONT_GLYPHS][FONT_32_HEIGHT];

	struct UnicodeGlyph {
		char32_t      codepoint;
		std::uint16_t glyph;
	};

	inline constexpr std::uint32_t UNICODE_GLYPH_COUNT = %d;
	/// Table triée par point de code : recherche dichotomique.
	extern const UnicodeGlyph UNICODE_TO_GLYPH[UNICODE_GLYPH_COUNT];

	/// Indice du glyphe de `codepoint`, ou GLYPH_MISSING s'il est absent.
	[[nodiscard]] std::uint16_t FindGlyph(char32_t codepoint);

	/// Indice du glyphe de `codepoint`, ou GLYPH_REPLACEMENT s'il est absent.
	[[nodiscard]] inline std::uint16_t GlyphIndex(char32_t codepoint) {
		const std::uint16_t glyph = FindGlyph(codepoint);
		return glyph == GLYPH_MISSING ? GLYPH_REPLACEMENT : glyph;
	}

	/// Point de code suivant d'une chaîne UTF-8 terminée par un nul. Une
	/// séquence invalide ou tronquée donne U+FFFD et avance d'un octet au
	/// moins, sans jamais lire au-delà du terminateur.
	[[nodiscard]] inline char32_t DecodeUtf8(const char*& text) {
		const auto lead = static_cast<std::uint8_t>(*text++);
		if (lead < 0x80) {
			return lead;
		}
		std::uint32_t length = 0;
		char32_t codepoint = 0;
		if ((lead & 0xE0) == 0xC0) {
			length = 1;
			codepoint = lead & 0x1Fu;
		} else if ((lead & 0xF0) == 0xE0) {
			length = 2;
			codepoint = lead & 0x0Fu;
		} else if ((lead & 0xF8) == 0xF0) {
			length = 3;
			codepoint = lead & 0x07u;
		} else {
			return 0xFFFD;
		}
		for (std::uint32_t part = 0; part < length; ++part) {
			const auto next = static_cast<std::uint8_t>(*text);
			if ((next & 0xC0) != 0x80) {
				return 0xFFFD;
			}
			codepoint = (codepoint << 6) | (next & 0x3Fu);
			++text;
		}
		return codepoint;
	}
}
''' % (N,len(table),N,len(table)))
open(ROOT+'/kernel/include/gfx/font_cp437.hpp','w').write(out[0])

def body(name, typ, k, fmt, rows):
    s=[HDR+'#include "gfx/font_cp437.hpp"\n\nnamespace aura::kernel::gfx {\n\n']
    s.append('\tconst %s %s[FONT_GLYPHS][%s] = {\n'%(typ,name,rows))
    for i,t in enumerate(glyphs):
        b=t[k]
        if k==0: vals=['0x%02x'%x for x in b]
        else: vals=['0x%04x'%((b[2*j]<<8)|b[2*j+1]) for j in range(len(b)//2)]
        s.append('\t\t{'+', '.join(vals)+'}, // '+comment(i)+'\n')
    s.append('\t};\n')
    return s
s=body('FONT_DATA','std::uint8_t',0,None,'FONT_HEIGHT')
s.append('\n\tconst UnicodeGlyph UNICODE_TO_GLYPH[UNICODE_GLYPH_COUNT] = {\n')
for c,i in table:
    s.append('\t\t{0x%04X, %d}, // %s\n'%(c,i,show(c)))
s.append('''\t};

	std::uint16_t FindGlyph(char32_t codepoint) {
		// L'ASCII imprimable est à sa place CP437 : pas de recherche.
		if (codepoint >= 0x20 && codepoint < 0x7F) {
			return static_cast<std::uint16_t>(codepoint);
		}
		std::uint32_t low = 0;
		std::uint32_t high = UNICODE_GLYPH_COUNT;
		while (low < high) {
			const std::uint32_t middle = low + (high - low) / 2;
			const char32_t found = UNICODE_TO_GLYPH[middle].codepoint;
			if (found == codepoint) {
				return UNICODE_TO_GLYPH[middle].glyph;
			}
			if (found < codepoint) {
				low = middle + 1;
			} else {
				high = middle;
			}
		}
		return GLYPH_MISSING;
	}
}
''')
open(ROOT+'/kernel/src/gfx/font_cp437.cpp','w').write(''.join(s))
s=body('FONT_DATA_24','std::uint16_t',1,None,'FONT_24_HEIGHT'); s.append('}\n')
open(ROOT+'/kernel/src/gfx/font_cp437_24.cpp','w').write(''.join(s))
s=body('FONT_DATA_32','std::uint16_t',2,None,'FONT_32_HEIGHT'); s.append('}\n')
open(ROOT+'/kernel/src/gfx/font_cp437_32.cpp','w').write(''.join(s))
print('glyphs',N,'table',len(table))
