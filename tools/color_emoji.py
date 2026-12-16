#!/usr/bin/env python3
"""Make the colour emoji font libsnow draws on 10.6 (see docs/HOW-IT-WORKS.md, Emoji).

Noto Color Emoji is a CBDT font: PNG bitmaps and no outlines. 10.6's CoreText can load it but
draws nothing and measures every glyph as empty. This script splits it in two:

 * NotoColorEmoji.ttf: the colour font's cmap, GSUB (ZWJ sequences, skin tones, flags, keycaps),
   metrics and names, without CBDT/CBLC, plus TrueType outlines taken from the black-and-white
   Noto Emoji for the same character sequence (skin-tone and other variants without a glyph of
   their own get the base emoji's outline). CoreText uses it for fallback, metrics and shaping
   like any font; anything that draws it without libsnow (native menus, SNOW_COLOR_EMOJI=0)
   shows the black-and-white emoji.
 * NotoColorEmoji.bitmaps: the PNGs, indexed by glyph id, which libsnow's CTFontDrawGlyphs draws
   for this font instead of the outlines. Layout (little endian):
     "SNOWEMJ1"  u32 glyph count  u32 ppem  u32 units per em  u32 0
     per glyph:  u32 offset  u32 length  i16 bearing x  i16 bearing y  u16 width  u16 height
                 (pixels at ppem, y up from the baseline; length 0: no bitmap)
     PNG data
Pure Python (no fontTools), like the rest of the build.

usage: color_emoji.py <NotoColorEmoji.ttf (CBDT)> <NotoEmoji.ttf (black and white)> <out dir>"""
import os, struct, sys
from static_font import DROP as VARIATION_TABLES

def u16(b, o): return struct.unpack_from('>H', b, o)[0]
def i16(b, o): return struct.unpack_from('>h', b, o)[0]
def u32(b, o): return struct.unpack_from('>I', b, o)[0]

def tables(data):
    num = u16(data, 4)
    out = {}
    for i in range(num):
        tag, _, off, length = struct.unpack_from('>4sIII', data, 12 + 16 * i)
        out[tag] = data[off:off + length]
    return out

