#!/usr/bin/env python3
"""Test partner for PrismNet's network clients (wget, ftp, rsh): small servers
on 127.0.0.1, which the test machine reaches as 10.0.2.2 (slirp).

    python clientsrv.py DIR [SECONDS]

HTTP 18080, HTTPS 18443 (a certificate nobody vouches for), FTP 18021 and rsh
514. DIR gets data.bin (300,000 bytes) and holds what ftp sends. GPL-3.0-only."""
import datetime, os, socket, ssl, subprocess, sys, threading, time

D = os.path.abspath(sys.argv[1]); os.makedirs(D, exist_ok=True)
DATA = bytes((i * 7 + (i >> 8) * 13) & 255 for i in range(300000))
open(os.path.join(D, "data.bin"), "wb").write(DATA)
state = {}

def log(*a): print(datetime.datetime.now().strftime("%H:%M:%S"), *a, flush=True)

def serve(port, fn, wrap=None):
    s = socket.socket(); s.bind(("127.0.0.1", port)); s.listen(8)
    def run(c):
        try:
            if wrap: c = wrap.wrap_socket(c, server_side=True)
            fn(c)
        except Exception as e: log(port, type(e).__name__, e)
        finally: c.close()
    def loop():
        while True:
            c, _ = s.accept(); threading.Thread(target=run, args=(c,), daemon=True).start()
    threading.Thread(target=loop, daemon=True).start()

def http(c):
    f = c.makefile("rb"); req = f.readline().decode().split(); h = {}
    while (l := f.readline().decode().strip()):
        k, v = l.split(":", 1); h[k.lower()] = v.strip()
    p = req[1]; rng = int(h["range"][6:-1]) if "range" in h else 0
    log("http", p, h.get("range", "")); n = state[p] = state.get(p, 0) + 1
    def out(st, body=b"", *hd, cut=None):
        c.sendall((f"HTTP/1.1 {st}\r\nConnection: close\r\n" + "".join(x + "\r\n" for x in hd) + "\r\n").encode() + body[:cut])
    L = "Content-Length: %d"
    part = lambda cut=None: out("206 Partial Content", DATA[rng:], L % len(DATA[rng:]), f"Content-Range: bytes {rng}-{len(DATA)-1}/{len(DATA)}", cut=cut) \
        if rng < len(DATA) else out("416 No", b"", L % 0, f"Content-Range: bytes */{len(DATA)}")
    if p == "/data.bin": part() if rng else out("200 OK", DATA, L % len(DATA))
    elif p == "/cut.bin":                    # breaks off twice
        cut = 100000 if n < 3 else None
        part(cut) if rng else out("200 OK", DATA, L % len(DATA), cut=cut)
    elif p == "/norange.bin": out("200 OK", DATA, L % len(DATA), cut=50000 if n == 1 else None)
    elif p == "/chunk.bin":
        b = b""; i = 0; k = 1
        while i < len(DATA): d = DATA[i:i+k]; b += b"%x;x=y\r\n" % len(d) + d + b"\r\n"; i += len(d); k = k * 3 % 9001 + 1
        out("200 OK", b + b"0\r\n\r\n", "Transfer-Encoding: chunked")
    elif p == "/close.bin": out("200 OK", DATA)
    elif p == "/a/b/redir": out("302 Found", b"", "Location: ../../data.bin" if n % 2 == 0 else "Location: next?x=1")
    elif p == "/a/b/next?x=1": out("301 Moved", b"", "Location: /data.bin")
    elif p == "/loop": out("302 Found", b"", "Location: /loop")
    elif p == "/evil": out("200 OK", b"evil", L % 4, 'Content-Disposition: attachment; filename="S:User-Startup"')
    elif p == "/empty": out("200 OK", b"", L % 0)
    else: out("404 Not Found", b"no", L % 2)

