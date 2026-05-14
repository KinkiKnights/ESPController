/*
 * RP2350 QFN-80 (48 GPIO) 用カスタムボード定義
 * Core2026Interface 基板用。
 * pico2 (RP2350A 30pin) と異なり PICO_RP2350A=0 とし、GPIO30-47 を使用可能にする。
 */
#ifndef _BOARDS_RP2350_80PIN_H
#define _BOARDS_RP2350_80PIN_H

pico_board_cmake_set(PICO_PLATFORM, rp2350)

// --- RP2350 QFN-80: 48 GPIO (GPIO0-47) を使用可能にする ---
#define PICO_RP2350A 0
// SDK が #ifndef で上書き可能にしている場合、48 を明示して GPIO40 番台を有効にする。
#ifndef NUM_BANK0_GPIOS
#define NUM_BANK0_GPIOS 48
#endif

// --- UART (CMakeLists で GPIO20 等に上書き可能) ---
// stdio の UART 受信を使わない場合は CMake で PICO_STDIO_UART_NO_RX=1 を定義する
// （PICO_DEFAULT_UART_RX_PIN を定義しないと SDK が TX のみで stdio UART を初期化する）
#ifndef PICO_DEFAULT_UART
#define PICO_DEFAULT_UART 0
#endif
#ifndef PICO_DEFAULT_UART_TX_PIN
#define PICO_DEFAULT_UART_TX_PIN 0
#endif
#ifndef PICO_STDIO_UART_NO_RX
#ifndef PICO_DEFAULT_UART_RX_PIN
#define PICO_DEFAULT_UART_RX_PIN 1
#endif
#endif

// --- LED ---
#ifndef PICO_DEFAULT_LED_PIN
#define PICO_DEFAULT_LED_PIN 25
#endif

// --- I2C ---
#ifndef PICO_DEFAULT_I2C
#define PICO_DEFAULT_I2C 0
#endif
#ifndef PICO_DEFAULT_I2C_SDA_PIN
#define PICO_DEFAULT_I2C_SDA_PIN 4
#endif
#ifndef PICO_DEFAULT_I2C_SCL_PIN
#define PICO_DEFAULT_I2C_SCL_PIN 5
#endif

// --- SPI ---
#ifndef PICO_DEFAULT_SPI
#define PICO_DEFAULT_SPI 0
#endif
#ifndef PICO_DEFAULT_SPI_SCK_PIN
#define PICO_DEFAULT_SPI_SCK_PIN 18
#endif
#ifndef PICO_DEFAULT_SPI_TX_PIN
#define PICO_DEFAULT_SPI_TX_PIN 19
#endif
#ifndef PICO_DEFAULT_SPI_RX_PIN
#define PICO_DEFAULT_SPI_RX_PIN 16
#endif
#ifndef PICO_DEFAULT_SPI_CSN_PIN
#define PICO_DEFAULT_SPI_CSN_PIN 17
#endif

// --- FLASH ---
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1
#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif
pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (4 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (4 * 1024 * 1024)
#endif

#ifndef PICO_VBUS_PIN
#define PICO_VBUS_PIN 24
#endif
#ifndef PICO_VSYS_PIN
#define PICO_VSYS_PIN 29
#endif

pico_board_cmake_set_default(PICO_RP2350_A2_SUPPORTED, 1)
#ifndef PICO_RP2350_A2_SUPPORTED
#define PICO_RP2350_A2_SUPPORTED 1
#endif

#endif
