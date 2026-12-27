#!/usr/bin/env python3
"""poi-discover: beacon receiver for ESP32-Poi discovery.

Two ingestion paths, same storage:

1. **HTTPS (current firmware)**: the poi POSTs to
   https://5ch4um1.es/api/poi-discover (nginx proxies to the HTTP listener
   below on 127.0.0.1). The body is JSON
   {"name", "mac", "ip", "token"}; the token (env POI_DISCOVER_TOKEN) must
   match, otherwise the announcement is rejected — strangers cannot inject
   fake entries. The network key is taken from X-Real-IP (nginx sets it to
   the real client IP; this port is loopback-only, so the header is
   trustworthy).

2. **UDP (legacy firmware, port 31337)**: plain "POI <name> <mac> <ip>"
   datagrams. Kept for old builds; unauthenticated and rate-limited per
   (source IP, mac).

Both write one JSON file per public egress IP into the web root:

    /var/www/vhosts/5ch4um1.es/httpdocs/poi/l-<hash>.json

The file name is a truncated sha256 of the source IP, so the files cannot
be enumerated by strangers. The hosted control app looks up the browser's
own public egress IP, hashes it the same way and fetches that file: every
poi behind the same router lands in the same file, and a network with no
beacons simply has no file ("no poi found").

Entries older than ENTRY_TTL are ignored by the app; files not refreshed
for FILE_TTL are pruned here.
"""
import hashlib
import hmac
import json
import os
import re
import socket
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

WEBROOT = "/var/www/vhosts/5ch4um1.es/httpdocs/poi"
UDP_PORT = 31337
HTTP_PORT = int(os.environ.get("POI_DISCOVER_HTTP_PORT", "31338"))
TOKEN = os.environ.get("POI_DISCOVER_TOKEN", "")
FILE_TTL = 3600      # prune per-network files untouched for 1 h
RATE_SEC = 20        # accept at most one beacon per poi (src ip+mac) per 20 s
PRUNE_EVERY = 600    # prune pass interval

NAME_RE = re.compile(r"^[\w .:-]{1,32}$")
MAC_RE = re.compile(r"^[0-9a-f]{12}$")
IP_RE = re.compile(r"^\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}$")
MAX_POIS = 16      # cap entries per network file (drop the staleest)

_lock = threading.Lock()
_last_seen = {}


def valid_ip(s):
    if not IP_RE.match(s):
        return False
    return all(0 <= int(p) <= 255 for p in s.split("."))


def prune(now):
    for fn in os.listdir(WEBROOT):
        if not (fn.startswith("l-") and fn.endswith(".json")):
            continue
        path = os.path.join(WEBROOT, fn)
        try:
            with open(path) as f:
                doc = json.load(f)
            if now - doc.get("updated", 0) > FILE_TTL:
                os.unlink(path)
        except (OSError, ValueError):
            pass


def record_poi(name, mac, ip, src_ip, now=None):
    """Validate and store one announcement. Returns True on success."""
    if not (NAME_RE.match(name) and MAC_RE.match(mac) and valid_ip(ip)):
        return False
    now = now if now is not None else time.time()
    with _lock:
        # Rate limit per poi (source IP AND mac): several poi behind one
        # router share the same public source IP and must not suppress
        # each other's beacons.
        key = (src_ip, mac)
        if now - _last_seen.get(key, 0.0) < RATE_SEC:
            return False
        _last_seen[key] = now
        h = hashlib.sha256(src_ip.encode()).hexdigest()[:16]
        path = os.path.join(WEBROOT, "l-%s.json" % h)
        try:
            with open(path) as f:
                doc = json.load(f)
            poi = {p["mac"]: p for p in doc.get("poi", [])}
        except (OSError, ValueError):
            poi = {}
        if mac not in poi and len(poi) >= MAX_POIS:
            old = min(poi.values(), key=lambda p: p["ts"])["mac"]
            del poi[old]
        poi[mac] = {"name": name, "mac": mac, "ip": ip, "ts": int(now)}
        doc = {"updated": int(now),
               "poi": sorted(poi.values(), key=lambda p: p["name"])}
        tmp = path + ".tmp"
        with open(tmp, "w") as f:
            json.dump(doc, f)
        os.replace(tmp, path)
    return True


class Handler(BaseHTTPRequestHandler):
    server_version = "poi-discover/2"

    def do_POST(self):
        if not TOKEN:
            self._reply(503, {"error": "no token configured"})
            return
        try:
            length = int(self.headers.get("Content-Length", "0") or 0)
        except ValueError:
            length = 0
        body = self.rfile.read(min(length, 4096)) if length else b""
        try:
            doc = json.loads(body)
        except ValueError:
            self._reply(400, {"error": "bad json"})
            return
        token = str(doc.get("token", ""))
        if not hmac.compare_digest(token, TOKEN):
            self._reply(403, {"error": "bad token"})
            return
        src = str(self.headers.get("X-Real-IP", "") or
                  self.client_address[0])
        ok = record_poi(str(doc.get("name", "")), str(doc.get("mac", "")),
                        str(doc.get("ip", "")), src)
        self._reply(200 if ok else 422, {"ok": ok})

    def _reply(self, code, obj):
        payload = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, fmt, *args):
        pass  # quiet; the systemd journal gets record lines if needed


def udp_loop():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", UDP_PORT))
    print("poi-discover listening on udp/%d + http 127.0.0.1:%d, webroot %s"
          % (UDP_PORT, HTTP_PORT, WEBROOT), flush=True)
    next_prune = time.time() + PRUNE_EVERY
    while True:
        try:
            data, addr = sock.recvfrom(200)
        except OSError:
            time.sleep(1)
            continue
        now = time.time()
        if now >= next_prune:
            next_prune = now + PRUNE_EVERY
            try:
                with _lock:
                    prune(now)
            except OSError:
                pass
        try:
            pkt = data.decode("ascii")
        except UnicodeDecodeError:
            continue
        parts = pkt.split()
        if len(parts) != 4 or parts[0] != "POI":
            continue
        _, name, mac, ip = parts
        record_poi(name, mac, ip, addr[0], now)


def main():
    os.makedirs(WEBROOT, exist_ok=True)
    httpd = ThreadingHTTPServer(("127.0.0.1", HTTP_PORT), Handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    udp_loop()


if __name__ == "__main__":
    main()
