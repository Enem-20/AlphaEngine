import json
from pathlib import Path
import subprocess
import sys


binary, workspace, shader = (Path(arg).resolve() for arg in sys.argv[1:])
settings = json.loads((workspace / ".vscode/settings.json").read_text(encoding="utf-8"))
paths = settings["slang.additionalSearchPaths"]
settings["slang.additionalSearchPaths"] = [p.replace("${workspaceFolder}", str(workspace)) for p in paths]
settings.setdefault("slang.searchInAllWorkspaceDirectories", True)
source = shader.read_text(encoding="utf-8")
doc = {"uri": shader.as_uri()}


def send(**message):
    payload = json.dumps(dict(jsonrpc="2.0", **message)).encode()
    server.stdin.write(b"Content-Length: %d\r\n\r\n" % len(payload) + payload)
    server.stdin.flush()


def receive(response_id=None):
    while True:
        headers = {}
        while (line := server.stdout.readline()) != b"\r\n":
            if not line:
                raise RuntimeError("slangd closed its output")
            key, value = line.split(b":", 1)
            headers[key.lower()] = value
        msg = json.loads(server.stdout.read(int(headers[b"content-length"])))
        method = msg.get("method")
        if method == "textDocument/publishDiagnostics":
            if response_id is None and msg["params"]["uri"] == doc["uri"]:
                return msg["params"]["diagnostics"]
        elif method and "id" in msg:
            result = None
            if method == "workspace/configuration":
                result = [settings.get(item["section"]) for item in msg["params"]["items"]]
            send(id=msg["id"], result=result)
        elif not method and msg["id"] == response_id:
            assert "error" not in msg, msg
            return msg["result"]


def request(number, method, **params):
    send(id=number, method=method, params=params)
    return receive(number)


def completions(number, pos):
    items = request(number, "textDocument/completion", textDocument=doc, position=pos, context={"triggerKind": 1})
    if isinstance(items, dict):
        items = items["items"]
    return {item["label"] for item in items}


with subprocess.Popen([binary], cwd=workspace, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as server:
    try:
        request(1, "initialize", rootUri=workspace.as_uri(), capabilities={"workspace": {"configuration": True}},
                workspaceFolders=[{"name": workspace.name, "uri": workspace.as_uri()}])
        send(method="initialized", params={})
        send(method="textDocument/didOpen", params={"textDocument": dict(
            **doc, languageId="slang", version=1, text="#error probe\n" + source)})
        diagnostics = receive()
        assert any("probe" in d["message"] for d in diagnostics), diagnostics
        first = {"start": {"line": 0, "character": 0}, "end": {"line": 1, "character": 0}}
        send(method="textDocument/didChange", params={"textDocument": dict(**doc, version=2),
             "contentChanges": [{"range": first, "text": ""}]})
        errors = [d for d in receive() if d.get("severity", 1) == 1]
        assert not errors, errors

        line, text = next((i, s) for i, s in enumerate(source.splitlines()) if "albedo.Sample" in s)
        pos = {"line": line, "character": text.index("albedo.Sample") + 1}
        hover = request(2, "textDocument/hover", textDocument=doc, position=pos)
        assert "Sampler2D" in str(hover) and "albedo" in str(hover), hover
        definition = request(3, "textDocument/definition", textDocument=doc, position=pos)
        assert "AlphaEngine.slangh" in str(definition), definition
        symbols = completions(4, pos)
        missing = {"albedo", "alphaNormal", "alphaPosition", "alphaFragCoord", "alphaSrgb", "AlphaVertex"} - symbols
        assert not missing, missing
        pos["character"] = text.index("albedo.Sample") + len("albedo.")
        end = {"line": line, "character": len(text)}
        send(method="textDocument/didChange", params={"textDocument": dict(**doc, version=3),
             "contentChanges": [{"range": {"start": pos, "end": end}, "text": ""}]})
        methods = completions(5, pos)
        assert {"Sample", "SampleLevel", "SampleGrad"} <= methods, methods
        request(6, "shutdown")
        send(method="exit", params={})
    finally:
        server.stdin.close()
