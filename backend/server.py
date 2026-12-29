"""科技喵工作室后端：纯内容与口令校验服务（仅标准库，无网页前端）。

敏感信息不进仓库：复制 config.example.json 为 config.json 后填入真实口令，
或用环境变量 KJMGZS_PASSWORD 覆盖（config.json 仅服务端读取，不通过任何路由暴露）。
启动：PORT=3000 python server.py

接口：
  GET  /api/health             健康检查
  GET  /api/info               内容清单（名称、大小、sha256）
  GET  /api/update             最新版本与更新包元数据（供客户端静默自动更新）
  GET  /api/windows            内嵌网页窗口清单（windows.json）
  GET  /api/content/<name>     分发内容文件（按 sha256 支持 ETag/304）
  POST /api/verify             口令校验，通过返回 HMAC 令牌
"""

import hashlib
import hmac
import json
import os
import re
import secrets
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent
_config_path = ROOT / "config.json"
if not _config_path.is_file():
    _config_path = ROOT / "config.example.json"
CONFIG = json.loads(_config_path.read_text(encoding="utf-8"))
CONTENT_DIR = ROOT / "content"
CONTENT = {item["name"]: item for item in CONFIG.get("content", [])}
PASSWORD = os.environ.get("KJMGZS_PASSWORD") or CONFIG.get("password", "")
MAX_ATTEMPTS = int(CONFIG.get("maxVerifyAttemptsPerMinute", 12))
TOKEN_SECRET = secrets.token_bytes(32)
TOKEN_TTL = int(CONFIG.get("tokenTtlSeconds", 600))

_rate_lock = threading.Lock()
_attempts = {}


def file_sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while True:
            chunk = source.read(65536)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def content_entries():
    result = []
    for name, meta in CONTENT.items():
        path = CONTENT_DIR / name
        if not path.is_file():
            continue
        stat = path.stat()
        result.append({
            "name": name,
            "type": meta.get("type", "application/octet-stream"),
            "description": meta.get("description", ""),
            "size": stat.st_size,
            "sha256": file_sha256(path),
            "url": "/api/content/" + urllib.parse.quote(name),
        })
    return result


def update_info():
    version = CONFIG.get("version", "")
    if not version:
        return None
    asset = CONFIG.get("updateAsset", "")
    if asset not in CONTENT:
        asset = next(
            (name for name in CONTENT if "便携版" in name and name.lower().endswith(".zip")),
            None,
        )
    if asset not in CONTENT:
        asset = next(
            (name for name in CONTENT if "setup" in name.lower() and name.lower().endswith(".exe")),
            None,
        )
    if not asset:
        return None
    path = CONTENT_DIR / asset
    if not path.is_file():
        return None
    return {
        "ok": True,
        "appName": CONFIG.get("appName", "科技喵工作室"),
        "version": version,
        "notes": CONFIG.get("releaseNotes", ""),
        "asset": asset,
        "url": "/api/content/" + urllib.parse.quote(asset),
        "size": path.stat().st_size,
        "sha256": file_sha256(path),
    }


def make_token():
    issued = str(int(time.time()))
    nonce = secrets.token_hex(8)
    payload = f"{issued}.{nonce}".encode("ascii")
    signature = hmac.new(TOKEN_SECRET, payload, hashlib.sha256).hexdigest()
    return f"{issued}.{nonce}.{signature}"


def rate_limited(client_ip):
    now = time.time()
    with _rate_lock:
        recent = [t for t in _attempts.get(client_ip, []) if now - t < 60]
        if len(recent) >= MAX_ATTEMPTS:
            _attempts[client_ip] = recent
            return True
        recent.append(now)
        _attempts[client_ip] = recent
        if len(_attempts) > 5000:
            for key in list(_attempts):
                if now - _attempts[key][-1] > 120:
                    del _attempts[key]
        return False


