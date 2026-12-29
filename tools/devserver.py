#!/usr/bin/env python3
"""RocketStore dev server: serves catalog/dist in the home network, the same files RocketStore
reads from GitHub, so a build can be tested before the catalog is pushed.

  GET  /<path>   a file from catalog/dist (catalog.txt, icons.pack, icons.ver, icon/..., changelog/...)
  POST /log      appends the body to downloads/ps4.log

Point RocketStore at it with /data/rocketstore/source.txt containing http://<laptop>:8787
"""
import http.server, os, socketserver, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dist

DL = os.path.join(dist.ROOT, "downloads")
PORT = int(os.environ.get("ROCKETSTORE_PORT", "8787"))
TYPES = {".txt": "text/plain; charset=utf-8", ".ver": "text/plain", ".png": "image/png"}

class H(http.server.BaseHTTPRequestHandler):
    def send(self, code, body, ctype="text/plain; charset=utf-8"):
        self.send_response(code)
        self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(body)))
        self.end_headers(); self.wfile.write(body)

    def do_GET(self):
        rel = os.path.normpath(self.path.split("?")[0].lstrip("/"))
        path = os.path.join(dist.DIST, rel)
        if rel.startswith("..") or not os.path.isfile(path):
            return self.send(404, b"not found")
        self.send(200, open(path, "rb").read(), TYPES.get(os.path.splitext(path)[1], "application/octet-stream"))

    def do_POST(self):
        if self.path == "/log":
            n = min(int(self.headers.get("Content-Length") or 0), 1 << 20)
            with open(os.path.join(DL, "ps4.log"), "ab") as f:
                f.write(self.rfile.read(n) + b"\n")
            return self.send(200, b"ok")
        self.send(404, b"not found")

    def log_message(self, fmt, *args):
        sys.stderr.write(time.strftime("%H:%M:%S ") + self.address_string() + " " + (fmt % args) + "\n")

class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

if __name__ == "__main__":
    os.makedirs(DL, exist_ok=True)
    dist.build()
    print(f"RocketStore dev server on port {PORT}", flush=True)
    Server(("0.0.0.0", PORT), H).serve_forever()
