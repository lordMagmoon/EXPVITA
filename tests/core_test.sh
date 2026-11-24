#!/usr/bin/env bash
# Compila e roda tests/core_test.cpp com VPKs de teste gerados na hora.
set -euo pipefail
cd "$(dirname "$0")/.."
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
python3 -I tests/fixtures/make_vpk.py "$WORK/port.vpk" PORT00001 "Port de Teste" gtasa >/dev/null
python3 -I tests/fixtures/make_vpk.py "$WORK/full.vpk" FULL00001 "Acesso Total" nada 2F00000000000001 >/dev/null
mkdir -p build
${CXX:-c++} -std=c++17 -O1 -g -Wall -Wextra -Isource/core -Isource/net -Isource/app -Isource/platform \
  tests/core_test.cpp source/core/*.cpp source/app/vpk.cpp source/app/organize.cpp \
  source/platform/platform_host.cpp -o build/core_test -larchive -lzstd -lz -lpthread
./build/core_test "$WORK/console" "$WORK/port.vpk" "$WORK/full.vpk"
