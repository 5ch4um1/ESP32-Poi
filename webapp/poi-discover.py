#!/usr/bin/env python3
"""poi-discover: UDP beacon receiver for ESP32-Poi discovery.

Listens for small UDP beacons ("POI <name> <mac> <ip>") sent by ESP32-C3
pois on home networks and writes one JSON file per public egress IP into
the web root:

    /var/www/vhosts/5ch4um1.es/httpdocs/poi/l-<hash>.json

The file name is a truncated sha256 of the beacon's source IP, so the
files cannot be enumerated by strangers. The hosted control app looks up
the browser's own public egress IP, hashes it the same way and fetches
that file: every poi behind the same router lands in the same file, and
a network with no beacons simply has no file ("no pois found").

Entries older than ENTRY_TTL are ignored by the app; files not refreshed
for FILE_TTL are pruned here.
"""
import hashlib
import json
import os
import re
import socket
import time

WEBROOT = "/var/www/vhosts/5ch4um1.es/httpdocs/poi"
UDP_PORT = 31337
FILE_TTL = 3600      # prune per-network files untouched for 1 h
RATE_SEC = 20        # accept at most one beacon per poi (ip+mac) per 20 s
PRUNE_EVERY = 600    # prune pass interval

NAME_RE = re.compile(r"^[\w .:-]{1,32}$")
MAC_RE = re.compile(r"^[0-9a-f]{12}$")
IP_RE = re.compile(r"^\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}$")
MAX_POIS = 16      # cap entries per network file (drop the staleest)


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


def main():
    os.makedirs(WEBROOT, exist_ok=True)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("0.0.0.0", UDP_PORT))
    print("poi-discover listening on udp/%d, webroot %s" % (UDP_PORT, WEBROOT),
          flush=True)
    last_seen = {}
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
        if not (NAME_RE.match(name) and MAC_RE.match(mac) and valid_ip(ip)):
            continue
        # Rate limit per poi (source IP AND mac): several pois behind one
        # router share the same public source IP and must not suppress
        # each other's beacons.
        key = (addr[0], mac)
        if now - last_seen.get(key, 0.0) < RATE_SEC:
            continue
        last_seen[key] = now
        h = hashlib.sha256(addr[0].encode()).hexdigest()[:16]
        path = os.path.join(WEBROOT, "l-%s.json" % h)
        try:
            with open(path) as f:
                doc = json.load(f)
            pois = {p["mac"]: p for p in doc.get("pois", [])}
        except (OSError, ValueError):
            pois = {}
        if mac not in pois and len(pois) >= MAX_POIS:
            old = min(pois.values(), key=lambda p: p["ts"])["mac"]
            del pois[old]
        pois[mac] = {"name": name, "mac": mac, "ip": ip, "ts": int(now)}
        doc = {"updated": int(now),
               "pois": sorted(pois.values(), key=lambda p: p["name"])}
        tmp = path + ".tmp"
        with open(tmp, "w") as f:
            json.dump(doc, f)
        os.replace(tmp, path)


if __name__ == "__main__":
    main()
