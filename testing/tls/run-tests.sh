#!/bin/sh
# Local end-to-end test for HTTPS support. Starts a TLS "radio" server and a
# CONNECT proxy on 127.0.0.1, then runs streamripper against them.
# Needs: python3, openssl.  Usage: testing/tls/run-tests.sh [path/to/streamripper]
SR=${1:-./streamripper}
for tool in python3 openssl; do
    command -v "$tool" >/dev/null 2>&1 || { echo "SKIP: $tool not found"; exit 77; }
done
DIR=$(cd "$(dirname "$0")" && pwd)
SR=$(cd "$(dirname "$SR")" && pwd)/$(basename "$SR")
WORK=$(mktemp -d)
PIDS=""
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null; done; rm -rf "$WORK"; }
trap cleanup EXIT

openssl req -x509 -newkey rsa:2048 -nodes -keyout "$WORK/key.pem" \
    -out "$WORK/cert.pem" -days 2 -subj "/CN=localhost" \
    -addext "subjectAltName=DNS:localhost,IP:::1" 2>/dev/null || exit 2
python3 "$DIR/server.py" "$WORK" >"$WORK/server.log" 2>&1 & PIDS="$PIDS $!"
python3 "$DIR/proxy.py" >"$WORK/proxy.log" 2>&1 & PIDS="$PIDS $!"
for i in 1 2 3 4 5 6 7 8 9 10; do
    python3 - <<'PY' && break
import socket, sys
for p in (8443, 8080, 8888):
    try: socket.create_connection(("127.0.0.1", p), 1).close()
    except OSError: sys.exit(1)
PY
    sleep 0.5
done

HAVE_IPV6=0
python3 -c "import socket; socket.socket(socket.AF_INET6).bind(('::1', 0))" 2>/dev/null && HAVE_IPV6=1
if [ $HAVE_IPV6 -eq 1 ]; then
    for i in 1 2 3 4 5 6 7 8 9 10; do
        python3 -c "import socket
for p in (8446, 8086): socket.create_connection(('::1', p), 1).close()" 2>/dev/null && break
        sleep 0.5
    done
fi

FAILED=0
rip() { # rip <value-for-SSL_CERT_FILE> <args...>
    cert=$1; shift
    rm -rf "$WORK/out"; mkdir -p "$WORK/out"
    SSL_CERT_FILE=$cert timeout 30 "$SR" "$@" -d "$WORK/out" -A -a s.mp3 -l 3 --quiet 2>&1
    return $?
}
# ok: the ripped audio must be exactly what the server sent (no leaked
# chunk headers or ICY metadata) and streamripper must exit cleanly
ok()   { name=$1; shift; out=$(rip "$WORK/cert.pem" "$@"); rc=$?
         if res=$(python3 "$DIR/check_audio.py" "$WORK/out/s.mp3" 2>&1) && [ $rc -lt 128 ]; then
             echo "PASS  $name"
         else echo "FAIL  $name ($res, exit status $rc)"; echo "$out" | tail -3; FAILED=1; fi; }
err()  { name=$1; want=$2; shift 2; out=$(rip "$WORK/cert.pem" "$@")
         if echo "$out" | grep -q "$want"; then echo "PASS  $name"
         else echo "FAIL  $name (expected: $want)"; echo "$out" | tail -3; FAILED=1; fi; }

ok  "https, trusted certificate"        https://localhost:8443/stream
ok  "plain http (regression)"           http://localhost:8080/stream
ok  "http -> https redirect"            http://localhost:8080/redir
ok  "relative redirect over https"      https://localhost:8443/redir_rel
ok  "https through CONNECT proxy"       https://localhost:8443/stream -p http://127.0.0.1:8888
ok  "chunked encoding over http"        http://localhost:8080/chunked
ok  "chunked encoding over https"       https://localhost:8443/chunked
ok  "chunked https through proxy"       https://localhost:8443/chunked -p http://127.0.0.1:8888
ok  "playlist (.pls) pointing to https"  http://localhost:8080/list.pls
ok  "playlist (.m3u) pointing to https"  http://localhost:8080/list.m3u
ok  "chunked playlist over http"         http://localhost:8080/chunked.pls
ok  "bind to interface lo (-I)"        http://localhost:8080/stream -I lo
ok  "bind to interface lo, https"       https://localhost:8443/stream -I lo
if [ $HAVE_IPV6 -eq 1 ]; then
    ok  "IPv6 literal, plain http"          "http://[::1]:8086/stream"
    ok  "IPv6 literal, https"               "https://[::1]:8446/stream"
    ok  "IPv6 literal, https through proxy" "https://[::1]:8446/stream" -p http://127.0.0.1:8888
    ok  "IPv6 literal with -I lo"           "http://[::1]:8086/stream" -I lo
else
    echo "SKIP  IPv6 tests (no IPv6 loopback on this machine)"
fi
ok  "untrusted cert with --tls-insecure" https://localhost:8443/stream --tls-insecure
out=$(rip /dev/null https://localhost:8443/stream)
echo "$out" | grep -q "certificate verification failed" \
    && echo "PASS  untrusted certificate is rejected" \
    || { echo "FAIL  untrusted certificate is rejected"; FAILED=1; }
err "hostname mismatch is rejected"     "certificate verification failed" https://127.0.0.1:8443/stream
err "unknown interface is rejected"    "CANT_BIND_ON_INTERFACE" http://localhost:8080/stream -I no-such-if0
err "redirect loop is stopped"          "Too many HTTP redirects" https://localhost:8443/loop
err "HTTP 404 over https is reported"   "404" https://localhost:8443/nix

[ $FAILED -eq 0 ] && echo "All TLS tests passed." || echo "Some TLS tests FAILED."
exit $FAILED
