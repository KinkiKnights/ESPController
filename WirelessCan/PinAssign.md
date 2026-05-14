# ピンアサイン
- UART for Debug : GPIO20,21（stdio: TX=GPIO20 のみ使用可。ビルドは `PICO_STDIO_UART_NO_RX`）
- UART for ESP : GPIO0(TX), GPIO1(RX) — **115200 8N1**。ロボット側 ESP（`robot_esp`）の UART と接続（ESP TX→本基板 RX=GP1、ESP RX←本基板 TX=GP0）
- Button1 : GPIO23
- Button2 : GPIO24
- LED_RUN : GPIO27
- LED1 : GPIO25
- LED2 : GPIO26（有効な **0x01/0x02 の 9 バイトフレーム**を 1 つ CAN 送信するたびにトグル）
- LED3(RXfromESP) : GPIO3（ESP UART でバイト受信のたびにトグル）
- LED4(Emergency) : GPIO4（**0x01** ペイロード先頭バイトの bit7 が **0**＝非常停止のとき点灯）

- HIT_IO : GPIO14（プルアップ・プルダウン不要）

# CAN マッピング（ESP シリアル 9 バイトフレーム → CAN）
`docs/WebESPシリアルフォーマット.md` に合わせ、先頭 1 バイトが種別・続く 8 バイトをデータとする。

| シリアル先頭 (種別) | CAN ID | DLC | データ |
|---------------------|--------|-----|--------|
| `0x01` コントローラ | **0x10** | 8 | ペイロード 8 バイトそのまま |
| `0x02` コマンド | **0x11** | 8 | ペイロード 8 バイトそのまま |

上記以外のバイトは再同期のため捨てる（ASCII 行が混ざる場合のスキップ用）。

# 基板詳細
HIT_IOがOFFの時はLED_RUNを1000ms周期で明滅させてください。
HIT_IOがONの時はLED_RUNを200ms周期で明滅させてください。

他の基板から情報を取得・集約して発信する基板です。

基板の生存情報を送信するため、**0x220** で **[0x10]** を1秒おきに送信します。
LED1はCANのメッセージを受信するたびに切り替わります。

ESP から解釈した各フレームは、デバッグ用に **UART TX(GPIO20)** へ CRLF 終端の 1 行で出力します（`DEBUG_PRINTF` 有効時）。

HIT_IOはプルアップ・プルダウン不要です。
