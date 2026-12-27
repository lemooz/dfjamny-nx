#!/usr/bin/env python3
"""Local HTTP server for the Def Jam: Fight for NY Remastered Web Installer.

Serves docs/ at http://<host>:<port>/ and transparently maps /mods/<path> to
switch_sd/switch/defjamx_re/mods/<path> with CORS, HEAD, and byte-range support
so all 4 HD texture packs (~1.77 GB) auto-detect and stream with zero duplication.
"""

import argparse
import functools
import http.server
import mimetypes
import os
import posixpath
import urllib.parse
import webbrowser

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS_DIR = os.path.join(ROOT, "docs")
MODS_DIR = os.path.join(ROOT, "switch_sd", "switch", "defjamx_re", "mods")

EXTRA_TYPES = {
    ".js": "text/javascript; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".webp": "image/webp",
    ".nro": "application/octet-stream",
    ".hdpack": "application/octet-stream",
    ".djd": "application/octet-stream",
    ".ini": "text/plain; charset=utf-8",
    ".md": "text/markdown; charset=utf-8",
}
for ext, mime in EXTRA_TYPES.items():
    mimetypes.add_type(mime, ext)


class InstallerHandler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, **EXTRA_TYPES}

    def end_headers(self):
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Methods", "GET, HEAD, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Range, Content-Type")
        self.send_header("Accept-Ranges", "bytes")
        super().end_headers()

    def do_OPTIONS(self):
        self.send_response(204)
        self.end_headers()

    def translate_path(self, path):
        parsed = urllib.parse.urlsplit(path).path
        clean = posixpath.normpath(urllib.parse.unquote(parsed))
        if clean.startswith("/mods/"):
            rel = clean[len("/mods/"):].lstrip("/")
            if ".." in rel.split("/"):
                return os.path.join(DOCS_DIR, "__forbidden__")
            return os.path.join(MODS_DIR, *rel.split("/"))
        rel = clean.lstrip("/")
        if ".." in rel.split("/"):
            return os.path.join(DOCS_DIR, "__forbidden__")
        return os.path.join(DOCS_DIR, *rel.split("/")) if rel else DOCS_DIR

    def log_message(self, format, *args):
        print(f"[installer] {self.address_string()} - {format % args}", flush=True)


def main():
    p = argparse.ArgumentParser(description="Serve Def Jam Remastered Web Installer locally")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--port", type=int, default=8080)
    p.add_argument("--open", action="store_true", help="Open browser automatically")
    args = p.parse_args()

    handler = functools.partial(InstallerHandler, directory=DOCS_DIR)
    server = http.server.ThreadingHTTPServer((args.host, args.port), handler)
    url = f"http://{args.host}:{args.port}/"
    print(f"Def Jam: Fight for NY Remastered — Web Installer")
    print(f"  Docs: {DOCS_DIR}")
    print(f"  Mods: {MODS_DIR} ({'OK' if os.path.isdir(MODS_DIR) else 'NOT FOUND'})")
    print(f"  URL:  {url}")
    if args.open:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
