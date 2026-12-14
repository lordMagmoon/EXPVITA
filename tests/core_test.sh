#!/usr/bin/env bash
# Compila e roda tests/core_test.cpp com VPKs de teste gerados na hora.
set -euo pipefail
cd "$(dirname "$0")/.."
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
python3 -I tests/fixtures/make_vpk.py "$WORK/port.vpk" PORT00001 "Port de Teste" gtasa >/dev/null
python3 -I tests/fixtures/make_vpk.py "$WORK/full.vpk" FULL00001 "Acesso Total" nada 2F00000000000001 >/dev/null
python3 -I - "$WORK/big_eboot.bin" <<'PY'
# SELF com um segmento compactado de 50 MB; "ux0:data/bigport/" atravessa a
# fronteira de 64 KB da leitura e "ux0:data/endport/" fica no fim.
import struct, sys, zlib
body = bytearray(50 * 1024 * 1024)
s1 = b"ux0:data/bigport/x.obb\0"; at = 65536 - 12
body[at:at + len(s1)] = s1
s2 = b"ux0:data/endport/y\0"; body[-len(s2) - 4:-4] = s2
seg = zlib.compress(bytes(body), 1)
head = bytearray(0x200); head[0:4] = b"SCE\0"
struct.pack_into("<Q", head, 0x40, 0x100); struct.pack_into("<Q", head, 0x58, 0x140)
struct.pack_into("<H", head, 0x100 + 0x2C, 1)
struct.pack_into("<QQQQ", head, 0x140, 0x200, len(seg), 2, 2)
open(sys.argv[1], "wb").write(bytes(head) + seg)
PY
mkdir -p build
${CXX:-c++} -std=c++17 -O1 -g -Wall -Wextra -Isource/core -Isource/net -Isource/app -Isource/platform \
  tests/core_test.cpp source/core/*.cpp source/app/vpk.cpp source/app/organize.cpp source/app/library.cpp source/app/autoboot.cpp source/app/catalog.cpp source/app/shellplugin.cpp source/app/psp.cpp source/app/store.cpp source/app/alive.cpp source/app/collections.cpp source/app/requirements.cpp source/app/saves.cpp source/app/tweaks.cpp source/app/devices.cpp source/app/update.cpp source/app/http.cpp source/net/tls.cpp source/net/ftp_server.cpp source/net/socket_wait.cpp \
  source/platform/platform_host.cpp -o build/core_test -larchive -lcurl -lssl -lcrypto -lzstd -lz -lpthread
./build/core_test "$WORK/console" "$WORK/port.vpk" "$WORK/full.vpk" "$WORK/big_eboot.bin"
