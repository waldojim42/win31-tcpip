#!/usr/bin/env python3
"""
The Mac half of the speed test: a tiny web server that hands out downloads of
known sizes, a small one for SPEEDTST.EXE and a bigger one for a browser. It listens only on this Mac's loopback address, so
nothing else on the network can reach it. An emulated machine using SLiRP
networking sees it at 10.0.2.2.

Usage: python3 tools/speed_server.py     (Ctrl-C to stop)
"""
from http.server import BaseHTTPRequestHandler, HTTPServer

LISTEN_ADDRESS = "127.0.0.1"
LISTEN_PORT = 8765                      # must match speedtst.c
ONE_MEGABYTE = 1024 * 1024
DOWNLOAD_SIZES = {
    "/speedtest": ONE_MEGABYTE,         # must match speedtst.c
    "/bigtest.bin": 10 * ONE_MEGABYTE,  # long enough to time in a browser
}


class SpeedTestHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        size = DOWNLOAD_SIZES.get(self.path)
        if size is None:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(size))
        self.end_headers()
        self.wfile.write(bytes(size))


print(f"Speed test server on {LISTEN_ADDRESS}:{LISTEN_PORT}")
HTTPServer((LISTEN_ADDRESS, LISTEN_PORT), SpeedTestHandler).serve_forever()
