"""Estimate one planar observation from a local image. No camera or network."""
import sys
import math
import json
import cv2
import numpy as np

cv2.setNumThreads(1)
family = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_APRILTAG_36h11)
detector = cv2.aruco.ArucoDetector(family)

def locate(img, geometry=None):
    corners, ids, _ = detector.detectMarkers(img)
    if ids is None or any(list(ids.flatten()).count(i)!=1 for i in (0,1)):
        return {"result":"停止", "reason":"目印がないか重複している"}
    tag = {int(n): c.reshape(4,2) for n,c in zip(ids.flatten(),corners)}
    sizes = {}
    for i in (0,1):
        edges = np.linalg.norm(tag[i] - np.roll(tag[i],-1,axis=0),axis=1)
        if edges.min() < 24 or edges.max()/edges.min() > 1.18:
            return {"result":"停止", "reason":"真上から近づいて撮影する"}
        sizes[i] = float(edges.mean()) / (3 if i == 0 else 6)
    if abs(sizes[0]/sizes[1] - 1) > .15:
        return {"result":"停止", "reason":"目印の大きさと高さを確認する"}
    center = tag[0].mean(axis=0)
    front = tag[0][:2].mean(axis=0) - center
    offset = tag[1].mean(axis=0) - center
    cross = front[0]*offset[1] - front[1]*offset[0]
    angle = math.degrees(math.atan2(cross, float(front@offset)))
    distance = np.linalg.norm(offset) / ((sizes[0]+sizes[1])/2)
    if geometry is not None:
        geometry.update(center=center, front=front/np.linalg.norm(front), offset=offset,
                        scale=(sizes[0]+sizes[1])/2)
    return {"result":"位置の見積もりのみ", "clockwise_deg":round(angle,1),
            "center_distance_cm":round(float(distance),1), "obstacles":"未測定"}

if __name__ == "__main__":
    if len(sys.argv)!=2:
        sys.exit("写真を1枚指定してください。")
    src = cv2.imread(sys.argv[1],cv2.IMREAD_GRAYSCALE)
    if src is None:
        sys.exit("画像を読めません。")
    print(json.dumps(locate(src),ensure_ascii=False))
