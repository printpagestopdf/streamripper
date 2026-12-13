import socket, ssl, threading, time, sys

import os
D = sys.argv[1] if len(sys.argv) > 1 else "."
CERT, KEY = os.path.join(D, "cert.pem"), os.path.join(D, "key.pem")
FRAME = b"\xff\xfb\x90\x00" + b"\x00" * 413      # 417-byte silent MPEG1-L3 frame
METAINT = 8192

CHUNK_SIZES = [1, 17, 500, 1000, 4096, 333, 8191, 2]   # deliberately misaligned with METAINT

class Chunker:
    """Wraps a socket and sends everything as HTTP/1.1 chunked encoding."""
    def __init__(self, conn):
        self.conn, self.buf, self.i = conn, b"", 0
    def sendall(self, data):
        self.buf += data
        while True:
            size = CHUNK_SIZES[self.i % len(CHUNK_SIZES)]
            if len(self.buf) < size:
                return
            hexs = ("%x" if self.i % 2 else "%X") % size
            if self.i % 5 == 0:
                hexs += ";ext=1"                     # chunk extension
            self.conn.sendall(hexs.encode() + b"\r\n" + self.buf[:size] + b"\r\n")
            self.buf = self.buf[size:]; self.i += 1
    def finish(self):
        if self.buf:
            self.conn.sendall(("%x\r\n" % len(self.buf)).encode() + self.buf + b"\r\n")
        self.conn.sendall(b"0\r\n\r\n")

def stream(conn, seconds=6, chunked=False):
    if chunked:
        hdr = ("HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nicy-name: TLS Test\r\n"
               "icy-metaint: %d\r\nicy-br: 128\r\nTransfer-Encoding: chunked\r\n\r\n" % METAINT).encode()
    else:
        hdr = ("HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nicy-name: TLS Test\r\n"
               "icy-metaint: %d\r\nicy-br: 128\r\n\r\n" % METAINT).encode()
    conn.sendall(hdr)
    out = Chunker(conn) if chunked else conn
    end = time.time() + seconds
    buf = b""; n = 0
    while time.time() < end:
        buf += FRAME
        while len(buf) >= METAINT:
            out.sendall(buf[:METAINT]); buf = buf[METAINT:]
            meta = ("StreamTitle='Artist %d - Title %d';" % (n // 2, n // 2)).encode()
            meta += b"\x00" * (-len(meta) % 16)
            out.sendall(bytes([len(meta) // 16]) + meta); n += 1
        time.sleep(0.02)
    if chunked:
        out.finish()

def handle(conn, tls):
    try:
        data = b""
        while b"\r\n\r\n" not in data:
            c = conn.recv(4096)
            if not c: return
            data += c
        line = data.split(b"\r\n")[0].decode()
        path = line.split()[1]
        print("REQ", "tls" if tls else "plain", line, flush=True)
        if path == "/stream":
            stream(conn)
        elif path == "/chunked":
            stream(conn, chunked=True)
        elif path in ("/list.pls", "/list.m3u", "/chunked.pls"):
            target = "https://localhost:8443/stream"
            if path.endswith(".pls"):
                body = ("[playlist]\nNumberOfEntries=1\nFile1=%s\nTitle1=Test\nVersion=2\n" % target).encode()
                ctype = "audio/x-scpls"
            else:
                body = (target + "\n").encode()
                ctype = "audio/x-mpegurl"
            if path == "/chunked.pls":
                conn.sendall(("HTTP/1.1 200 OK\r\nContent-Type: %s\r\nTransfer-Encoding: chunked\r\n\r\n" % ctype).encode())
                half = len(body) // 2
                for part in (body[:half], body[half:]):
                    conn.sendall(("%x\r\n" % len(part)).encode() + part + b"\r\n")
                conn.sendall(b"0\r\n\r\n")
            else:
                conn.sendall(("HTTP/1.0 200 OK\r\nContent-Type: %s\r\nContent-Length: %d\r\n\r\n" % (ctype, len(body))).encode() + body)
        elif path == "/redir":
            conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: https://localhost:8443/stream\r\nContent-Length: 0\r\n\r\n")
        elif path == "/redir_rel":
            conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: /stream\r\nContent-Length: 0\r\n\r\n")
        elif path == "/loop":
            conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: /loop\r\nContent-Length: 0\r\n\r\n")
        else:
            conn.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
    except Exception as e:
        print("ERR", e, flush=True)
    finally:
        try: conn.close()
        except: pass

def serve(port, tls, family=socket.AF_INET, addr="127.0.0.1"):
    ctx = None
    if tls:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(CERT, KEY)
    s = socket.socket(family); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if family == socket.AF_INET6:
        s.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
    s.bind((addr, port)); s.listen(8)
    while True:
        c, _ = s.accept()
        def run(c=c):
            try:
                cc = ctx.wrap_socket(c, server_side=True) if tls else c
            except Exception as e:
                print("TLS-HANDSHAKE-FAIL (server side):", e, flush=True); c.close(); return
            handle(cc, tls)
        threading.Thread(target=run, daemon=True).start()

threading.Thread(target=serve, args=(8443, True), daemon=True).start()
# IPv6-only listeners (8446 TLS, 8086 plain), when the machine has IPv6
try:
    socket.socket(socket.AF_INET6).bind(("::1", 0))
    threading.Thread(target=serve, args=(8446, True, socket.AF_INET6, "::1"), daemon=True).start()
    threading.Thread(target=serve, args=(8086, False, socket.AF_INET6, "::1"), daemon=True).start()
except OSError:
    print("no IPv6 loopback, IPv6 listeners not started", flush=True)
serve(8080, False)
