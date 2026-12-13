import socket, threading, select
def pipe(a, b):
    try:
        while True:
            r,_,_ = select.select([a,b],[],[],30)
            if not r: break
            for s in r:
                d = s.recv(65536)
                if not d: return
                (b if s is a else a).sendall(d)
    except Exception: pass
    finally:
        a.close(); b.close()
def handle(c):
    data = b""
    while b"\r\n\r\n" not in data:
        d = c.recv(4096)
        if not d: return
        data += d
    first = data.split(b"\r\n")[0].decode()
    print("PROXY", first, flush=True)
    if not first.startswith("CONNECT "):
        c.sendall(b"HTTP/1.1 405 Method Not Allowed\r\n\r\n"); c.close(); return
    host, port = first.split()[1].rsplit(":",1)
    host = host.strip("[]")
    up = socket.create_connection((host,int(port)))
    c.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
    pipe(c, up)
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR,1)
s.bind(("127.0.0.1",8888)); s.listen(8)
while True:
    c,_ = s.accept(); threading.Thread(target=handle,args=(c,),daemon=True).start()
