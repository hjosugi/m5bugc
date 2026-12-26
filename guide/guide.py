"""Offline preview. No device transport or live sensors are provided."""
import json
import math
import sys
from dataclasses import dataclass
from pathlib import Path

@dataclass(frozen=True)
class Observation:
    angle: float | None
    distance: float | None
    front: float | None
    side: str = ""
    fresh: bool = True

# Simulated values in cm and clockwise degrees. Never use these as onboard limits.
CASES = {
    "clear": Observation(0, 80, 60),
    "lost": Observation(None, None, 60),
    "blocked": Observation(0, 80, 12),
    "right_clear": Observation(0, 80, 12, "right"),
    "left_clear": Observation(0, 80, 12, "left"),
    "near": Observation(0, 27, 60),
    "unknown": Observation(0, 80, None),
    "stale": Observation(0, 80, 60, fresh=False),
}
RULES = ("stop", "report", "right", "left")

def plan(obs, rule="stop"):
    if rule not in RULES:
        raise ValueError("unknown policy")
    if not obs.fresh:
        return ["停止", "観測が古い"]
    if obs.angle is None or obs.distance is None:
        return ["停止", "目印を見失った"]
    if not all(type(n) in (int, float) and math.isfinite(n) and n > 0 for n in (obs.distance, obs.front)) or not math.isfinite(obs.angle):
        return ["停止", "測定値を確認できない"]
    if obs.distance <= 30:
        return ["停止", "目標の手前に到着"]
    if obs.front <= 20:
        if rule == "report":
            return ["停止", "障害物を検知したと知らせる"]
        if rule in ("right", "left"):
            if obs.side != rule:
                return ["停止", "旋回する空間を確認できない"]
            return ["停止", ("右" if rule == "right" else "左") + "に短く旋回", "停止", "再測定"]
        return ["停止", "前に障害物がある"]
    if abs(obs.angle) > 10:
        return ["停止", "目標の方への旋回に必要な空間を確認する"]
    return ["短く前進", "停止", "再測定"]

def preview(action="come", rule="stop", scene="blocked"):
    if action not in ("come","stop") or scene not in CASES or rule not in RULES:
        raise ValueError("unknown action, rule or scene")
    return {"simulation": True, "scene":scene, "rule":rule,
            "steps":["停止"] if action == "stop" else plan(CASES[scene],rule)}

def muse_spec():
    return {
        "description":"BugC の動作案を架空のセンサー値で確認する。実機は動かず、実機の停止もできない。",
        "exec":[sys.executable, str(Path(__file__).resolve()), "--json"],
        "required":{"action":{"type":"string","description":"come は目印に近づく案、stop は停止の模擬試験。"}},
        "optional":{"rule":{"type":"string","description":"障害物検出時の方針。stop, report, right, left から選ぶ。"},
                    "scene":{"type":"string","description":"見本データを指定する。"+", ".join(CASES)}},
        "timeout_ms":5000,
    }

if __name__ == "__main__":
    try:
        if sys.argv[1:] == ["--spec"]:
            result = muse_spec()
        elif sys.argv[1:] == ["--json"]:
            args = json.load(sys.stdin)
            if not isinstance(args, dict) or "action" not in args:
                raise ValueError("action required")
            result = preview(**args)
        else:
            result = preview(*sys.argv[1:])
    except (KeyError, TypeError, ValueError) as e:
        sys.exit(f"入力を確認してください。{e}")
    print(json.dumps(result,ensure_ascii=False,indent=2))
