#!/usr/bin/env bash
# Teste rápido da versão PC: sobe o EXP VITA numa pasta temporária e confere
# upload, listagem, download de volta, pastas, mover, apagar, a recusa de
# pedidos de fora da página e o download de um link enviado pela página.
#
#   make -f Makefile.host && tests/smoke.sh
set -euo pipefail

BIN=${BIN:-./build/expvita_host}
PORT=${PORT:-18080}
FILES_PORT=${FILES_PORT:-18081}
WORK=$(mktemp -d)
CONSOLE="$WORK/console"
ROOT="$CONSOLE/ux0"
WWW="$WORK/www"
mkdir -p "$ROOT/vpk" "$ROOT/data" "$WWW"

cleanup() {
    kill "${SERVER:-}" "${FILES:-}" 2>/dev/null || true
    rm -rf "$WORK"
}
trap cleanup EXIT

"$BIN" --serve --root "$CONSOLE" --port "$PORT" >"$WORK/vitadl.log" 2>&1 &
SERVER=$!
(cd "$WWW" && exec python3 -I -m http.server "$FILES_PORT" >/dev/null 2>&1) &
FILES=$!
sleep 1

B="http://127.0.0.1:$PORT"
C=(curl --noproxy '*' -sS -H "X-Requested-With: EXPVITA")
fail() { echo "FALHOU: $*"; cat "$WORK/vitadl.log"; exit 1; }
sum() { sha256sum "$1" | cut -d' ' -f1; }

head -c 3000000 /dev/urandom >"$WORK/teste.bin"

code=$(curl --noproxy '*' -s -o "$WORK/page.html" -w '%{http_code}' "$B/")
[ "$code" = 200 ] || fail "página respondeu $code"
grep -q '<title>EXP VITA</title>' "$WORK/page.html" || fail "título da página"
echo "ok  página"

"${C[@]}" -X PUT --data-binary @"$WORK/teste.bin" "$B/api/file?path=/vpk/teste.bin" >/dev/null
[ "$(sum "$WORK/teste.bin")" = "$(sum "$ROOT/vpk/teste.bin")" ] || fail "upload"
echo "ok  upload"

"${C[@]}" "$B/api/list?path=/vpk" | grep -q '"teste.bin"' || fail "listagem"
echo "ok  listagem"

"${C[@]}" -o "$WORK/volta.bin" "$B/api/file?path=/vpk/teste.bin"
[ "$(sum "$WORK/teste.bin")" = "$(sum "$WORK/volta.bin")" ] || fail "download de volta"
echo "ok  download de volta"

"${C[@]}" -X POST -d "path=/data/Nova" "$B/api/folder" >/dev/null
[ -d "$ROOT/data/Nova" ] || fail "criar pasta"
"${C[@]}" -X POST -d "from=/vpk/teste.bin&to=/data/Nova/teste.bin" "$B/api/move" >/dev/null
[ -f "$ROOT/data/Nova/teste.bin" ] || fail "mover"
"${C[@]}" -X POST -d "path=/data/Nova/teste.bin" "$B/api/delete" >/dev/null
[ ! -e "$ROOT/data/Nova/teste.bin" ] || fail "apagar"
echo "ok  pasta, mover, apagar"

code=$(curl --noproxy '*' -s -o /dev/null -w '%{http_code}' -X PUT --data-binary x "$B/api/file?path=/vpk/x")
[ "$code" = 403 ] || fail "pedido sem o cabeçalho da página foi aceito ($code)"
code=$(curl --noproxy '*' -s -o /dev/null -w '%{http_code}' -H "Host: exemplo.com" "$B/api/list?path=/")
[ "$code" = 403 ] || fail "pedido por outro nome foi aceito ($code)"
echo "ok  recusa pedidos de fora da página"

head -c 2000000 /dev/urandom >"$WWW/homebrew.vpk"
# De outro site (sem o cabeçalho da página): tem de ser ignorado.
curl --noproxy '*' -s -X POST -d "links=http://127.0.0.1:$FILES_PORT/homebrew.vpk" "$B/send" >/dev/null || true
# Da página do VitaDL: tem de baixar.
"${C[@]}" -X POST -d "links=http://127.0.0.1:$FILES_PORT/homebrew.vpk" "$B/send" >/dev/null
for _ in $(seq 1 50); do
    [ -f "$ROOT/download/homebrew.vpk" ] && break
    sleep 0.2
done
[ -f "$ROOT/download/homebrew.vpk" ] || fail "link não foi baixado"
[ "$(sum "$WWW/homebrew.vpk")" = "$(sum "$ROOT/download/homebrew.vpk")" ] || fail "link baixado diferente"
sleep 1
[ "$(ls "$ROOT/download" | wc -l)" = 1 ] || fail "link de outro site também foi baixado"
echo "ok  link enviado pela página (e só por ela)"

echo "Todos os testes passaram."
