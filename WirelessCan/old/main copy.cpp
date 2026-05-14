#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/gpio.h"
#include "hardware/uart.h"
#include "subCore.hpp"

// UART1: TX = GPIO20（PinAssign.md, stdio UART）
#define STDIO_UART_TX_PIN 20
#define STDIO_UART_RX_PIN 21
#define STDIO_UART_BAUD   115200

// ピン定義（PinAssign.md）
#define BUTTON1_PIN       23
#define BUTTON2_PIN       24
#define LED_RUN_PIN       27
#define LED1_PIN          25
#define LED2_PIN          26
#define HIT_IO_PIN        43
#define HP_UART_RX_PIN    41
#define CTRL_UART_RX_PIN  45

// LED1 / LED2 の状態
static bool led1_state = false;
static bool led2_state = false;

static void gpio_init_all(void) {
    // ボタン（プルアップ）
    gpio_init(BUTTON1_PIN);
    gpio_set_dir(BUTTON1_PIN, GPIO_IN);
    gpio_pull_up(BUTTON1_PIN);

    gpio_init(BUTTON2_PIN);
    gpio_set_dir(BUTTON2_PIN, GPIO_IN);
    gpio_pull_up(BUTTON2_PIN);

    // HIT_IO（プルアップ・プルダウン不要）
    gpio_init(HIT_IO_PIN);
    gpio_set_dir(HIT_IO_PIN, GPIO_IN);

    // HP_UART_RX / CTRL_UART_RX は UART RX ピンとして使用（RP2350: UART_AUX 機能）
    uart_init(uart1, STDIO_UART_BAUD);
    uart_init(uart0, STDIO_UART_BAUD);
    gpio_set_function(HP_UART_RX_PIN, GPIO_FUNC_UART_AUX);   // UART1 RX
    gpio_set_function(CTRL_UART_RX_PIN, GPIO_FUNC_UART_AUX); // UART0 RX
    uart_set_format(uart1, 8, 1, UART_PARITY_NONE);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
    uart_set_fifo_enabled(uart1, true);
    uart_set_fifo_enabled(uart0, true);

    // LED 出力
    gpio_init(LED_RUN_PIN);
    gpio_set_dir(LED_RUN_PIN, GPIO_OUT);
    gpio_init(LED1_PIN);
    gpio_set_dir(LED1_PIN, GPIO_OUT);
    gpio_init(LED2_PIN);
    gpio_set_dir(LED2_PIN, GPIO_OUT);

    // 初期状態は消灯
    gpio_put(LED_RUN_PIN, 0);
    gpio_put(LED1_PIN, 0);
    gpio_put(LED2_PIN, 0);
}

int main() {
    stdio_init_all();
    initSubCore();

    gpio_init_all();

    printf("Core2026Interface: CAN aggregator / UART bridge\n\n");

    can_frame msg;
    absolute_time_t last_can_sec = get_absolute_time();
    absolute_time_t last_led_run_toggle = get_absolute_time();

    while (true) {
        absolute_time_t now = get_absolute_time();

        // HIT_IO に応じて LED_RUN の周期を変更
        // HIT_IO=OFF → 1000ms 周期、HIT_IO=ON → 200ms 周期
        bool hit_level = gpio_get(HIT_IO_PIN);
        uint32_t led_run_period_ms = hit_level ? 200 : 1000;

        if (absolute_time_diff_us(last_led_run_toggle, now) >= (int64_t)led_run_period_ms * 1000) {
            last_led_run_toggle = now;
            gpio_put(LED_RUN_PIN, gpio_get(LED_RUN_PIN) ? 0 : 1);
        }

        // CAN 受信: 受信するたびに LED1 トグル & 受信内容を UART に出力
        while (canBufferRx.getMsg(&msg)) {
            led1_state = !led1_state;
            gpio_put(LED1_PIN, led1_state ? 1 : 0);

            // 受信した CAN メッセージを UART 出力（人間が読める形）
            printf("CAN RX: ID=0x%03x DLC=%d DATA=", msg.can_id, msg.can_dlc);
            for (int i = 0; i < msg.can_dlc; i++) {
                printf("%02x ", msg.data[i]);
            }
            printf("\r\n");
        }

        // HP_UART_RX (UART1 AUX RX, GPIO41) 受信: 受信バイトを printf で表示し、LED2 をトグル
        if (uart_is_readable(uart1)) {
            led2_state = !led2_state;
            gpio_put(LED2_PIN, led2_state ? 1 : 0);
            while (uart_is_readable(uart1)) {
                uint8_t c = uart_getc(uart1);
                printf("HP_UART RX: 0x%02x", c);
                if (c >= 0x20 && c <= 0x7e) {
                    printf(" '%c'", c);
                }
                printf("\r\n");
            }
        }

        // CTRL_UART_RX (UART0 RX, GPIO45) 受信: 受信バイトを printf で表示し、LED2 をトグル
        while (uart_is_readable(uart0)) {
            uint8_t c = uart_getc(uart0);
            led2_state = !led2_state;
            gpio_put(LED2_PIN, led2_state ? 1 : 0);

            printf("CTRL_UART RX: 0x%02x", c);
            if (c >= 0x20 && c <= 0x7e) {
                printf(" '%c'", c);
            }
            printf("\r\n");
        }

        // 1秒ごとに生存情報送信: CAN ID 0x220, データ[0] = 0x10
        if (absolute_time_diff_us(last_can_sec, now) >= 1000000) {
            last_can_sec = now;
            msg.can_id  = 0x220;
            msg.can_dlc = 1;
            msg.data[0] = 0x10;
            canBufferTx.putMsg(&msg);
        }

        sleep_ms(5);
    }
    return 0;
}
