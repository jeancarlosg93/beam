"""What Beam's wireless drivers share: how they talk to Beam, and the media server.

stdin/stdout: newline-delimited JSON. Only an explicitly played file is served,
behind an unguessable URL. A video still being converted is an HLS playlist, served
with its own segments and nothing else. No directory listing, arbitrary paths, cue
metadata, or controller screen is exposed.
"""
import errno
import io
import ipaddress
import json
import mimetypes
import os
import re
import secrets
import shutil
import socket
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


HLS_TYPE = "application/vnd.apple.mpegurl"
HLS_FILE = re.compile(r"index(\.m3u8|\d+\.ts)")


def media_type(path):
    # The system's table may know .ts as a translation file.
    if path.endswith(".m3u8"):
        return HLS_TYPE
    return "video/mp2t" if path.endswith(".ts") else mimetypes.guess_type(path)[0]


def emit(event, **values):
    print(json.dumps(dict(event=event, **values)), flush=True)


def local_address(host, adapters):
    """Prefer an on-link LAN address over a VPN's advertised source address."""
    target = ipaddress.ip_address(host)
    candidates = []
    for adapter in adapters:
        for address in adapter.ips:
            if not isinstance(address.ip, str):
                continue  # IPv6 addresses use tuples in ifaddr.
            interface = ipaddress.ip_interface(f"{address.ip}/{address.network_prefix}")
            if not interface.is_loopback and target in interface.network:
                candidates.append((interface.network.prefixlen, address.ip))
    if candidates:
        return max(candidates, key=lambda entry: entry[0])[1], True
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect((host, 8009))
        return route.getsockname()[0], False


class MediaServer(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, address, on_link=False, interface=None):
        super().__init__(address, MediaHandler, bind_and_activate=False)
        self.media = None
        self.reached = False  # The receiver has asked for the published media.
        self.extra_headers = {}
        self.from_start = False  # Stated in a stream that is still growing.
        self.on_link = on_link
        try:
            if interface:
                # Bind before listen, so SYN-ACKs also use the LAN interface.
                self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE,
                                       interface.encode() + b"\0")
            if on_link:
                self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_DONTROUTE, 1)
            self.server_bind()
            self.server_activate()
        except Exception:
            self.server_close()
            raise

    def get_request(self):
        client, address = super().get_request()
        if self.on_link:
            # Replies to a local receiver must remain on-link even if a VPN
            # installs an overlapping subnet route. No system routes change.
            client.setsockopt(socket.SOL_SOCKET, socket.SO_DONTROUTE, 1)
        return client, address

    def publish(self, path):
        # Open before publishing; reject missing/unreadable files immediately.
        with open(path, "rb"):
            pass
        token = "/" + secrets.token_urlsafe(32)
        if path.endswith(".m3u8"):
            token += "/index.m3u8"
        self.reached = False
        self.media = (token, path)
        return token

    def open(self, path):
        source = open(path, "rb")
        if not (self.from_start and path.endswith(".m3u8")):
            return source
        with source:
            return io.BytesIO(source.read().replace(b"#EXTM3U\n", b"#EXTM3U\n#EXT-X-START:TIME-OFFSET=0\n", 1))

    def file(self, url):
        """The file behind a URL, or None. Segments only beside their playlist."""
        media = self.media
        if not media:
            return None
        token, path = media
        if url == token:
            return path
        folder, _, name = url.rpartition("/")
        if path.endswith(".m3u8") and folder == token.rpartition("/")[0] and HLS_FILE.fullmatch(name):
            return os.path.join(os.path.dirname(path), name)
        return None


class MediaHandler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_HEAD(self):
        self.serve(False)

    def do_GET(self):
        self.serve(True)

    def serve(self, body):
        path = self.server.file(self.path)
        if not path:
            self.send_error(404)
            return
        self.server.reached = True
        try:
            source = self.server.open(path)
        except OSError:
            self.send_error(404)
            return
        try:
            with source:
                size = source.seek(0, os.SEEK_END)
                start, end = 0, size - 1
                partial = self.headers.get("Range")
                if partial:
                    match = re.fullmatch(r"bytes=(\d*)-(\d*)", partial)
                    if not match or not any(match.groups()):
                        self.send_error(416)
                        return
                    a, b = match.groups()
                    if a:
                        start = int(a)
                        end = min(int(b), end) if b else end
                    else:
                        start = max(0, size - int(b))
                    if start > end or start >= size:
                        self.send_response(416)
                        self.send_header("Content-Range", f"bytes */{size}")
                        self.end_headers()
                        return
                self.send_response(206 if partial else 200)
                self.send_header("Content-Type", media_type(path) or "application/octet-stream")
                if path.endswith(".m3u8"):
                    self.send_header("Cache-Control", "no-cache")  # It grows.
                self.send_header("Content-Length", str(max(0, end - start + 1)))
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("Access-Control-Allow-Origin", "*")
                for name, value in self.server.extra_headers.items():
                    self.send_header(name, value)
                if partial:
                    self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
                self.end_headers()
                if body:
                    source.seek(start)
                    remaining = end - start + 1
                    while remaining > 0:
                        data = source.read(min(remaining, 256 * 1024))
                        if not data:
                            break
                        self.wfile.write(data)
                        remaining -= len(data)
        except (OSError, ConnectionError):
            # Receiver may abandon a range when seeking or switching cues.
            return


def media_port():
    return int(os.environ.get("BEAM_CAST_PORT", "45000"))


def serve_media(host, adapters):
    """A running media server which the receiver at this address can reach."""
    address, on_link = local_address(host, adapters)
    interface = next((adapter.name for adapter in adapters for ip in adapter.ips
                      if ip.ip == address), None) if on_link else None
    port = media_port()
    try:
        server = MediaServer((address, port), on_link=on_link, interface=interface)
    except OSError as error:
        if error.errno != errno.EADDRINUSE:
            raise
        raise RuntimeError(f"Port {port} is in use by another program. "
                           "Close it, or start Beam with another BEAM_CAST_PORT.") from error
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def unreachable(receiver, port):
    remedy = (f"In a terminal, run: sudo ufw allow {port}/tcp" if shutil.which("ufw")
              else f"Allow incoming TCP port {port}.")
    return (f"{receiver} could not reach this computer to fetch the video. "
            f"A firewall is probably blocking it. {remedy}")


def read_commands(events):
    """Queues what Beam asks for. Its end is a wish to disconnect."""
    def read_input():
        for line in sys.stdin:
            try:
                events.put(("command", json.loads(line)))
            except ValueError:
                pass
        events.put(("command", {"op": "disconnect"}))

    threading.Thread(target=read_input, daemon=True).start()
