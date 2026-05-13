# espnow_bridge — セッション引継ぎメモ

最終更新: 2026-05-13（作業ツリー `c:\Users\sanjo\espnow_bridge`）

## 1. プロジェクト概要

Seeed **XIAO ESP32-C3** 向けの **PlatformIO + Arduino** による二系統構成。

| ディレクトリ | 役割 |
|---------------|------|
| `robot_esp/` | ロボット側ブリッジ: ESP-NOW でコマンド受信 → UART でロボット MCU へ転送。2 秒周期でビーコン（MAC + デバイス名）をブロードキャスト。 |
| `controller_esp/` | コントローラ側ブリッジ: USB シリアル ↔ ESP-NOW。PC からのバイト列をロボット側 ESP へ。ビーコン行をシリアルに出す。 |
| `web/controller_serial_spa.html` | **Web Serial API** の単一 HTML。Chrome/Edge、HTTPS または localhost 推奨。 |
| `docs/WebESPシリアルフォーマット.md` | PC↔コントローラ ESP のシリアル仕様（115200 固定、制御行、9 バイトバイナリフレーム）。 |

データの流れ:

`PC (Web または任意ターミナル)` —USB シリアル— `controller_esp` —ESP-NOW— `robot_esp` —UART— ロボット MCU

---

## 2. 主要ファイル一覧

```
espnow_bridge/
├── controller_esp/
│   ├── platformio.ini          # board: seeed_xiao_esp32c3, USB CDC flags
│   └── src/main.cpp            # ESP-NOW, #BRIDGE_SET_PEER:, ビーコン表示, PC バッファ転送
├── robot_esp/
│   ├── platformio.ini          # extra_scripts: prompt_device_number.py
│   ├── scripts/prompt_device_number.py
│   ├── include/robot_device_number.h   # 生成物（.gitignore）。ビルドで作成
│   └── src/main.cpp            # ビーコン RobotBeacon, UART, CmdPacket 受信
├── web/controller_serial_spa.html
├── docs/WebESPシリアルフォーマット.md
└── worker/HANDOFF.md           # 本ファイル
```

補助: `controller_esp/tools/agent_ndjson_serial.py`（デバッグ用 NDJSON キャプチャ）

---

## 3. ファームウェア仕様（要点）

### 共通

- ESP-NOW チャンネル **1**（両方 `ESPNOW_CHANNEL 1`）。
- コマンド ESP-NOW ペイロード先頭: `PKT_TYPE_CMD` = `0x43`（コントローラ → ロボット ESP の `data` に PC からのバイト列が入る）。

### robot_esp

- ビーコン: `BEACON_MAGIC 0xB0`、構造体 `RobotBeacon`（magic, mac[6], name_len, name_utf8 最大 15）。`sendBeacon()` で可変長送信。
- `include/robot_device_number.h`: `ROBOT_DEVICE_NUMBER` と `ROBOT_DEVICE_NAME`（文字列化番号）。
- UART: **TX GPIO21 / RX GPIO20**, 115200（コメント参照）。
- ビルド前: `ROBOT_DEVICE_NUMBER` 環境変数（1–9）または対話入力。生成ヘッダは `.gitignore` に含める運用。

### controller_esp

- 既定 `ROBOT_MAC` はソース直書き。動的変更用シリアル行（MCU には転送されない）:
  - `#BRIDGE_SET_PEER:AA:BB:CC:DD:EE:FF`（改行終端）
- `stripLeadingPeerLines()` がバッファ先頭の該当行を除去して `esp_now` ピア更新。成功/失敗で `[BRIDGE] OK PEER` / `ERR` をシリアル出力。
- PC バッファは無入力 **約 5 ms** でフラッシュして `sendToRobot`。
- ビーコン受信時 `[BEACON] sender=... robot_mac=... name=... len=...` をシリアル出力（Web がパース）。

---

## 4. Web SPA（`web/controller_serial_spa.html`）現状

### レイアウト

- **左列（狭）**: シリアル接続・**接続先一覧**（ビーコン由来、`[BEACON]` 正規表現で更新）・**ゲームパッド**（スロット選択 UI）。
- **右列（広）**: **送信**（コマンド 8 バイト + コントローラ入力プレビュー + 説明）・**受信**ログ（`<pre id="rxLog">`）。

### シリアル

- **115200 bps 固定**（UI のボーレート選択なし）。
- 接続先一覧で行クリック → `selectedMac` + `#BRIDGE_SET_PEER:...\n` 送信。

