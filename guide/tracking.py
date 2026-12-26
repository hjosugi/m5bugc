"""A short step on a supervised, flat, contrasting mat with a fixed overhead camera."""
from dataclasses import dataclass

import cv2
import numpy as np
from tags import locate


@dataclass(frozen=True)
class Decision:
    step: str = ""
    reason: str = ""
    distance: float = 0


def decide(frame, empty, policy="stop"):
    if policy not in ("stop", "report", "right", "left"):
        return Decision(reason="方針が不明です")
    if frame is None or empty is None or frame.shape != empty.shape or frame.ndim != 2:
        return Decision(reason="カメラを確認してください")
    geometry = {}
    view = locate(frame, geometry)
    if not geometry:
        return Decision(reason=view["reason"])
    distance = view["center_distance_cm"]
    if distance <= 30:
        return Decision(reason="目印の手前に到着", distance=distance)
    # Compare each frame with the empty mat. A changed patch in the swept area
    # is treated as occupied, including the border of the field of view.
    center, front = geometry["center"], geometry["front"]
    scale = geometry["scale"]
    right = np.array([-front[1], front[0]])
    axes = {"F": front, "B": -front, "R": right, "L": -right}
    primary = max(axes, key=lambda k: float(geometry["offset"] @ axes[k]))
    changed = cv2.absdiff(frame, empty) > 28
    height, width = changed.shape
    radius = int(np.ceil(7 * scale))
    start = tuple(np.rint(center).astype(int))
    cv2.circle(mask := np.zeros_like(frame), start, int(5 * scale), 255, -1)
    changed[mask != 0] = False
    if np.count_nonzero(changed) > frame.size * .15:
        return Decision(reason="床または照明が変化しました")

    def clear(direction):
        end = tuple(np.rint(center + axes[direction] * (20 * scale)).astype(int))
        if any(x < radius or x >= width-radius or y < radius or y >= height-radius
               for x, y in (start, end)):
            return False
        mask.fill(0)
        cv2.line(mask, start, end, 255, radius*2)
        return np.count_nonzero(changed[mask != 0]) < 6

    if clear(primary):
        return Decision(primary, "目印に接近", distance)
    # Only sidestep if the forward route was obstructed. Re-measure after every step.
    if primary == "F" and policy in ("left", "right"):
        side = "L" if policy == "left" else "R"
        if clear(side):
            return Decision(side, "前方を避けて横移動", distance)
    return Decision(reason="障害物または画面の端を検出", distance=distance)
