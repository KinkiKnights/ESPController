# 80ピン基板（RP2350B）での GPIO41 / GPIO43 / GPIO45 について

## 原因

- **PICO_BOARD pico2** は **RP2350A（QFN-60・30 GPIO）** 用のため、SDK の `NUM_BANK0_GPIOS` が **30** になる。
- この状態では **GPIO30〜47 は存在しない** とみなされ、`gpio_get()` 等で正しく読めない／アサートで止まる可能性がある。
- データシート上、**RP2350B（QFN-80）** は **48 GPIO（0〜47）** を持つ。

## 対応内容

1. **カスタムボード `rp2350_80pin` を追加**
   - `boards/rp2350_80pin.h` で **PICO_RP2350A = 0** とし、**NUM_BANK0_GPIOS = 48** になるようにした。
   - これで GPIO41（HP_UART_RX）, GPIO43（HIT_IO）, GPIO45（CTRL_UART_RX）が有効になる。

2. **CMakeLists.txt**
   - `PICO_BOARD` を **pico2** から **rp2350_80pin** に変更。
   - カスタムボードヘッダを探すために `PICO_BOARD_HEADER_DIRS` に `boards` を指定。

3. **main.cpp**
   - HIT_IO を PinAssign.md どおり **GPIO43** に統一。
   - 表示を「GPIO41」固定から「GPIO43(HIT_IO)」に修正。

## 参照（SDK）

- `platform_defs.h`（RP2350）: `PICO_RP2350A` のとき `NUM_BANK0_GPIOS=30`、そうでなければ `48`。
- `hardware_gpio.h`: `gpio_get(gpio)` は 32 以上で `sio_hw->gpio_hi_in` を参照（`NUM_BANK0_GPIOS > 32` のとき）。
- `check_gpio_param(gpio)` で `gpio >= NUM_BANK0_GPIOS` の場合はアサート。

## ビルドの注意

- 実際の基板が **QFN-60（30pin）** の場合は、`PICO_BOARD` を **pico2** に戻す必要がある。
- **QFN-80（80pin）** 基板の場合は、必ず **rp2350_80pin** を使用すること。