### ゲームパッド

- `<select>` は廃止。**OFF + スロット 0〜3** を `<button class="gp-slot-btn" data-slot="off|0..3">` グリッドでクリック選択。既定 **OFF**。
- 左パネルは各スロットの**名称（id 短縮）**と**接続中/未接続**のみ。
- 状態: `let selectedGamepadSlot = "off"`。`gamepadPickerWrap` にクリック委譲。

### コントローラ情報（0x01）

- シリアル接続中、`selectedMac` があり、かつ `selectedGamepadSlot !== "off"` で、かつ該当スロットに `getGamepads()[idx]` が存在するとき、**100 ms** 間隔の `setInterval` で `sendGamepadOnce()` → `sendFrame9(HDR_CONTROLLER, packGamepad8(gp))`。
- 各送信のあと約 **8 ms** `await`（ESP 側のパケット結合緩和）。
- `HDR_CONTROLLER = 0x01`, `HDR_COMMAND = 0x02`, `GP_STREAM_MS = 100`。

### コントローラ入力プレビュー（送信欄）

- `<div id="gpPreview" class="gp-preview">`（`<pre>` ではない）。
- 行形式（`<p class="gp-line">`）:
  - `axes[v0, v1, v2, v3]` — 左/右スティック 4 軸、`fmtAxisVal`（最大 3 桁小数）。
  - `button[0/1 × 16]` — ボタン 0–15 の押下。
  - `sendByte [8 バイト十進]` — `packGamepad8` と同一。
- OFF: グレー文言のみ。未接続: 上記をゼロ埋め + 「未接続」。

### コマンド（0x02）

- `cmd8` 入力（最大 8 文字）+「コマンドフレーム送信」→ `packCommand8Bytes` + `sendFrame9`。

### ビーコン一覧

- `STALE_MS 6000` でオレンジ、`DROP_MS 20000` で削除。`sweepTimer` 500 ms。
- 正規表現: `BEACON_RE` … `name=...` と `\s+len=` の間（`printf(" len=%u")` の先頭スペースに合わせる）。

### 削除済み機能（把握用）

- ボーレート選択、受信 16 進/テキスト LF チェック、任意テキスト送信、送信欄の「送信先 ESP-NOW」バー、ゲームパッド定期送信のチェックボックスと間隔セレクト。

---

## 5. ドキュメント `docs/WebESPシリアルフォーマット.md`

- 物理層 115200 8N1 固定。
- `#BRIDGE_SET_PEER:...` 制御行。
- 9 バイトフレーム: `0x01` ゲームパッド 8 バイトレイアウト、`0x02` コマンド 8 バイト。
- 参考実装として **クリックでスロット選択**、**OFF で 0x01 送信なし**、**100 ms**、既定 OFF を記載。

---

## 6. ビルド・フラッシュ

```powershell
cd c:\Users\sanjo\espnow_bridge\robot_esp
$env:ROBOT_DEVICE_NUMBER = "3"   # 非対話
pio run

cd c:\Users\sanjo\espnow_bridge\controller_esp
pio run
```

コントローラ初回: `ROBOT_MAC` を `controller_esp/src/main.cpp` で実機に合わせるか、Web/シリアルから `#BRIDGE_SET_PEER:` で切替。

---

## 7. 既知の注意・未検証

- Web Serial は **Chromium 系**のみ。`file://` では環境により制限あり → **ローカル HTTP** 推奨。
- `controller_esp` に残る `agentLog` / `AGENT_ROM_LOG`（NDJSON 風）は開発用。本番不要なら整理可。
- ロボット MCU 側プロトコル（9 バイト解釈）は **本リポジトリ外**（MCU ファーム任せ）。
- ワークスペースは **単一 git ではない**履歴あり（ユーザー環境による）。

---

## 8. 次セッションで触りそうな拡張案

- ロボット MCU 側の受信サンプルやテストハーネス。
- `controller_serial_spa.html` の a11y（`aria-pressed` 等）強化。
- ビーコン以外のフィルタや複数ロボット同時操作 UI。
- `docs` と実装の `button` / `buttons` 表記の統一（仕様書は `0x01` 節で「ボタン」と説明）。

---

## 9. ユーザー設定メモ

- 応答は **日本語**希望（Cursor ユーザールール）。
- 実装は必要最小限の変更を好む。不要な README 量産は避ける。

以上。
