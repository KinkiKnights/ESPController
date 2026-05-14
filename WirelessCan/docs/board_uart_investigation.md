# GPIO40番台のUARTが読めない問題 — ボード定義の調査

## 結論

**QFN80向け自作ボード定義（`rp2350_80pin.h`）が直接の原因である可能性は低い**が、次の点を確認・強化すると安全です。

- ボードヘッダが確実に適用されているか
- `NUM_BANK0_GPIOS` が 48 として扱われているか
- CMake の設定順序

---

## 1. ボード定義でやっていること

| 項目 | 内容 |
|------|------|
| `PICO_RP2350A 0` | RP2350B（48 GPIO）として扱う。SDK の `platform_defs.h` はこれで `NUM_BANK0_GPIOS=48` にしている想定。 |
| その他 | UART/LED/I2C/SPI のデフォルトピンは `#ifndef` で上書き可能。 |

GPIO41/45 を使うには **48 GPIO が有効** である必要があります。`PICO_RP2350A 0` が効いていれば、理論上は 40 番台も有効です。

---

## 2. 考えられる問題パターン

### A. ボードヘッダが効いていない

- **原因**: `PICO_BOARD_HEADER_DIRS` の設定タイミングやパスで、カスタムボードが読まれていない。
- **結果**: 別ボード（例: pico2）の定義が使われ、`PICO_RP2350A` が 1 のまま → `NUM_BANK0_GPIOS=30` → GPIO41/45 は「範囲外」になり、アサートや不正動作の原因になり得る。
- **対策**: 「3. 確認方法」のコンパイル時チェックで、ボードが適用されているか確認する。

### B. CMake の順序（SDK 2.0 以降）

- **事実**: `PICO_BOARD_HEADER_DIRS` は **`include(pico_sdk_import.cmake)` より前** に設定する必要がある（SDK の Issue #1789 等）。
- **現状**: 当プロジェクトの CMakeLists では `set(PICO_BOARD)` / `set(PICO_BOARD_HEADER_DIRS)` のあとで `include(pico_sdk_import.cmake)` しているので、順序は正しい。

### C. pico_board_cmake_set がパースされない（カスタムディレクトリの既知の挙動）

- **事実**: カスタムディレクトリのボードヘッダでは、`pico_board_cmake_set` 等の CMake 用ディレクティブがパースされない場合がある（Issue #2112）。
- **影響**: `PICO_PLATFORM` などが CMake 側で期待どおりにならない可能性はあるが、**C の `#define PICO_RP2350A 0` はヘッダが include されていれば有効**。UART が読めない原因が「GPIO 数 30 のまま」なら、ヘッダ未適用の可能性が高い。

### D. UART の要因（ボード定義以外）

- GPIO41/45 は **`GPIO_FUNC_UART_AUX`** が必要（通常の `GPIO_FUNC_UART` では駆動しない可能性）。
- アプリ側で `gpio_set_function(41 or 45, GPIO_FUNC_UART_AUX)` と `uart_init` の順序・割り当てが誤っていると読めない。
- stdio と UART1 の二重利用（同じ UART を getchar と uart_getc の両方で読む）で、1 文字だけ取れて以降取れない現象もあり得る。

---

## 3. 確認方法

### コンパイル時にボードが効いているか確認する

`main.cpp` の先頭（`#include` の直後）に以下を入れてビルドする:

```c
#if defined(PICO_RP2350A) && (PICO_RP2350A != 0)
#error "Board header may not be applied: PICO_RP2350A should be 0 for QFN80 (48 GPIO). Check PICO_BOARD and PICO_BOARD_HEADER_DIRS."
#endif
```

- この `#error` が出る → ボードヘッダが効いていないか、別ボードが使われている。
- 出ない → `PICO_RP2350A 0` は適用されている。

### 実行時に GPIO 数を確認する（任意）

`NUM_BANK0_GPIOS` を表示するコードを一時的に入れ、実機で 48 になっているか確認する（SDK がこの名前を公開していれば）。

---

## 4. ボード定義の強化案

SDK が `NUM_BANK0_GPIOS` を `#ifndef` で上書き可能にしている場合、ボードヘッダで **明示的に 48 を定義** すると安心です。`boards/rp2350_80pin.h` の「48 GPIO」のコメント直下に、次のいずれかを追加します。

```c
// 48 GPIO を明示（SDK が上書き可能な場合のみ。無効ならコメントアウト）
#ifndef NUM_BANK0_GPIOS
#define NUM_BANK0_GPIOS 48
#endif
```

- ビルドが通れば、その SDK では上書き可能。
- 重複定義でエラーになる場合は、SDK が既に platform 側で定義しているので削除する。

---

## 5. 事象: GPIO17 では読めるが GPIO45 では読めない

**GPIO17 で UART が読め、40 番台（41/45）で読めない**場合、SDK が 48 GPIO としてビルドされていない（`NUM_BANK0_GPIOS=30` のまま）可能性が高い。

- カスタムボードの `pico_board_cmake_set` が CMake にパースされず、`PICO_RP2350A=0` がコンパイル時に渡っていない。
- その結果、SDK 内部で GPIO 数が 30 のままになり、40 番台のピンが無効扱いになる。

**対応（実施済み）**  
- **CMakeLists.txt** で `target_compile_definitions(FWProgram PRIVATE PICO_RP2350A=0)` を追加し、全ソースで 48 GPIO になるようにした。  
- **boards/rp2350_80pin.h** で `#ifndef NUM_BANK0_GPIOS` のときのみ `#define NUM_BANK0_GPIOS 48` を追加した。

これで 40 番台の UART（例: CTRL_UART_RX を再び GPIO45 にした場合）が読めるか再確認を推奨する。

---

## 6. まとめ

| 項目 | 判定 |
|------|------|
| ボード定義の内容（PICO_RP2350A 0） | 正しく、48 GPIO 用として妥当。 |
| 問題の原因 | カスタムボードの CMake ディレクティブが効かず、`PICO_RP2350A=0` がビルドに渡っていなかった可能性が高い。 |
| 推奨 | CMakeLists で `PICO_RP2350A=0` を明示。必要ならボードヘッダで `NUM_BANK0_GPIOS 48` を定義。 |