def checksum(data):
    data += b'\0' * (-len(data) % 4)
    return sum(struct.unpack('>%dI' % (len(data) // 4), data)) & 0xffffffff

def build_font(tabs):
    tags = sorted(tabs)
    n = len(tags); es = n.bit_length() - 1
    head = struct.pack('>IHHHH', 0x00010000, n, 16 * (1 << es), es, 16 * n - 16 * (1 << es))
    off = 12 + 16 * n
    dirs = b''; body = b''
    for t in tags:
        d = bytes(tabs[t])
        dirs += struct.pack('>4sIII', t, checksum(d), off + len(body), len(d))
        body += d + b'\0' * (-len(d) % 4)
    font = bytearray(head + dirs + body)
    h = font.index(b'head', 12)                           # directory entry of 'head'
    hoff = u32(font, h + 8)
    struct.pack_into('>I', font, hoff + 8, (0xB1B0AFBA - checksum(bytes(font))) & 0xffffffff)
    return bytes(font)

# ---- cmap: code point -> glyph (formats 4 and 12) ----
def cmap(data):
    best = {}
    for i in range(u16(data, 2)):
        pid, eid, off = struct.unpack_from('>HHI', data, 4 + 8 * i)
        fmt = u16(data, off)
        m = {}
        if fmt == 12:
            for k in range(u32(data, off + 12)):
                start, end, g = struct.unpack_from('>III', data, off + 16 + 12 * k)
                for cp in range(start, end + 1): m[cp] = g + cp - start
        elif fmt == 4:
            segx2 = u16(data, off + 6); seg = segx2 // 2
            ends = off + 14; starts = ends + segx2 + 2; deltas = starts + segx2; ros = deltas + segx2
            for k in range(seg):
                e, s, d, ro = u16(data, ends + 2*k), u16(data, starts + 2*k), i16(data, deltas + 2*k), u16(data, ros + 2*k)
                for cp in range(s, e + 1):
                    if cp == 0xffff: continue
                    if ro == 0: g = (cp + d) & 0xffff
                    else:
                        g = u16(data, ros + 2*k + ro + 2 * (cp - s))
                        if g: g = (g + d) & 0xffff
                    if g: m[cp] = g
        else:
            continue
        if len(m) > len(best): best = m
    return best

# ---- GSUB: ligatures (type 4) and single substitutions (type 1), through extensions (7) ----
def coverage(b, o):
    fmt = u16(b, o); out = []
    if fmt == 1: out = [u16(b, o + 4 + 2*i) for i in range(u16(b, o + 2))]
    elif fmt == 2:
        for i in range(u16(b, o + 2)):
            s, e, _ = struct.unpack_from('>HHH', b, o + 4 + 6*i); out += list(range(s, e + 1))
    return out

def gsub_rules(b):
    """-> (ligatures [(components, glyph)], singles [(from, to)])"""
    ligs, singles = [], []
    ll = u16(b, 8)
    for li in range(u16(b, ll)):
        lo = ll + u16(b, ll + 2 + 2*li)
        ltype = u16(b, lo)
        for si in range(u16(b, lo + 4)):
            so = lo + u16(b, lo + 6 + 2*si); t = ltype
            if t == 7: t = u16(b, so + 2); so += u32(b, so + 4)
            if t == 4:
                cov = coverage(b, so + u16(b, so + 2))
                for k, first in enumerate(cov):
                    lso = so + u16(b, so + 6 + 2*k)
                    for j in range(u16(b, lso)):
                        lg = lso + u16(b, lso + 2 + 2*j)
                        lig, cc = u16(b, lg), u16(b, lg + 2)
                        ligs.append(([first] + [u16(b, lg + 4 + 2*x) for x in range(cc - 1)], lig))
            elif t == 1:
                fmt = u16(b, so); cov = coverage(b, so + u16(b, so + 2))
                if fmt == 1:
                    d = i16(b, so + 4); singles += [(g, (g + d) & 0xffff) for g in cov]
                else:
                    singles += [(g, u16(b, so + 6 + 2*k)) for k, g in enumerate(cov)]
    return ligs, singles

def sequences(t):
    """glyph id -> tuple of code points it stands for"""
    seq = {}
    for cp, g in sorted(cmap(t[b'cmap']).items()): seq.setdefault(g, (cp,))
    ligs, singles = gsub_rules(t[b'GSUB'])
    changed = True
    while changed:
        changed = False
        for comps, lig in ligs:
            if lig not in seq and all(c in seq for c in comps):
                seq[lig] = sum((seq[c] for c in comps), ()); changed = True
        for a, z in singles:
            if z not in seq and a in seq: seq[z] = seq[a]; changed = True
    return seq

SKIN = set(range(0x1F3FB, 0x1F400))
def key(s): return tuple(c for c in s if c not in (0xFE0F, 0xFE0E))

# ---- glyf ----
def glyphs(t):
    numg = u16(t[b'maxp'], 4)
    long_loca = i16(t[b'head'], 50) == 1
    loca = t[b'loca']
    offs = [u32(loca, 4*i) if long_loca else 2 * u16(loca, 2*i) for i in range(numg + 1)]
    return [t[b'glyf'][offs[i]:offs[i+1]] for i in range(numg)]

def components(g):
    """component glyph ids of a composite glyph and the byte offsets of their indices"""
    out = []
    if len(g) < 10 or i16(g, 0) >= 0: return out
    o = 10
    while True:
        flags = u16(g, o); out.append((u16(g, o + 2), o + 2)); o += 4
        o += 4 if flags & 1 else 2
        o += 2 if flags & 8 else 4 if flags & 0x40 else 8 if flags & 0x80 else 0
        if not flags & 0x20: return out

def main(color_path, mono_path, out_dir):
    cdata = open(color_path, 'rb').read(); mdata = open(mono_path, 'rb').read()
    ct, mt = tables(cdata), tables(mdata)
    if b'CBDT' not in ct or b'CBLC' not in ct: sys.exit('%s: no CBDT/CBLC tables' % color_path)
    ncol = u16(ct[b'maxp'], 4)
    upem = u16(ct[b'head'], 18)
    if upem != u16(mt[b'head'], 18): sys.exit('units per em differ between the two fonts')

    # colour glyph -> black-and-white glyph for the same sequence
    cseq, mseq = sequences(ct), sequences(mt)
    mby = {}
    for g, s in mseq.items(): mby.setdefault(key(s), g)
    pick = {}; exact = fallback = 0
    for g in range(ncol):
        s = cseq.get(g)
        if not s: continue
        k = key(s)
        m = mby.get(k)
        if m is not None: exact += 1
        else:
            for k2 in (tuple(c for c in k if c not in SKIN),          # skin tone variant -> base
                       tuple(c for c in k if c not in SKIN)[:1]):     # ZWJ/tag sequence -> first emoji
                m = mby.get(k2)
                if m is not None: fallback += 1; break
        if m is not None: pick[g] = m

    # glyf: picked outlines; composites' components appended after the colour font's glyphs
    mglyphs = glyphs(mt)
    out = [b''] * ncol
    extra = {}                                             # mono glyph id -> new id
    def place(m):
        g = bytearray(mglyphs[m])
        for cid, pos in components(g):
            if cid not in extra:
                extra[cid] = ncol + len(extra); out.append(b'')
                out[extra[cid]] = place(cid)
            struct.pack_into('>H', g, pos, extra[cid])
        return bytes(g)
    for g, m in pick.items(): out[g] = place(m)
    numg = len(out)

    glyf = b''; loca = []
    for g in out:
        loca.append(len(glyf)); glyf += g + b'\0' * (-len(g) % 4)
    loca.append(len(glyf))
    bbox = [0x7fff, 0x7fff, -0x8000, -0x8000]
    for g in out:
        if len(g) >= 10:
            x0, y0, x1, y1 = struct.unpack_from('>hhhh', g, 2)
            bbox = [min(bbox[0], x0), min(bbox[1], y0), max(bbox[2], x1), max(bbox[3], y1)]

    # metrics: the colour font's advances; lsb = outline xMin
    hm = ct[b'hmtx']; nh = u16(ct[b'hhea'], 34)
    def adv(i): return u16(hm, 4 * min(i, nh - 1))
    hmtx = b''.join(struct.pack('>Hh', adv(i) if i < ncol else 0, i16(g, 2) if len(g) >= 10 else 0)
                    for i, g in enumerate(out))
    hhea = bytearray(ct[b'hhea'])
    struct.pack_into('>H', hhea, 34, numg)
    struct.pack_into('>Hhhh', hhea, 10, max(adv(i) for i in range(ncol)), bbox[0], 0, bbox[2])
    # static (no variation tables: 10.6's FontParser crashes copying such a font, see static_font.py)
    tabs = {k: v for k, v in ct.items() if k not in (b'CBDT', b'CBLC', b'vhea', b'vmtx', b'hmtx', b'hhea',
                                                     b'maxp', b'head', b'DSIG') and k not in VARIATION_TABLES}
    head = bytearray(ct[b'head'])
    struct.pack_into('>hhhh', head, 36, *bbox)
    struct.pack_into('>hh', head, 50, 1, 0)               # long loca, glyphDataFormat 0
    maxp = bytearray(mt[b'maxp'])                          # 1.0, maxima of the outline font
    struct.pack_into('>H', maxp, 4, numg)
    tabs.update({b'glyf': glyf, b'loca': struct.pack('>%dI' % len(loca), *loca), b'hmtx': hmtx,
                 b'hhea': bytes(hhea), b'head': bytes(head), b'maxp': bytes(maxp)})

    # bitmaps from CBLC/CBDT (first strike; index formats 1, 3, 4; image formats 17, 18)
    cblc, cbdt = ct[b'CBLC'], ct[b'CBDT']
    if u32(cblc, 4) < 1: sys.exit('no bitmap strike')
    bs = 8
    arr, nsub = u32(cblc, bs), u32(cblc, bs + 8)
    ppem = cblc[bs + 44]
    ent = {}
    for k in range(nsub):
        first, last, add = struct.unpack_from('>HHI', cblc, arr + 8 * k)
        so = arr + add
        ifmt, imgfmt, dataoff = struct.unpack_from('>HHI', cblc, so)
        if imgfmt not in (17, 18): sys.exit('bitmap image format %d not supported' % imgfmt)
        locs = []
        if ifmt in (1, 3):
            w = 4 if ifmt == 1 else 2
            offs = [(u32 if w == 4 else u16)(cblc, so + 8 + w*i) for i in range(last - first + 2)]
            locs = [(first + i, offs[i], offs[i+1]) for i in range(last - first + 1)]
        elif ifmt == 4:
            n = u32(cblc, so + 8)
            pairs = [struct.unpack_from('>HH', cblc, so + 12 + 4*i) for i in range(n + 1)]
            locs = [(pairs[i][0], pairs[i][1], pairs[i+1][1]) for i in range(n)]
        else: sys.exit('bitmap index format %d not supported' % ifmt)
        for g, a, z in locs:
            if z <= a: continue
            o = dataoff + a
            if imgfmt == 17:
                h, w, bx, by, _ = struct.unpack_from('>BBbbB', cbdt, o); o += 5
            else:
                h, w, bx, by = struct.unpack_from('>BBbb', cbdt, o); o += 8
            ln = u32(cbdt, o); png = cbdt[o + 4:o + 4 + ln]
            if png[:8] != b'\x89PNG\r\n\x1a\n': sys.exit('glyph %d: not a PNG' % g)
            ent[g] = (bx, by, w, h, png)
    # font bounding box: outlines and bitmaps (Skia's font metrics, clipping)
    for bx, by, w, h, _ in ent.values():
        sc = upem / ppem
        bbox = [min(bbox[0], int(bx * sc)), min(bbox[1], int((by - h) * sc) - 1),
                max(bbox[2], int((bx + w) * sc) + 1), max(bbox[3], int(by * sc) + 1)]
    struct.pack_into('>hhhh', head, 36, *bbox)
    tabs[b'head'] = bytes(head)
    font = build_font(tabs)

    idx = bytearray(b'SNOWEMJ1' + struct.pack('<IIII', ncol, ppem, upem, 0))
    data = bytearray(); base = len(idx) + 16 * ncol
    for g in range(ncol):
        if g in ent:
            bx, by, w, h, png = ent[g]
            idx += struct.pack('<IIhhHH', base + len(data), len(png), bx, by, w, h); data += png
        else:
            idx += struct.pack('<IIhhHH', 0, 0, 0, 0, 0, 0)

    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, 'NotoColorEmoji.ttf'), 'wb') as fh: fh.write(font)
    with open(os.path.join(out_dir, 'NotoColorEmoji.bitmaps'), 'wb') as fh: fh.write(bytes(idx + data))
    print('colour emoji: %d glyphs, %d bitmaps at %d ppem (%d bytes); black-and-white outlines: %d exact, '
          '%d from a base emoji, %d bitmaps without; font %d bytes' % (ncol, len(ent), ppem, len(idx) + len(data),
          exact, fallback, sum(1 for g in ent if g not in pick), len(font)))

if __name__ == '__main__':
    if len(sys.argv) != 4: sys.exit(__doc__)
    main(*sys.argv[1:])
