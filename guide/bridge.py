"""Local BugC guide. Motion needs an explicit live camera and physical controls."""
import argparse
import contextlib
import fcntl
import os
import re
import socket
import time

import cv2
import serial

from connected import device_path
from request import ACTIONS, SOCKET
from tracking import decide


def exchange(link, text, prefix):
    link.reset_input_buffer()
    link.write((text + "\n").encode())
    deadline = time.monotonic() + .25
    while time.monotonic() < deadline:
        line = link.readline(512)
        if line.startswith(prefix) and line.endswith(b"\n"):
            return line.strip().decode("ascii")
    raise RuntimeError("USB 応答なし")


def startup(probe, port):
    # A newly opened USB Serial/JTAG console can still be printing its boot log.
    for attempt in range(8):
        try:
            return probe(port)
        except (RuntimeError, serial.SerialTimeoutException):
            if attempt == 7:
                raise
            time.sleep(.1)


def pad_state(pad):
    line = exchange(pad, "status", b"PAD v=1 ")
    return dict(re.findall(r"(\w+)=([\w-]+)", line))


def core_request(core):
    action = exchange(core, "\n>bugc?", b"@bugc 1 ").split()[-1]
    if action not in (*ACTIONS, "idle"):
        raise RuntimeError("CoreS3 の応答が不正です")
    return action


def take(camera):
    start = time.monotonic()
    ok, frame = camera.read()
    if not ok:
        raise RuntimeError("カメラから読み出せません")
    gray = cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY)
    return start, gray


class Controller:
    def __init__(self, pad, camera=None, empty=None):
        self.pad = pad
        self.camera = camera
        self.empty = empty
        self.policy = "stop"
        self.reason = "待機"
        self.running = False
        self.next_step = self.end = self.sent = 0
        self.best = float("inf")
        self.stalled = 0

    def halt(self, reason):
        self.running = False
        self.reason = reason
        if exchange(self.pad, "stop", b"PAD ") != "PAD stopped":
            raise RuntimeError("停止の応答がありません")
        print(reason, flush=True)

    def state(self):
        state = pad_state(self.pad)
        return {"camera": self.camera is not None, "running": self.running,
                "policy": self.policy, "message": self.reason,
                **{k: state.get(k) == "1" for k in ("guide", "joy", "link", "base", "remote", "motors", "stop")}}

    def request(self, action):
        if action not in ACTIONS:
            return {"accepted": False, "message": "不明な指示"}
        if action == "stop":
            self.halt("Cardputer が停止要求を受け付けました")
        elif action == "come":
            if self.running:
                return {"accepted": False, "message": "すでに誘導中です"}
            state = self.state()
            if state["stop"] or not all(state[k] for k in ("camera", "guide", "link", "remote", "motors", "base")):
                return {**state, "accepted": False, "message": "カメラ、台座、Stick の Remote、Cardputer の G を確認"}
            self.running = True
            self.reason = "観測中"
            self.end = time.monotonic() + 12
            self.sent = self.next_step = self.stalled = 0
            self.best = float("inf")
        elif action != "status":
            if self.running:
                self.halt("方針変更のため停止")
            self.policy = action
        return {"accepted": True, **self.state()}

    def tick(self):
        # Keep draining a single-frame camera queue even while idle.
        if self.camera is None:
            return
        captured, frame = take(self.camera)
        if not self.running:
            return
        if captured >= self.end or self.sent >= 20:
            return self.halt("誘導の上限")
        decision = decide(frame, self.empty, self.policy)
        if not decision.step:
            if self.policy == "report":
                print("\a", end="", flush=True)
            return self.halt(decision.reason)
        if captured < self.next_step:
            return
        if decision.distance < self.best - .15:
            self.best, self.stalled = decision.distance, 0
        else:
            self.stalled += 1
        if self.stalled >= 3:
            return self.halt("目印に近づいていません")
        state = pad_state(self.pad)
        ticket = state.get("ticket", "")
        if (state.get("stop") != "0" or state.get("output") != "idle" or
                not all(state.get(k) == "1" for k in ("guide", "link", "remote", "motors", "base")) or
                not re.fullmatch("[0-9a-f]{8}", ticket) or ticket == "00000000" or
                time.monotonic() - captured >= .2):
            return self.halt("観測が古いか操作許可がありません")
        if exchange(self.pad, f"step {ticket} {decision.step}", b"PAD ") != "PAD accepted":
            return self.halt("移動要求が拒否されました")
        self.sent += 1
        self.next_step = time.monotonic() + .45
        self.reason = f"{decision.reason} 残り約 {decision.distance:.1f} cm"
        print(self.reason, flush=True)


def serve(listener, control, core):
    import json

    next_poll = 0
    while True:
        if core and time.monotonic() >= next_poll:
            action = core_request(core)
            if action != "idle":
                print(control.request(action), flush=True)
            next_poll = time.monotonic() + .09
        try:
            conn, _ = listener.accept()
        except TimeoutError:
            pass
        else:
            with conn:
                conn.settimeout(.05)
                try:
                    stamp, action = conn.recv(96).decode("ascii").split()
                    if action != "stop" and not 0 <= time.monotonic_ns() - int(stamp) < 300_000_000:
                        raise ValueError("expired")
                except (ValueError, OSError):
                    reply = {"accepted": False, "message": "指示が古いか不正です"}
                else:
                    reply = control.request(action)
                with contextlib.suppress(OSError):
                    conn.sendall(json.dumps(reply, ensure_ascii=False).encode())
        control.tick()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pad", help="省略時は登録済みの Cardputer")
    parser.add_argument("--core", nargs="?", const="auto", help="USB の Muse を使う")
    parser.add_argument("--camera", type=int, help="真上に固定したカメラの番号。省略すると移動不可")
    args = parser.parse_args()
    os.umask(0o077)
    SOCKET.parent.mkdir(mode=0o700, exist_ok=True)
    with contextlib.ExitStack() as stack:
        lock = stack.enter_context(SOCKET.with_suffix(".lock").open("a"))
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)

        def connect(path):
            return stack.enter_context(serial.Serial(path, 115200, timeout=.05, write_timeout=.5, exclusive=True))

        pad = connect(args.pad or device_path())
        print("Cardputer", startup(pad_state, pad), flush=True)
        core = connect(device_path(True) if args.core == "auto" else args.core) if args.core else None
        if core:
            print("CoreS3", startup(core_request, core), flush=True)
        camera = empty = None
        if args.camera is not None:
            camera = cv2.VideoCapture(args.camera, cv2.CAP_V4L2)
            stack.callback(camera.release)
            if not camera.isOpened() or not camera.set(cv2.CAP_PROP_BUFFERSIZE, 1):
                raise RuntimeError("カメラを開けないか、フレーム数の設定ができません")
            input("固定したカメラの下を空の平らなマットにして Enter > ")
            for _ in range(15):
                _, empty = take(camera)
            print("機体と行き先を置いてください", flush=True)
        control = Controller(pad, camera, empty)
        listener = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET))
        SOCKET.unlink(missing_ok=True)
        listener.bind(str(SOCKET))
        stack.callback(SOCKET.unlink, missing_ok=True)
        listener.listen(4)
        listener.settimeout(.01)
        print("受付開始", flush=True)
        try:
            serve(listener, control, core)
        finally:
            if control.running:
                control.halt("誘導終了")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
