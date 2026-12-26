"""Local, single-pulse remote for the paired Cardputer. No camera or AI needed."""
import asyncio
import contextlib
import re
import secrets
import threading
import time
from pathlib import Path

import serial
import uvicorn
from starlette.applications import Starlette
from starlette.concurrency import run_in_threadpool
from starlette.middleware.base import BaseHTTPMiddleware
from starlette.responses import FileResponse, JSONResponse
from starlette.routing import Route

from bridge import exchange, pad_state
from connected import device_path

HOST, PORT = "127.0.0.1", 8765
ADDRESS = f"{HOST}:{PORT}"
WEB = Path(__file__).with_name("web")
FLAGS = ("radio", "joy", "link", "base", "motors", "remote", "guide", "stop", "lock_ack")
STEPS = {"forward": "F", "back": "B", "left": "L", "right": "R", "spin-q": "Q", "spin-e": "E"}


def connect():
    try:
        path = device_path()
    except SystemExit as exc:
        raise OSError("Cardputer 未接続") from exc
    return serial.Serial(path, 115200, timeout=.05, write_timeout=.15, exclusive=True)


def ready(p):
    return (all(p.get(k) == "1" for k in ("radio", "link", "base", "motors", "remote", "guide"))
            and p.get("stop") == "0" and p.get("input") == p.get("output") == "idle"
            and re.fullmatch("[0-9a-f]{8}", p.get("ticket", "")) and p["ticket"] != "00000000")


class Console:
    def __init__(self, opener=connect):
        self.opener = opener
        self.pad = None
        self.lock = threading.Lock()
        self.offers = {}
        self.last_use = self.next_step = 0

    def close(self):
        self.offers.clear()
        if self.pad is not None:
            self.pad.close()
            self.pad = None

    def release_idle(self):
        # Do not monopolize the USB port once the browser is closed.
        if self.lock.acquire(blocking=False):
            try:
                if time.monotonic() - self.last_use > 2:
                    self.close()
            finally:
                self.lock.release()

    def handle(self, action="status", nonce=""):
        # Never queue a delayed move. A stop can wait for an in-flight exchange.
        if not self.lock.acquire(timeout=-1 if action == "stop" else 0 if action == "status" else .06):
            return {"error": "通信中です。もう一度押してください"}, 409
        try:
            now = time.monotonic()
            if action == "stop":
                self.offers.clear()
                if self.pad is None:
                    self.pad = self.opener()
                if exchange(self.pad, "stop", b"PAD ") != "PAD stopped":
                    raise RuntimeError("停止応答なし")
                return {"message": "停止を送信しました"}, 200
            if action != "status":
                if (action not in STEPS or now < self.next_step or
                        self.offers.pop(nonce, 0) <= now or self.pad is None):
                    return {"error": "操作は無効です。状態を確認してください"}, 409
                self.offers.clear()
                p = pad_state(self.pad)
                if not ready(p) or time.monotonic() - now >= .18:
                    return {"error": "操縦許可と接続を確認してください"}, 409
                cmd = f"step {p['ticket']} {STEPS[action]}"
                self.next_step = time.monotonic() + .35
                if exchange(self.pad, cmd, b"PAD ") != "PAD accepted":
                    self.close()
                    return {"error": "Cardputer が拒否しました。Stick の B で停止してください"}, 409
                return {"message": "指令を受け付けました"}, 200

            if self.pad is None:
                self.pad = self.opener()
                try:
                    p = pad_state(self.pad)
                except RuntimeError:
                    # A newly opened USB console may miss the first status request.
                    p = pad_state(self.pad)
            else:
                p = pad_state(self.pad)
            data = {k: p.get(k) == "1" for k in FLAGS}
            data.update(input=p.get("input"), output=p.get("output"), usb=True)
            if ready(p) and now >= self.next_step and time.monotonic() - now < .18:
                data["nonce"] = secrets.token_hex(16)
                self.offers = {k: v for k, v in self.offers.items() if v > now}
                self.offers[data["nonce"]] = now + .5
            else:
                self.offers.clear()
            return data, 200
        except (OSError, RuntimeError, UnicodeError):
            self.close()
            return {"usb": False, "error": "USB 応答なし。停止は Stick の B を押してください"}, 503
        finally:
            self.last_use = time.monotonic()
            self.lock.release()


def create_app(control):
    @contextlib.asynccontextmanager
    async def lifespan(app):
        async def reap():
            while True:
                await asyncio.sleep(1)
                control.release_idle()

        timer = asyncio.create_task(reap())
        try:
            yield
        finally:
            timer.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await timer
            control.close()

    async def read(request):
        path = request.url.path
        if path == "/api/status":
            result, code = await run_in_threadpool(control.handle)
            return JSONResponse(result, status_code=code)
        return FileResponse(WEB / (path[1:] or "index.html"))

    async def command(request):
        action = request.path_params["action"]
        headers = request.headers
        if (headers.get("origin") != f"http://{ADDRESS}" or
                headers.get("x-uribotto") != "console" or
                action not in (*STEPS, "stop")):
            return JSONResponse({"error": "操作を拒否しました"}, status_code=403)
        result, code = await run_in_threadpool(control.handle, action, headers.get("x-step", ""))
        return JSONResponse(result, status_code=code)

    routes = [Route(path, read) for path in ("/", "/style.css", "/panel.js", "/api/status")]
    routes.append(Route("/api/{action}", command, methods=["POST"]))
    app = Starlette(routes=routes, lifespan=lifespan)

    async def local_only(request, call_next):
        if request.headers.get("host") != ADDRESS or request.headers.get("sec-fetch-site") == "cross-site":
            return JSONResponse({}, status_code=403)
        response = await call_next(request)
        response.headers.update({
            "Cache-Control": "no-store",
            "X-Content-Type-Options": "nosniff",
            "Content-Security-Policy": "default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'",
        })
        return response

    app.add_middleware(BaseHTTPMiddleware, dispatch=local_only)
    return app


if __name__ == "__main__":
    uvicorn.run(create_app(Console()), host=HOST, port=PORT, access_log=False, proxy_headers=False)
