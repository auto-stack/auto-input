#!/usr/bin/env python3
"""Controlled OpenAI-compatible provider for PLAN-026 host acceptance.

Binds only to 127.0.0.1 on a given port. Records chat request bodies in memory
(bounded ring of 50) and serves canned OpenAI responses with configurable
status, content and delay. Control endpoints:
  GET  /__stats  -> {"count": int, "bodies": [str, ...]}
  POST /__config -> {status, content, delay_ms, close_conn}
"""
import argparse
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--ready-file", required=True)
    args = parser.parse_args()

    lock = threading.Lock()
    state = {
        "count": 0,
        "bodies": [],
        "status": 200,
        "content": "受控提供方回复",
        "delay_ms": 0,
        "close_conn": False,
    }

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_args):
            pass

        def _json(self, status: int, obj) -> None:
            data = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if self.path.startswith("/__stats"):
                with lock:
                    self._json(200, {"count": state["count"], "bodies": list(state["bodies"])})
            else:
                self._json(404, {"error": "not found"})

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length).decode("utf-8") if length else ""
            if self.path.startswith("/__config"):
                cfg = json.loads(raw or "{}")
                with lock:
                    if "status" in cfg:
                        state["status"] = int(cfg["status"])
                    if "content" in cfg:
                        state["content"] = str(cfg["content"])
                    if "delay_ms" in cfg:
                        state["delay_ms"] = int(cfg["delay_ms"])
                    if "close_conn" in cfg:
                        state["close_conn"] = bool(cfg["close_conn"])
                self._json(200, {"ok": True})
                return
            with lock:
                state["count"] += 1
                state["bodies"].append(raw)
                state["bodies"] = state["bodies"][-50:]
                status = state["status"]
                content = state["content"]
                delay_ms = state["delay_ms"]
                close_conn = state["close_conn"]
            if close_conn:
                self.close_connection = True
                return
            if delay_ms > 0:
                deadline = time.monotonic() + delay_ms / 1000.0
                while time.monotonic() < deadline:
                    time.sleep(0.02)
            try:
                model = json.loads(raw).get("model", "m-local")
            except Exception:
                model = "m-local"
            if status == 200:
                payload = {
                    "id": "chatcmpl-py-controlled",
                    "object": "chat.completion",
                    "model": model,
                    "choices": [{
                        "index": 0,
                        "message": {"role": "assistant", "content": content},
                        "finish_reason": "stop",
                    }],
                    "usage": {"prompt_tokens": 4, "completion_tokens": 4, "total_tokens": 8},
                }
            else:
                payload = {"error": {"message": content or "controlled error"}}
            try:
                self._json(status, payload)
            except OSError:
                pass

    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    server.daemon_threads = True
    with open(args.ready_file, "w", encoding="utf-8") as f:
        json.dump({"ok": True, "port": args.port}, f)
    try:
        server.serve_forever(poll_interval=0.1)
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
