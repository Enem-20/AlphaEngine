import hashlib
import hmac
import http.client
import os
import secrets
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

sys.path.insert(0, sys.argv[1])
import AlphaAssetServer as sync


class Faults(sync.Handler):

    def do_GET(self):
        if "Authorization" not in self.headers or self.server.faults >= 2:
            return super().do_GET()
        self.server.faults += 1
        name = b"shaders/a.ashader"
        payload = struct.pack(">HI", len(name), 3) + name + b"bad"
        signature = bytes(32)
        if self.server.faults == 2:
            payload += struct.pack(">HI", 8, 1) + b"../x.wav" + b"x"
            nonce = self.path.split("/")[2]
            digest = hashlib.sha256(payload).hexdigest()
            signature = hmac.digest(self.server.secret, ("reply " + nonce + digest).encode(), "sha256")
        self.send_response(200)
        self.send_header("Content-Length", str(len(signature) + len(payload)))
        self.end_headers()
        self.wfile.write(signature + payload)


def run(root):
    for folder in ("remote", "local"):
        (root / folder / "shaders").mkdir(parents=True)
    remote = root / "remote"
    key = secrets.token_hex(32)
    name = "shaders/a.ashader"
    (remote / name).write_bytes(b"first")
    (remote / "graphics.json").write_bytes(b"profile")
    (remote / "startup.lua").write_bytes(b"no")
    (root / "local" / name).write_bytes(b"disk")
    for invalid in ("../a.wav", "/absolute.png", "sub/../a.wav", "a.dll", "startup.lua", "a\\evil.wav"):
        assert not sync.allowed(invalid)
    if os.name == "posix":
        (remote / "redirect.png").symlink_to(root / "local" / name)
        try:
            sync.snapshot(remote, ["redirect.png"])
        except OSError:
            pass
        else:
            raise AssertionError("server followed a symlink")
    with sync.create_server(remote, [name, "graphics.json"], key, 0) as server:
        server.faults = 0
        server.RequestHandlerClass = Faults
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            client = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=2)
            client.request("GET", "/v1/" + "0" * 32 + "/-")
            assert client.getresponse().status == 403
            client.close()
            subprocess.run(sys.argv[2:], cwd=root, check=True, timeout=22, env={
                **os.environ, "ALPHA_ASSET_KEY": key, "ALPHA_ASSET_PORT": str(server.server_port)})
            assert server.faults == 2
            assert (root / "local" / name).read_bytes() == b"disk"
            assert not (root / "local" / "graphics.json").exists()
        finally:
            server.shutdown()
            thread.join()


with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    run(Path(directory))
