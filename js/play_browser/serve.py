#!/usr/bin/env python3
"""Runs the web version of Play on this computer.

    python3 serve.py [port]

Then open http://localhost:8000 in Chrome, Edge or Firefox. The page can't be
opened as a file: browsers only give it threads if a server sends the two
Cross-Origin headers below.

Saves and settings belong to the address, port included, so keep using the same
one. Only this computer can open the page. After the first visit, it also opens
when this isn't running.
"""

import functools
import http.server
import os
import sys
import webbrowser

DEFAULT_PORT = 8000

# In the download, the page is next to this file. In the repository, it's in
# "build" after "npm run build".
HERE = os.path.dirname(os.path.abspath(__file__))
IS_DOWNLOAD = os.path.exists(os.path.join(HERE, "index.html"))
PAGE = HERE if IS_DOWNLOAD else os.path.join(HERE, "build")


class Handler(http.server.SimpleHTTPRequestHandler):
    # Python asks the system for these, and Windows can have others
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".html": "text/html",
        ".js": "text/javascript",
        ".css": "text/css",
        ".json": "application/json",
        ".wasm": "application/wasm",
    }

    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        # A newer version in the same place is used at once
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()

    def log_request(self, code="-", size="-"):
        pass


class Server(http.server.ThreadingHTTPServer):
    # On Windows, this would let two programs use the same port
    allow_reuse_address = os.name != "nt"


def main():
    try:
        port = int(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_PORT
    except ValueError:
        sys.exit(__doc__)
    if not os.path.exists(os.path.join(PAGE, "index.html")):
        sys.exit("There's no page here. Unpack all of the download, or run 'npm run build' first.")
    try:
        server = Server(("127.0.0.1", port), functools.partial(Handler, directory=PAGE))
    except (OSError, OverflowError) as error:
        sys.exit(f"Can't use port {port} ({error}). Try another: python3 serve.py {DEFAULT_PORT + 1}")
    url = f"http://localhost:{port}"
    print(f"Play is at {url}. Press Ctrl+C here to stop.", flush=True)
    webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
