# うりぼっとを BugC2 と StickC Plus2 で動かす

[BugC2 K033-C](https://docs.m5stack.com/en/app/BugC2) に付属する [StickC Plus2](https://docs.m5stack.com/en/core/StickC-Plus2) と Cardputer ADV の組み合わせです。手動操縦は 2 台の間で直接通信します。PC、CoreS3、Wi-Fi ルーターは不要です。[PC のブラウザで操縦](pc.md)する場合は Cardputer を USB でつなぎます。

## 最初の操作

初回は電源を切り、USB を外して裏面を確認します。[開封時の写真](https://ameblo.jp/shuuchan-52/entry-12849650037.html)のように、青い電池の端とホルダーの金属端子の間に薄い絶縁シートが挟まっていれば、つまみを指で引き抜きます。青い電池の外装と[脚のバネの透明な保護フィルム](https://docs.m5stack.com/ja/app/BugC2)は外さず、シートが見当たらない場合や抵抗が強い場合も無理に引きません。

初回の動作確認では、台座の電源をすぐに切れる位置で機体を浮かせ、脚が手や床に触れないようにします。

1. Joystick2 を Cardputer の Grove に挿して起動し、Stick と台座の電源を入れます。
2. スティックを中央に戻し、キーとボタンを離します。Cardputer に **LOCKED** が出たら Stick に **Remote** と **Pad OK** が出ていることを確認します。Auto と出たら A を短く押して Remote に戻します。
3. Stick の前面の **A を 1 秒長押し**します。READY になったらジョイスティックを倒します。1 回で最長 0.25 秒動きます。次の入力の前に一度中央に戻します。
4. **Stick の側面の B** で停止します。Cardputer のスティック押し込み、Space、X でも停止します。再開は手順 2 からです。

台座への配線が外れると、モーターに停止を伝えられない場合があります。止まらないときは台座の電源を切ってください。Auto は 1 回の前進と旋回の試験です。障害物検知を使う場合は [固定カメラと目印による誘導](control.md) が別途必要です。

| Stick または Cardputer の表示 | 確認すること |
| --- | --- |
| NO BASE | 台座の電源、差し込み、充電。I²C の 0x38 が応答していません。 |
| NO PAD | Cardputer で ControlPad が動いているか、同じペアでビルドしたか確認します。 |
| STOP | スティックとキーを離します。Stick から停止の返信が届くと LOCKED に変わります。 |
| LOCKED | 走行許可を待っています。Remote と Pad OK を確認して A を長押しします。 |
| PREVIEW | モーターへの出力は無効です。 |
| 数字と V | 台座の電圧の概算です。Stick 本体の電池とは別です。 |

押し込みは緊急停止です。停止後は Stick がロックと出力ゼロを返したときだけ Cardputer が中立を送ります。中央に戻すだけでは走り出しません。前面の A を長押しすると操作を再開できます。従来の R キーで送信側の停止を解除する操作も使えます。Stick 側の A はどちらの場合も必要です。

## 脚が回っても進まないとき

台座の充電と電池端子の絶縁シート、4 本の脚先のシリコンパッドを確認します。最初は平らで硬い床で、ケーブルの引っ掛かりがない状態で試します。

Stick に **READY と P40** が出る版は出力を変更できます。スティックを中央に戻しキーを離した状態で、Stick 前面の A を短く押すと P40 → P50 → P75 → P40 の順に切り替わります。数値はモーターへの指令値で、実測速度ではありません。まず P40 を試し、必要なときだけ一段ずつ上げます。停止ロックで P40 に戻ります。PC の一歩にも同じ設定が適用されます。Auto は常に 40 です。

LOCKED のときに A を短く押すと Auto と Remote が切り替わります。出力の変更は READY で行ってください。READY に P 表示がない旧版は 40 固定です。

## 入力と受信の切り分け

`task guide:setup` を済ませた PC で Cardputer のみ USB 接続し、`task pad:status -- --seconds 30` を実行します。Stick の USB ポートは開きません。PC の操作画面を閉じて 3 秒待ち、誘導ツールも終了させてから実行します。入力と Stick 出力が別々に出るので、スティックの向き、停止ロック、無線の返信を確認できます。出力は Stick が指示した方向で、実際の移動量は測っていません。

## 時計との切り替え

機体を停止させて Stick 本体の USB-C を PC につなぎます。台座の USB-C は充電用です。保存済みのこの機体では、次のコマンドで起動先を切り替えられます。

```sh
task plus2:clock:run
task plus2:pilot:run
```

時計は OTA0 の 0x10000 に残ります。BugPilot は OTA1 の 0x150000 に収まる場合だけ書き込みます。起動選択は 0xF000 の 1 セクターを使い、0xE000 の時計用の起動情報は残します。機体と保存データの照合に失敗したら書き込みを中止します。

## 開発と再導入

このインストーラーは手元の WristClock が動いている 8 MiB の Plus2 と、その区画表に限定しています。新品や別の構成では適合しない場合があります。Plus2 の全体バックアップがすでにある場合は使い回してください。別の PC へ移すときは非公開の .local/backups/plus2、.local/plus2/installed.json、.local/radio.key を保護してください。

```sh
task plus2:backup:run
task plus2:build
task plus2:preview:run
task plus2:link
task plus2:pilot:run
task plus2:link
```

確認版で先に電波と台座を確認します。link は両方の USB を接続したまま停止中に行います。USB ポートを開くと Plus2 が再起動します。受信数が増え、Cardputer にも返信があることを 8 回調べます。Cardputer 側は [ControlPad](control.md) と同じペア設定を使います。

## 配線と電圧

K033-C の回路図 P6 で G0 は SDA、G26 は SCL、G36 は赤外線受信です。台座の [モーターと ADC のレジスター](https://github.com/m5stack/M5Hat-BugC/blob/master/src/M5HatBugC.h) は 0x00 と 0x30。ADC はモーター停止時に読み、12 ビットの値から R10 と R12 の比を使って電圧を見積もります。赤外線受信部で前方の距離を測る機能はありません。
