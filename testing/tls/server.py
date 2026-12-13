import socket, ssl, threading, time, sys

import os
D = sys.argv[1] if len(sys.argv) > 1 else "."
CERT, KEY = os.path.join(D, "cert.pem"), os.path.join(D, "key.pem")
FRAME = b"\xff\xfb\x90\x00" + b"\x00" * 413      # 417-byte silent MPEG1-L3 frame
METAINT = 8192

def stream(conn, seconds=6):
    hdr = ("HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\nicy-name: TLS Test\r\n"
           "icy-metaint: %d\r\nicy-br: 128\r\n\r\n" % METAINT).encode()
    conn.sendall(hdr)
    end = time.time() + seconds
    buf = b""; n = 0
    while time.time() < end:
        buf += FRAME
        while len(buf) >= METAINT:
            conn.sendall(buf[:METAINT]); buf = buf[METAINT:]
            meta = ("StreamTitle='Artist %d - Title %d';" % (n // 2, n // 2)).encode()
            meta += b"\x00" * (-len(meta) % 16)
            conn.sendall(bytes([len(meta) // 16]) + meta); n += 1
        time.sleep(0.02)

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

def serve(port, tls):
    ctx = None
    if tls:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(CERT, KEY)
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("127.0.0.1", port)); s.listen(8)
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
serve(8080, False)
