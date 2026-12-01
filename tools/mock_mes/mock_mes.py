#!/usr/bin/env python3
"""
模拟 MES 服务 —— 用于演示与测试"断网续传"。

用法：
    python mock_mes.py                 # 监听 127.0.0.1:8899
    python mock_mes.py --port 9000
    python mock_mes.py --fail          # 启动即处于"故障"状态（全部返回 500）

运行期切换故障状态（模拟断网/网络恢复）：
    curl -X POST "http://127.0.0.1:8899/control?fail=1"    # 开始故障
    curl -X POST "http://127.0.0.1:8899/control?fail=0"    # 恢复

接口：
    POST /api/v1/results   ← 产测结果上报（产测工具调用）
    GET  /health           ← 健康检查
    POST /control?fail=0|1 ← 运行时开关故障
    GET  /stats            ← 已接收条数
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any

STATE = {"fail": False, "received": 0, "last": None}
LOCK = threading.Lock()


class Handler(BaseHTTPRequestHandler):
    server_version = "MockMES/1.0"

    # ---------- 工具 ----------
    def _json(self, code: int, payload: dict[str, Any]) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _read_json(self) -> dict[str, Any] | None:
        try:
            length = int(self.headers.get("Content-Length") or 0)
            raw = self.rfile.read(length) if length else b"{}"
            return json.loads(raw.decode("utf-8"))
        except Exception as exc:  # noqa: BLE001
            print(f"[mock-mes] 报文解析失败: {exc}", file=sys.stderr)
            return None

    # ---------- 路由 ----------
    def do_GET(self) -> None:  # noqa: N802
        if self.path.startswith("/health"):
            self._json(200, {"ok": True, "fail": STATE["fail"]})
        elif self.path.startswith("/stats"):
            with LOCK:
                self._json(200, {"received": STATE["received"], "fail": STATE["fail"]})
        else:
            self._json(404, {"error": "not found"})

    def do_POST(self) -> None:  # noqa: N802
        if self.path.startswith("/control"):
            fail = "fail=1" in self.path or "fail=true" in self.path
            STATE["fail"] = fail
            print(f"[mock-mes] 故障开关 -> {'故障' if fail else '正常'}")
            self._json(200, {"ok": True, "fail": fail})
            return

        if not self.path.startswith("/api/v1/results"):
            self._json(404, {"error": "not found"})
            return

        payload = self._read_json()
        if payload is None:
            self._json(400, {"error": "invalid json"})
            return

        if STATE["fail"]:
            print("[mock-mes] 计划内故障：返回 500")
            self._json(500, {"error": "MES 暂时不可用"})
            return

        with LOCK:
            STATE["received"] += 1
            STATE["last"] = payload
            count = STATE["received"]

        unit = payload.get("unitId", "?")
        verdict = payload.get("verdict", "?")
        total = payload.get("total", "?")
        print(f"[mock-mes] #{count} 收到 {unit} -> {verdict}（{total} 项）")
        self._json(200, {"ok": True, "received": count})

    def log_message(self, fmt: str, *args: Any) -> None:  # 默认日志太吵
        return


def main() -> int:
    parser = argparse.ArgumentParser(description="Mock MES server")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8899)
    parser.add_argument("--fail", action="store_true", help="启动即处于故障状态")
    args = parser.parse_args()

    STATE["fail"] = args.fail
    server = ThreadingHTTPServer((args.host, args.port), Handler)
    print(f"[mock-mes] 监听 http://{args.host}:{args.port}")
    print(f"[mock-mes] 上报接口 POST /api/v1/results")
    print(f"[mock-mes] 故障开关 POST /control?fail=1  /  /control?fail=0")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n[mock-mes] 退出")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())