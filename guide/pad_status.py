"""Read the Cardputer's input and the Stick's replies without resetting the Stick."""
import argparse
import time

import serial
from bridge import pad_state, startup
from connected import device_path


def describe(p):
    if p["link"] != "1":
        label = "Stick の返信なし"
    elif p["base"] != "1":
        label = "台座の応答なし"
    elif p["motors"] != "1":
        label = "確認版"
    elif p.get("lock_ack") == "1":
        label = "停止確認済み。Stick の Remote で A を 1 秒長押し"
    elif p["stop"] == "1":
        label = "停止中。スティックとキーを離してください" if "lock_ack" in p else "停止中。中央に戻して R"
    elif p["remote"] == "1":
        label = "遠隔操作中"
    else:
        label = "Stick で Remote を確認"
    return f"入力 {p['input']:<8}  Stick 出力 {p['output']:<8}  {label}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=0)
    args = parser.parse_args()
    with serial.Serial(device_path(), 115200, timeout=.1, write_timeout=.3, exclusive=True) as pad:
        end = time.monotonic() + args.seconds
        previous = None
        while True:
            p = startup(pad_state, pad)
            current = describe(p)
            if current != previous:
                print(f"{current}  X {p['x']}  Y {p['y']}", flush=True)
                previous = current
            if time.monotonic() >= end:
                break
            time.sleep(.05)


if __name__ == "__main__":
    try:
        main()
    except (serial.SerialException, RuntimeError, KeyError):
        raise SystemExit("Cardputer の USB 接続と、他の操作ツールが使用中でないかを確認してください") from None
