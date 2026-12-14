# Gera jogos de PSP/PS1 de mentira para os testes (só a estrutura, sem jogo):
#   psp_test.iso  ISO9660 com PSP_GAME/PARAM.SFO e PSP_GAME/ICON0.PNG
#   psp_test.cso  o mesmo ISO em CSO (CISO v1, setores de 2048 em deflate cru)
#   ps1_test.pbp  EBOOT.PBP com PARAM.SFO de PS1 (CATEGORY "ME") e ícone
# Precisa de pycdlib (pip install pycdlib). Uso: python3 make_psp.py <pasta>
import io, struct, sys, zlib
import pycdlib

def sfo(entries):
    keys = b''; data = b''; index = b''
    for k, v in entries:
        raw = v.encode() + b'\0'
        size = (len(raw) + 3) & ~3
        index += struct.pack('<HHIII', len(keys), 0x0204, len(raw), size, len(data))
        keys += k.encode() + b'\0'
        data += raw.ljust(size, b'\0')
    keys = keys.ljust((len(keys) + 3) & ~3, b'\0')
    head = 20 + len(index)
    return b'\0PSF' + struct.pack('<IIII', 0x101, head, head + len(keys), len(entries)) + index + keys + data

idat = zlib.compress(b'\0\xff\0\0\xff')
PNG = (b'\x89PNG\r\n\x1a\n'
       + struct.pack('>I', 13) + b'IHDR' + struct.pack('>IIBBBBB', 1, 1, 8, 6, 0, 0, 0)
       + struct.pack('>I', zlib.crc32(b'IHDR' + struct.pack('>IIBBBBB', 1, 1, 8, 6, 0, 0, 0)))
       + struct.pack('>I', len(idat)) + b'IDAT' + idat + struct.pack('>I', zlib.crc32(b'IDAT' + idat))
       + struct.pack('>I', 0) + b'IEND' + struct.pack('>I', zlib.crc32(b'IEND')))

out = sys.argv[1]
param = sfo([('CATEGORY', 'UG'), ('DISC_ID', 'ULUS-10041'), ('TITLE', 'Jogo de Teste PSP')])
iso = pycdlib.PyCdlib()
iso.new(interchange_level=3)
iso.add_directory('/PSP_GAME')
iso.add_fp(io.BytesIO(param), len(param), '/PSP_GAME/PARAM.SFO;1')
iso.add_fp(io.BytesIO(PNG), len(PNG), '/PSP_GAME/ICON0.PNG;1')
buf = io.BytesIO(); iso.write_fp(buf); iso.close()
image = buf.getvalue()
open(out + '/psp_test.iso', 'wb').write(image)

# CSO: cabeçalho de 24 bytes, índice de (blocos + 1) posições, blocos em deflate cru.
blocks = len(image) // 2048
header = b'CISO' + struct.pack('<IQIBB2x', 24, len(image), 2048, 1, 0)
body = b''; index = []
start = 24 + (blocks + 1) * 4
for i in range(blocks):
    sector = image[i * 2048:(i + 1) * 2048]
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    packed = c.compress(sector) + c.flush()
    if len(packed) >= 2048:
        index.append((start + len(body)) | 0x80000000); body += sector
    else:
        index.append(start + len(body)); body += packed
index.append(start + len(body))
open(out + '/psp_test.cso', 'wb').write(header + b''.join(struct.pack('<I', x) for x in index) + body)

# EBOOT.PBP de PS1: cabeçalho com 8 posições; PARAM.SFO, ICON0, e o resto vazio.
p1 = sfo([('CATEGORY', 'ME'), ('DISC_ID', 'SCUS94163'), ('TITLE', 'Jogo de Teste PS1')])
at0 = 40; at1 = at0 + len(p1); at2 = at1 + len(PNG)
open(out + '/ps1_test.pbp', 'wb').write(b'\0PBP' + struct.pack('<I', 0x10000) +
    struct.pack('<8I', at0, at1, at2, at2, at2, at2, at2, at2) + p1 + PNG)
print('ok', len(image), 'bytes de ISO')

# Um 7z com o ISO dentro de uma pasta e um texto, dividido em duas partes
# (psp_split.7z.001 e .002), como ISOs grandes costumam vir. Precisa de py7zr.
import py7zr
with py7zr.SevenZipFile(out + '/psp_split.7z', 'w') as z:
    z.writestr(image, 'Pasta do Jogo/psp_test.iso')
    z.writestr(b'leia-me', 'Pasta do Jogo/leia.txt')
whole = open(out + '/psp_split.7z', 'rb').read()
import os
os.remove(out + '/psp_split.7z')
half = len(whole) // 2
open(out + '/psp_split.7z.001', 'wb').write(whole[:half])
open(out + '/psp_split.7z.002', 'wb').write(whole[half:])
print('7z dividido:', len(whole), 'bytes')
