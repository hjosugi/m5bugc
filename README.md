# m5bugc

M5StickC または M5StickC Plus を BugC / BugC2 の台座に載せて使うためのリポジトリです。接続を確かめるスケッチと、USB で保存、書き込み、復元するツールを入れています。

[Cardputer の操縦、StickC Plus の自動運転と音声誘導](docs/control.md)を使う場合は、先にこのページの BugChecker で台座の接続を確認してください。

## 動きについて

BugChecker は、起動しただけでは脚を動かしません。モーターを試すときは本体を持ち上げ、脚が物や指に触れないようにしてください。モーターは 1 回 0.25 秒で止まります。BugC2 の脚のバネを覆う透明なフィルムは抜け止めなので、外さずに使います。

## 機種を確かめる

| 本体 | USB の ID | SoC | Flash | このリポジトリ |
| --- | --- | --- | --- | --- |
| StickC / StickC Plus | `0403:6001` | ESP32-PICO-D4 | 4 MB | 対象 |
| StickC Plus2 | `1a86:55d4` | ESP32-PICO-V3-02 | 8 MB | ビルドは未対応 |

`lsusb` で見分けられます。StickC Plus2 には専用のボード設定が必要なので、このリポジトリのイメージは書き込まないでください。

## 準備

Nix が必要です。Arduino Core とライブラリは固定した版を `.local/` に入れます。

```bash
nix develop
task arduino:setup
```

Stick を 1 台だけ USB でつなぎ、書き込み先に登録してから、元の内容を保存します。4 MB の保存には約 7 分かかります。

```bash
task stick:bind
task stick:backup:run
```

バックアップには Wi-Fi の設定が含まれることがあります。`.local/` の外へ出さないでください。

## 確認ツールを入れる

```bash
task checker:install:run
```

Stick を BugC に奥まで差し込み、台座の電源を入れます。画面に「BugC 接続」と電池の電圧が出て、台座の LED が緑になれば接続できています。

| 操作 | 動作 |
| --- | --- |
| ボタン A を 1 秒長押し | モーター 1 から 4 を順に 0.25 秒ずつ動かす |
| ボタン B | すぐに止める |

PC からも操作できます。

```bash
task bug:status
task bug:motors:run
task bug:stop
```

`task stick:restore:run` は、保存した内容で Stick 全体を元に戻します。

## 「BugC なし」と出るとき

```bash
./scripts/stick.py send scan
```

`0x38` が出れば接続できています。出ないときは、Stick の差し込み、台座の電源、電池の残量を順に確かめてください。

| Stick の端子 | BugC |
| --- | --- |
| G0 | SDA |
| G26 | SCL |
| G36 | 赤外線受信（BugC2 のみ） |

電池の電圧を読めるのは BugC2 だけです。

## `/dev/ttyUSB0` が出ないとき

カーネルを更新して再起動していないと、`ftdi_sio` を読み込めず `/dev/ttyUSB0` ができません。`scripts/stick.py` は、その場合に StickC / StickC Plus を libusb で直接開きます。そのまま使えますが、再起動すれば通常のポートに戻ります。

## 確認した範囲

2026-12-26 に M5StickC Plus で、バックアップ、書き込みと照合、起動、USB からの応答を確認しました。BugC の検出とモーターの動作はまだ実機で確認していません。

## 開発

`task check` は静的検査と単体テスト、`task checker:build` はビルドを行います。どちらも実機に触れません。

参考: [BugC2](https://docs.m5stack.com/en/app/BugC2)、[M5Hat-BugC](https://github.com/m5stack/M5Hat-BugC)、[StickC Plus](https://docs.m5stack.com/en/core/StickC-Plus)

[MIT License](LICENSE)
