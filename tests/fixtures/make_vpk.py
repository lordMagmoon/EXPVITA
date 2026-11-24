# Gera um VPK de teste: sce_sys/param.sfo com TITLE_ID/TITLE/APP_VER e um
# eboot.bin no formato SELF, com um segmento compactado (zlib) que cita
# ux0:data/<pasta>/, como um port faz.
#   python3 make_vpk.py saida.vpk TITLEID "Titulo" pasta_de_dados [authid_hex]
import struct, sys, zlib, zipfile

out, title_id, title, data_folder = sys.argv[1:5]
authid = int(sys.argv[5], 16) if len(sys.argv) > 5 else 0x2F00000000000002

def sfo(entries):
    keys = b""; vals = b""; table = b""
    for name, value in entries:
        if isinstance(value, int):
            data = struct.pack("<I", value); fmt = 0x0404; size = 4; total = 4
        else:
            raw = value.encode() + b"\0"; total = (len(raw) + 3) // 4 * 4
            data = raw.ljust(total, b"\0"); fmt = 0x0204; size = len(raw)
        table += struct.pack("<HHIII", len(keys), fmt, size, total, len(vals))
        keys += name.encode() + b"\0"; vals += data
    keys = keys.ljust((len(keys) + 3) // 4 * 4, b"\0")
    keyofs = 20 + len(table); valofs = keyofs + len(keys)
    return b"\0PSF" + struct.pack("<IIII", 0x101, keyofs, valofs, len(entries)) + table + keys + vals

def self_file(text):
    segment = zlib.compress(b"\0" * 64 + text + b"\0" * 64)
    elf = bytearray(0x34); elf[0:4] = b"\x7fELF"; struct.pack_into("<H", elf, 0x2C, 1)
    header = bytearray(0x80)
    header[0:4] = b"SCE\0"
    elf_off = 0x100; info_off = 0x140; seg_off = 0x200
    struct.pack_into("<Q", header, 0x40, elf_off)
    struct.pack_into("<Q", header, 0x58, info_off)
    body = bytearray(seg_off)
    body[0:0x80] = header
    struct.pack_into("<Q", body, 0x80, authid)             # app info: authid
    body[elf_off:elf_off + len(elf)] = elf
    struct.pack_into("<QQQQ", body, info_off, seg_off, len(segment), 2, 2)
    return bytes(body) + segment

with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("sce_sys/param.sfo", sfo([("APP_VER", "01.00"), ("CATEGORY", "gd"),
                                         ("TITLE", title), ("TITLE_ID", title_id)]))
    z.writestr("eboot.bin", self_file(f"loading ux0:data/{data_folder}/main.obb and ux0:data/%s/x".encode()))
    z.writestr("sce_sys/icon0.png", b"png")
print(out)
