# Cardputer でうりぼっとを操作する

[K033-C の StickC Plus2 の導入手順](plus2.md) ／ [PC 操縦席の使い方](pc.md)

Cardputer ADV が指示を送り、Stick が BugC に I²C でモーター出力を書きます。CoreS3 は手元で音声指示を受けます。声で呼び寄せる場合は PC、固定カメラと目印も使います。

## 停止と操作

初回は脚を床や指から離してください。Stick の **B** が停止です。台座の電源をすぐに切れる場所で試します。I²C が抜けると台座に停止を届けられない場合があります。

| 場所 | 操作 |
| --- | --- |
| Stick | 起動時はロック。A を短く押すと Remote と Auto が切り替わります。 |
| Remote | Cardputer を中央に戻し、Stick の A を 1 秒長押しします。 |
| Cardputer | Joystick2 または W/A/S/D で前後左右、Q/E で旋回します。倒している間または押している間だけ走ります。斜め移動は Joystick2 で操作します。 |
| Cardputer の停止 | スティック押し込み、Space、X のいずれか。中央に戻して停止の返信を待ち、Stick の Remote で A を再び 1 秒長押しします。 |
| Auto | A を 1 秒長押しすると、加減速を含む前進 250 ms、停止 350 ms、旋回 250 ms のあとロックします。障害物検知は使いません。 |
| 誘導 | Remote 中に G で PC の指示を許可します。G を再度押すか手動入力をすると停止します。 |

Joystick2 の X は取り付け方向に合わせて符号を反転します。Y とキーボードはそのままです。電源投入前に Grove に挿してください。Cardputer の NO LINK は返信なし、NO BASE は Stick が台座を検出できない状態です。Preview はモーター出力を無効にしています。

## 操作と通信