class Handler(BaseHTTPRequestHandler):
    server_version = "KJMGZS-API/2.0"

    def log_message(self, fmt, *args):
        # 不记录 Authorization 头、口令或令牌
        print("%s - %s" % (self.address_string(), fmt % args), flush=True)

    def send_json(self, status, payload):
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def send_error_json(self, status, message):
        self.send_json(status, {"ok": False, "error": message})

    def read_json_body(self, max_bytes=4096):
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return None
        if length <= 0 or length > max_bytes:
            return None
        try:
            return json.loads(self.rfile.read(length).decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return None

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        route = urllib.parse.urlparse(self.path).path
        if route == "/api/health":
            self.send_json(200, {"ok": True, "service": "kjmgzs-content"})
        elif route == "/api/info":
            self.send_json(200, {
                "ok": True,
                "appName": CONFIG.get("appName", "科技喵工作室"),
                "tokenTtl": TOKEN_TTL,
                "content": content_entries(),
            })
        elif route == "/api/update":
            info = update_info()
            if info is None:
                self.send_error_json(404, "暂无可用更新")
            else:
                self.send_json(200, info)
        elif route == "/api/windows":
            windows_file = CONTENT_DIR / "windows.json"
            if not windows_file.is_file():
                self.send_error_json(404, "窗口清单不存在")
                return
            try:
                self.send_json(200, json.loads(windows_file.read_text(encoding="utf-8")))
            except (UnicodeDecodeError, json.JSONDecodeError):
                self.send_error_json(500, "窗口清单格式错误")
        elif route.startswith("/api/content/"):
            name = urllib.parse.unquote(route[len("/api/content/"):])
            self.serve_content(name)
        else:
            # 前端已关闭：根路径、index.html、config.json 等一律 404 JSON
            self.send_error_json(404, "接口不存在")

    def do_POST(self):
        route = urllib.parse.urlparse(self.path).path
        if route == "/api/verify":
            # 取代理链最后一跳（由反向代理追加），避免客户端伪造首段绕过限频
            forwarded = [part.strip() for part in self.headers.get("X-Forwarded-For", "").split(",")]
            client_ip = forwarded[-1] if forwarded else ""
            if not client_ip or not re.fullmatch(r"[0-9a-fA-F:.]+", client_ip):
                client_ip = self.address_string()
            if rate_limited(client_ip):
                self.send_error_json(429, "尝试过于频繁，请稍后再试")
                return
            body = self.read_json_body()
            entered = body.get("password", "") if isinstance(body, dict) else ""
            if isinstance(entered, str) and PASSWORD and hmac.compare_digest(entered, PASSWORD):
                self.send_json(200, {"ok": True, "token": make_token(), "expiresIn": TOKEN_TTL})
            else:
                self.send_error_json(401, "密码错误")
        else:
            self.send_error_json(404, "接口不存在")

    def serve_content(self, name):
        if name not in CONTENT:
            self.send_error_json(404, "内容不存在")
            return
        path = CONTENT_DIR / name
        if not path.is_file():
            self.send_error_json(404, "内容不存在")
            return
        etag = '"' + file_sha256(path) + '"'
        if self.headers.get("If-None-Match") == etag:
            self.send_response(304)
            self.send_header("ETag", etag)
            self.send_header("Cache-Control", "public, max-age=3600")
            self.end_headers()
            return

        size = path.stat().st_size
        self.send_response(200)
        self.send_header("Content-Type", CONTENT[name].get("type", "application/octet-stream"))
        self.send_header("Content-Length", str(size))
        if name.lower().endswith((".exe", ".zip")):
            ascii_name = re.sub(r"[^A-Za-z0-9._-]", "_", name)
            quoted = urllib.parse.quote(name)
            self.send_header("Content-Disposition",
                             f"attachment; filename=\"{ascii_name}\"; filename*=UTF-8''{quoted}")
        self.send_header("ETag", etag)
        self.send_header("Cache-Control", "public, max-age=3600")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        if self.command == "HEAD":
            return
        with path.open("rb") as source:
            while True:
                chunk = source.read(65536)
                if not chunk:
                    break
                self.wfile.write(chunk)


def main():
    port = int(os.environ.get("PORT", "3000"))
    server = ThreadingHTTPServer(("0.0.0.0", port), Handler)
    print(f"KJMGZS API listening on 0.0.0.0:{port}", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