def ftp(c):
    f = c.makefile("rb"); say = lambda s: (log("ftp <", s), c.sendall((s + "\r\n").encode()))
    cwd = "/"; ls = None; user = ""; ok = False; frm = ""
    path = lambda a: os.path.join(D, os.path.basename(a.replace("\\", "/")))
    say("220-hello\r\n 220 not the end\r\n220 ready")
    def data(send):
        c.sendall(b"150 here\r\n"); d, _ = ls.accept()
        try: r = send(d)
        finally: d.close(); ls.close()
        say("226 done"); return r
    def recvall(d):
        b = b""
        while (x := d.recv(65536)): b += x
        return b
    while (l := f.readline()):
        cmd, _, a = l.decode("latin1").strip().partition(" "); cmd = cmd.upper(); log("ftp >", cmd, a if cmd != "PASS" else "...")
        if cmd == "USER": user = a; say("331 password")
        elif cmd == "PASS": ok = user == "anonymous" or (user, a) == ("tester", "test pass"); say("230 in" if ok else "530 no")
        elif cmd == "QUIT": say("221 bye"); return
        elif not ok: say("530 log in")
        elif cmd == "TYPE": typ = a; say("200 ok")
        elif cmd == "EPSV" and user != "tester": ls = socket.create_server(("127.0.0.1", 0)); say(f"229 ok (|||{ls.getsockname()[1]}|)")
        elif cmd == "PASV":                  # a wrong address on purpose: the client must not go there
            ls = socket.create_server(("127.0.0.1", 0)); p = ls.getsockname()[1]; say(f"227 ok (203,0,113,9,{p>>8},{p&255})")
        elif cmd == "PWD": say(f'257 "{cwd}"')
        elif cmd == "CWD": cwd = a; say("250 ok" if a != "nodir" else "550 no such drawer")
        elif cmd == "CDUP": cwd = "/"; say("250 ok")
        elif cmd == "LIST": data(lambda d: d.sendall("".join(f"-rw {os.path.getsize(path(n)):8} {n}\r\n" for n in sorted(os.listdir(D))).encode()))
        elif cmd == "NLST":
            pre = a.split("*")[0]; names = [n for n in sorted(os.listdir(D)) if n.startswith(pre)] + ["../S:bad"]
            data(lambda d: d.sendall("".join(n + "\r\n" for n in names).encode()))
        elif cmd == "RETR":
            if not os.path.isfile(path(a)): say("550 no such file"); ls.close(); continue
            b = open(path(a), "rb").read(); data(lambda d: d.sendall(b.replace(b"\n", b"\r\n") if typ == "A" else b))
        elif cmd == "STOR":
            b = data(recvall); open(path(a), "wb").write(b.replace(b"\r\n", b"\n") if typ == "A" else b)
        elif cmd == "DELE":
            try: os.remove(path(a)); say("250 gone")
            except OSError: say("550 no")
        elif cmd == "RNFR": frm = a; say("350 to?")
        elif cmd == "RNTO": os.replace(path(frm), path(a)); say("250 ok")
        elif cmd in ("MKD", "RMD"): say('257 "x"' if cmd == "MKD" else "250 ok")
        else: say("500 what")

def rsh(c):
    f = c.makefile("rb")
    def z():
        b = b""
        while (x := f.read(1)) not in (b"\0", b""): b += x
        return b.decode("latin1")
    port, me, user, cmd = z(), z(), z(), z(); log("rsh", port, me, user, cmd)
    if user == "nobody": c.sendall(b"\1permission denied\n"); return
    c.sendall(b"\0")
    if cmd == "echo in": c.sendall(b"got " + f.read())
    elif cmd == "big": c.sendall(DATA)
    else: c.sendall(f"{user} runs {cmd}\n".encode())

key = os.path.join(os.environ["TEMP"], "clientsrv.pem")
tls = None
try:
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", key + ".crt", "-days", "3650",
                    "-subj", "/CN=10.0.2.2"], check=True, capture_output=True, env={**os.environ, "MSYS_NO_PATHCONV": "1"})
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls.load_cert_chain(key + ".crt", key)
except Exception as e: log("no https:", e)
serve(18080, http); serve(18021, ftp); serve(514, rsh)
if tls: serve(18443, http, tls)
log("ready", "https" if tls else "")
time.sleep(float(sys.argv[2]) if len(sys.argv) > 2 else 600)