Cardputer は [Joystick2 の補正済み 12 ビット値](https://docs.m5stack.com/en/protocol/U024-V2/I2C)から軸ごとに中央付近の ±650 を除いて、横と縦をそれぞれ −100～100 に変換します。小さい軸が大きい軸の 1/5 未満なら小さい軸をゼロにします。Stick で斜め移動の合計出力を制限し、各モーターを反転するときは一度ゼロを通します。[直進補正の使い方](plus2.md)も確認してください。

| 条件 | 動作 |
| --- | --- |
| 有効な入力が続く | 約 30 ms 周期で最新の状態を送り、押している間は連続走行します。 |
| 中央に戻す・キーを離す | 中立を受け取った時点で出力をゼロにします。停止に加減速フィルターをかけません。 |
| 最後の有効な無線指令から 90 ms まで | 短い欠落を許容します。重複・逆順の番号でタイマーを延長しません。 |
| 90 ms 超から 200 ms 未満 | 指令を受けないまま進み続けないように出力を下げます。届き直した場合も出力の変化を制限します。 |
| 200 ms 以上、または操縦中の送信元再起動 | ロックして停止し、復旧後も中立と Stick の A 長押しを待ちます。 |
| 単体の Auto | 無線なしでも起動できます。受信していた無線が途切れた場合は停止ロックします。 |
| カメラ誘導 | 1 回 120 ms の短い指令を維持し、次の移動前に観測を更新します。 |

上記はソフトの判定時間です。PC、USB、無線の各区間の遅延や機械の惰性を含む停止時間は別に測る必要があります。バネの復元だけでは、スティックが引っ掛かったまま送信が続く場合を検出できません。B を押せる状態で使ってください。

[Espressif の ESP-NOW ガイド](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/network/esp_now.html)に沿って、受信コールバックではキューに渡し、Stick の処理結果を番号付きで Cardputer に返します。急加速を抑えるため、[出力変化率の制限](https://docs.wpilib.org/en/stable/docs/software/advanced-controls/filters/slew-rate-limiter.html)をモーターごとに適用しています。

## 4 MiB 版 StickC Plus のビルドと書き込み

[最初の準備](../README.md)で StickC Plus を登録し、バックアップと BugChecker の書き込みを済ませます。Cardputer には隣の m5cardputer で登録と全体保存を済ませた 8 MiB の ADV を使います。Launcher と Bruce を残し、nemo32 のアプリと起動選択だけを更新します。別の配置なら PAD_ROOT で指定します。

```sh
task arduino:setup
task radio:build
task pilot:build
task pad:install:run
task pilot:setup:run
```

最後のコマンドは登録済み Stick の USB 接続を最大 180 秒待ちます。データ通信には Stick 自身の USB 端子を使います。停止中の BugChecker または BugPilot を識別し、アプリ区画だけを更新します。Preview で Cardputer の電波が届いたら実走版に更新し、起動時のロックを読み取ります。台座が応答しない場合もロックのままです。個別の試験は `task pilot:preview:run` と `task bug:status` を使います。

無線のペア情報は初回に .local/radio.key に生成します。両方のビルドで同じファイルを使います。鍵、ビルド済みファーム、バックアップは公開しないでください。失くした場合は両機を再ビルドし、再度書き込みます。

## PC と CoreS3 の接続

誘導ツールは Cardputer の USB を専有します。PC 操縦席を開いている場合は閉じて 3 秒待ちます。

CoreS3 は隣の m5cores3 のビルド済みメニューと Muse SDK 09963075 が前提です。`./scripts/core-build.sh` は [追加命令のパッチ](../firmware/CoreS3/bugc.patch) を SDK に一時適用し、アプリを検査したあとソースを元に戻します。再書き込み時は m5cores3 のアプリ更新用ツールを使います。更新後は本体のメニューで Muse を起動します。音声の利用にはスマホでのペアリングが必要です。

```sh
task guide:setup
task guide:check
task guide:usb
```

別の端末から状態を読みます。PC だけでの接続には `.local/guide-venv/bin/python guide/bridge.py` を使います。カメラなしで移動を要求すると拒否します。停止時はまず Stick の B を使ってください。

```sh
.local/guide-venv/bin/python guide/request.py status
.local/guide-venv/bin/python guide/request.py うりぼっと、止まって
HERMES_HOME="$PWD/.local/hermes" hermes mcp test bugc
```

Hermes の専用設定には bugc_request を登録します。既存の認証や会話設定はコピーしません。普段の設定に追加する場合はプロジェクトのルートで次を実行します。

```sh
hermes mcp add bugc -- "$PWD/.local/guide-venv/bin/python" "$PWD/guide/live_mcp.py"
```

CoreS3 の bugc.request は PC がポーリングしている間だけ要求を一つ預かります。500 ms を過ぎた指示は停止に変換します。受付の応答は走行完了を表しません。Muse Linux の登録用定義は `.local/guide-venv/bin/python guide/request.py --spec` で出力できます。

## 目印への誘導は実験用

[印刷用 PDF](../guide/markers.pdf) を原寸で印刷します。ID 0 の一辺 3 cm の札を機体の中心に、上辺が進行方向になるよう固定します。ID 1 の一辺 6 cm の札を目標にします。高さをそろえ、両方が入るようカメラを真上に固定してください。札の中心間距離は実測値と比較します。

段差のない平らなマットを使い、人や動物を近づけないでください。カメラ番号を指定し、何も置いていない床を記録してから機体と目的地を置きます。以下はカメラ番号 0 の例です。すでに動いている接続は Ctrl+C で終了します。

```sh
task guide:usb -- --camera 0
```

Stick を Remote にして Cardputer で G を押し、別の端末で方針と呼び寄せを指定します。

```sh
.local/guide-venv/bin/python guide/request.py 障害物があれば右へ
.local/guide-venv/bin/python guide/request.py こっちに来て
```

目標へ近づく方向に短く動いて再測定します。停止距離は中心間 30 cm、上限は 12 秒または 20 回です。前方がふさがったときの right と left は指定側も空いている場合に横移動します。report は停止して端末に表示しベルを鳴らします。目印の消失、通信断、進捗なしでも停止します。

検知には空のマットとの画像差を使います。床と似た色、小さい物、機体の中心から 5 cm 以内、段差、初めから置いてあった物は見落とすおそれがあります。照明や影の変化でも停止します。取り込み開始から 200 ms を超えた画像では指示を出しませんが、カメラ内部の遅延は測れません。実走の前に足を浮かせて方向と停止を確かめてください。
