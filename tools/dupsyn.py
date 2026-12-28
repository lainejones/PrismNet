#!/usr/bin/env python3
# Connect to the harness with a SYN that is sent twice, ask for a file and
# print the size of every data segment that comes back. Needs root, and
#   iptables -I OUTPUT -p tcp --tcp-flags RST RST -d <host> -j DROP
import socket, struct, sys, time, random, subprocess
dst, dport, path, dup = sys.argv[1], int(sys.argv[2]), sys.argv[3].encode(), sys.argv[4] == "dup"
early = sys.argv[4] == "early"
src = subprocess.check_output("ip -4 -o addr show eth0", shell=True).decode().split()[3].split("/")[0]
sport = random.randint(40000, 60000)
def csum(b):
    if len(b) & 1: b += b"\0"
    s = sum(struct.unpack(">%dH" % (len(b) // 2), b))
    while s >> 16: s = (s & 0xffff) + (s >> 16)
    return ~s & 0xffff
def tcp(seq, ack, flags, data=b"", opts=b""):
    off = (20 + len(opts)) // 4
    h = struct.pack(">HHIIBBHHH", sport, dport, seq, ack, off << 4, flags, 65535, 0, 0) + opts
    ps = socket.inet_aton(src) + socket.inet_aton(dst) + struct.pack(">BBH", 0, 6, len(h) + len(data))
    c = csum(ps + h + data)
    return h[:16] + struct.pack(">H", c) + h[18:] + data
tx = socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_TCP)
rx = socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_TCP); rx.settimeout(0.5)
def send(seg): tx.sendto(seg, (dst, 0))
def recv(limit):
    end = time.time() + limit
    while time.time() < end:
        try: p = rx.recv(65535)
        except socket.timeout: continue
        ihl = (p[0] & 15) * 4
        if socket.inet_ntoa(p[12:16]) != dst: continue
        sp, dp, seq, ack, off, fl = struct.unpack(">HHIIBB", p[ihl:ihl + 14])
        if sp != dport or dp != sport: continue
        tot = struct.unpack(">H", p[2:4])[0]
        return seq, ack, fl, p[ihl + (off >> 4) * 4:tot], tot
    return None
iss = random.randint(1, 2**31); mss = struct.pack(">BBH", 2, 4, 1460)
send(tcp(iss, 0, 0x02, opts=mss))
if early:
    time.sleep(0.05); send(tcp(iss, 0, 0x02, opts=mss)); print("SYN sent twice before the handshake ended")
r = recv(5)
if not r or r[2] & 0x12 != 0x12: print("no SYN-ACK", r); sys.exit(1)
irs = r[0]; nxt = irs + 1
if early: time.sleep(0.5)
send(tcp(iss + 1, nxt, 0x10))
if dup:
    time.sleep(0.2); send(tcp(iss, 0, 0x02, opts=mss)); print("SYN sent again")
    time.sleep(0.3)
req = bytes([16]) + struct.pack(">H", len(path)) + path
send(tcp(iss + 1, nxt, 0x18, req))
got = 0; sizes = []; t0 = time.time(); last = time.time()
while time.time() - last < 12 and time.time() - t0 < 60:
    r = recv(1)
    if not r: continue
    seq, ack, fl, data, tot = r
    if data:
        if seq == nxt:
            nxt += len(data); got += len(data); sizes.append(len(data)); last = time.time()
        send(tcp(iss + 1 + len(req), nxt, 0x10))
    if fl & 0x04: print("RST from peer"); break
    if got >= 65545: break
import collections
print("data bytes %d in %.1f s; segment sizes: %s" % (got, time.time() - t0, dict(collections.Counter(sizes))))
send(tcp(iss + 1 + len(req), nxt, 0x14))        # RST|ACK: free the harness
