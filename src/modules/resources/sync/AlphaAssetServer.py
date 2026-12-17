import argparse
import hashlib
import hmac
import os
import re
import stat
import struct
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

MAX_PAYLOAD = 16 * 1024 * 1024
SUFFIXES = {".ashader", ".mat", ".png", ".jpg", ".jpeg", ".bmp", ".obj", ".fbx", ".wav"}


def allowed(name):
    if name == "graphics.json":
        return True
    profile = name.startswith("graphics/") and name.endswith(".json")
    if not re.fullmatch(r"[-a-zA-Z0-9_./ ]{1,512}", name) or not (profile or Path(name).suffix in SUFFIXES):
        return False
    return all(part and not part.startswith((".", " ")) and not part.endswith((".", " "))
               for part in name.split("/"))


def read_file(root, name, limit):
    if os.open in os.supports_dir_fd and hasattr(os, "O_NOFOLLOW"):
        fd = os.open(root, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
        try:
            parts = name.split("/")
            for part in parts[:-1]:
                child = os.open(part, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW, dir_fd=fd)
                os.close(fd)
                fd = child
            leaf = os.open(parts[-1], os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd)
        finally:
            os.close(fd)
        stream = os.fdopen(leaf, "rb")
    else:
        path = root / name
        if path.resolve(strict=True) != path or not path.is_file():
            raise OSError("expected a regular file inside the asset root")
        stream = path.open("rb")
    with stream:
        before = os.fstat(stream.fileno())
        if not stat.S_ISREG(before.st_mode) or before.st_size > limit:
            raise ValueError("invalid asset or snapshot too large")
        data = stream.read(before.st_size + 1)
        if len(data) != before.st_size or os.fstat(stream.fileno()).st_mtime_ns != before.st_mtime_ns:
            raise OSError("asset changed during read")
        return data


def snapshot(root, names):
    payload = bytearray()
    for name in names:
        try:
            data = read_file(root, name, MAX_PAYLOAD - len(payload) - 6 - len(name))
        except FileNotFoundError:
            continue
        payload.extend(struct.pack(">HI", len(name), len(data)))
        payload.extend(name.encode("ascii"))
        payload.extend(data)
    return payload


class Handler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(2)

    def log_message(self, *args):
        pass

    def do_GET(self):
        route = re.fullmatch(r"/v1/([0-9a-f]{32})/(-|[0-9a-f]{64})", self.path)
        if not route:
            self.send_error(404)
            return
        key = self.server.secret
        expected = hmac.digest(key, b"request " + self.path.encode("ascii"), "sha256").hex()
        supplied = self.headers.get("Authorization", "").encode("latin1")
        if not hmac.compare_digest(supplied, ("Bearer " + expected).encode("ascii")):
            self.send_error(403)
            return
        try:
            payload = snapshot(self.server.root, self.server.names)
        except (OSError, ValueError, RuntimeError):
            self.send_error(503)
            return
        nonce, previous = route.groups()
        revision = hashlib.sha256(payload).hexdigest()
        if previous == revision:
            self.send_response(304)
            self.end_headers()
            return
        signature = hmac.digest(key, ("reply " + nonce + revision).encode("ascii"), "sha256")
        self.send_response(200)
        self.send_header("Content-Length", str(len(signature) + len(payload)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(signature)
        self.wfile.write(payload)


def create_server(root, names, secret, port):
    if not re.fullmatch(r"[0-9a-f]{64}", secret):
        raise ValueError("ALPHA_ASSET_KEY must contain 64 lowercase hexadecimal characters")
    root = root.resolve(strict=True)
    if not root.is_dir() or not 1 <= len(names) <= 1024 or not all(map(allowed, names)):
        raise ValueError("expected an asset directory and up to 1024 relative data paths")
    if not 0 <= port <= 65535:
        raise ValueError("invalid port")
    server = HTTPServer(("127.0.0.1", port), Handler)
    server.root = root
    server.names = sorted(set(names))
    server.secret = secret.encode("ascii")
    return server


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description='Serve an explicit list of development assets over a private loopback connection.')
    parser.add_argument("root", type=Path)
    parser.add_argument("files", nargs="+", help="relative asset paths to publish")
    args = parser.parse_args()
    try:
        endpoint = create_server(args.root, args.files, os.getenv("ALPHA_ASSET_KEY", ""),
                                 int(os.getenv("ALPHA_ASSET_PORT", "51743")))
    except (OSError, ValueError) as error:
        parser.error(str(error))
    with endpoint:
        print(f"AlphaAssetServer listening on 127.0.0.1:{endpoint.server_port}", flush=True)
        try:
            endpoint.serve_forever()
        except KeyboardInterrupt:
            pass
