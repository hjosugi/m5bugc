"""Send high-level intents to the locally running guide. No direct motor control."""
import json
import socket
import sys
import time
from pathlib import Path

SOCKET = Path(__file__).resolve().parents[1] / ".local" / "guide.sock"
ACTIONS = ("come", "stop", "right", "left", "report", "status")
WORDS = {"こっちに来て": "come", "こっちにきて": "come", "止まって": "stop",
         "障害物があれば右へ": "right", "障害物があれば左へ": "left", "障害物を知らせて": "report"}


def resolve(action):
    if action.startswith("うりぼっと、"):
        action = WORDS.get(action.removeprefix("うりぼっと、"))
    else:
        action = WORDS.get(action, action)
    if action not in ACTIONS:
        raise ValueError("知らない指示です")
    return action


def request(action="status"):
    action = resolve(action)
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as link:
            link.settimeout(.8)
            link.connect(str(SOCKET))
            link.sendall(f"{time.monotonic_ns()} {action}".encode())
            return json.loads(link.recv(2048))
    except (OSError, ValueError):
        return {"accepted": False, "message": "PC から応答なし。停止は Stick の B を押してください"}


def muse_spec():
    return {
        "description": "うりぼっとへの指示。come は目印1に接近、stop は停止。right, left, report は障害物への方針。status は状態確認。受付と実行結果を区別する。",
        "exec": [sys.executable, str(Path(__file__).resolve()), "--json"],
        "required": {"action": {"type": "string", "description": ", ".join(ACTIONS)}},
        "timeout_ms": 2000,
    }


if __name__ == "__main__":
    if sys.argv[1:] == ["--spec"]:
        result = muse_spec()
    elif sys.argv[1:] == ["--json"]:
        result = request(**json.load(sys.stdin))
    else:
        result = request(*sys.argv[1:])
    print(json.dumps(result, ensure_ascii=False))
