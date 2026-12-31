#!/usr/bin/env python3
"""An agent for the tests: an MCP client that needs only Python.   mcp.py URL, the token in MCP_TOKEN. Then on standard input one call a line:
  ["goto", {"url": "https://example.com/"}]     and on standard output one answer a line: {"ms", "error", "text", "image"} (image: base64)
  ["new", {}]  another browser      ["end", {}]  gives it back"""
import json, os, sys, time, urllib.error, urllib.request

url, token, session, number = sys.argv[1], os.environ["MCP_TOKEN"], None, 0


def rpc(method, params=None, kind="POST", note=False):
    global session, number
    body = {"jsonrpc": "2.0", "method": method} | ({"params": params} if params is not None else {})
    if not note: number += 1; body["id"] = number
    h = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream", "Authorization": "Bearer " + token}
    if session: h |= {"Mcp-Session-Id": session, "MCP-Protocol-Version": "2025-06-18"}
    with urllib.request.urlopen(urllib.request.Request(url, json.dumps(body).encode() if kind == "POST" else None, h, method=kind), timeout=100) as r:
        session = r.headers.get("Mcp-Session-Id") or session; raw = r.read().decode()
    if "data: " in raw[:200]: raw = [l[6:] for l in raw.splitlines() if l.startswith("data: ")][-1]
    return json.loads(raw) if raw.strip() else {}


def new():
    global session
    session = None
    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "prove", "version": "1"}}); rpc("notifications/initialized", note=True)


for line in sys.stdin:
    name, a = json.loads(line); begin = time.time(); out = {"error": None, "text": "", "image": None}
    try:
        if name == "new" or not session and name != "end": new()
        if name == "end": rpc("", kind="DELETE"); session = None
        elif name != "new":
            r = rpc("tools/call", {"name": name, "arguments": a})
            if "error" in r: out["error"] = r["error"]["message"]
            else:
                for c in r["result"]["content"]:
                    if c["type"] == "text": out["text"] += c["text"]
                    else: out["image"] = c["data"]
                if r["result"].get("isError"): out["error"] = out["text"]
    except urllib.error.HTTPError as e: out["error"] = f"HTTP {e.code}: {e.read().decode()[:200]}"; session = None if e.code in (404, 503) else session
    except (OSError, ValueError) as e: out["error"] = f"{type(e).__name__}: {e}"
    out["ms"] = round((time.time() - begin) * 1000); print(json.dumps(out), flush=True)
