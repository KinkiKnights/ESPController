/**
 * RP2350 — ロボット側 ESP の UART 出力を CAN にブリッジするファームウェア
 *
 * ESP (robot_esp) は PC からのバイナリをそのまま Serial1 に流す。
 *   種別 1B + ペイロード 8B = 9B / フレーム（docs/WebESPシリアルフォーマット.md）
 *   0x01 → CAN ID 0x10（コントローラ情報）、0x02 → CAN ID 0x11（コマンド）
 *
 * PinAssign.md 準拠:
 *   Debug UART TX: GPIO20 (stdio printf)
 *   ESP UART:      GPIO0 TX / GPIO1 RX（115200 8N1、robot_esp と一致）
 *   LED_RUN 27, LED1 25, LED2 26, LED3(RX) 3, LED4(Emergency) 4
 *   Button 23/24, HIT_IO 14
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/uart.h"
#include "subCore.hpp"

#define DEBUG_PRINTF

/* PinAssign.md */
#define BUTTON1_PIN        23
#define BUTTON2_PIN        24
#define LED_RUN_PIN        27
#define LED1_PIN           25
#define LED2_PIN           26
#define LED_ESP_RX_PIN     3   /* LED3: ESP 受信でトグル */
#define LED_EMERG_PIN      4   /* LED4: 非常停止時点灯（0x01 ペイロード先頭 bit7==0） */
#define HIT_IO_PIN         14

/* ESP 用 UART0: GP0=TX(ESP側RXへ), GP1=RX(ESP側TXから) — robot_esp は TX21/RX20 へ配線 */
#define ESP_UART           uart0
#define ESP_UART_TX_PIN    0
#define ESP_UART_RX_PIN    1
#define ESP_UART_BAUD      115200

#define ESP_HDR_CONTROLLER 0x01u
#define ESP_HDR_COMMAND    0x02u

#define CAN_ID_CONTROLLER  0x10u
#define CAN_ID_COMMAND     0x11u
#define CAN_ID_HEARTBEAT   0x220u

#define ESP_UART_RING_SIZE 512
static uint8_t esp_uart_ring[ESP_UART_RING_SIZE];
static volatile uint32_t esp_ring_w;
static volatile uint32_t esp_ring_r;
static volatile uint32_t esp_ring_overflows;

static bool esp_uart_ring_push(uint8_t c) {
    uint32_t w = esp_ring_w;
    uint32_t r = esp_ring_r;
    uint32_t next = (w + 1u) % ESP_UART_RING_SIZE;
    if (next == r) {
        esp_ring_overflows++;
        return false;
    }
    esp_uart_ring[w] = c;
    esp_ring_w = next;
    return true;
}

static bool esp_uart_ring_pop(uint8_t *c) {
    uint32_t w = esp_ring_w;
    uint32_t r = esp_ring_r;
    if (r == w)
        return false;
    *c = esp_uart_ring[r];
    esp_ring_r = (r + 1u) % ESP_UART_RING_SIZE;
    return true;
}

static void esp_uart_irq_handler(void) {
    while (uart_is_readable(ESP_UART)) {
        uint8_t b = (uint8_t)uart_getc(ESP_UART);
        (void)esp_uart_ring_push(b);
        gpio_xor_mask(1u << LED_ESP_RX_PIN);
    }
}

/* 9 バイトフレーム組み立て用（リングからのバイト列を連結） */
#define PARSE_BUF_MAX 384
static uint8_t parse_buf[PARSE_BUF_MAX];
static size_t parse_len;

static bool led2_state;

static void esp_send_can_from_frame(const uint8_t hdr, const uint8_t payload[8]) {
    can_frame msg;
    memset(&msg, 0, sizeof(msg));
    if (hdr == ESP_HDR_CONTROLLER) {
        msg.can_id = CAN_ID_CONTROLLER;
    } else if (hdr == ESP_HDR_COMMAND) {
        msg.can_id = CAN_ID_COMMAND;
    } else {
        return;
    }
    msg.can_dlc = 8;
    memcpy(msg.data, payload, 8);
    (void)canBufferTx.putMsg(&msg);

    /* 0x01: メタ先頭バイト bit7 — 1=通常 0=非常停止 → LED4 は非常停止で ON */
    if (hdr == ESP_HDR_CONTROLLER) {
        bool normal = (payload[0] & 0x80u) != 0;
        gpio_put(LED_EMERG_PIN, normal ? 0 : 1);
    }

    led2_state = !led2_state;
    gpio_put(LED2_PIN, led2_state ? 1 : 0);

#ifdef DEBUG_PRINTF
    printf("ESP->CAN id=0x%03lx dlc=8", (unsigned long)msg.can_id);
    for (int i = 0; i < 8; i++)
        printf(" %02x", payload[i]);
    printf("\r\n");
#endif
}

/** パースバッファから 0x01/0x02 始まりの 9 バイトを探して CAN 送信・UART1 ログ */
static void esp_drain_and_parse(void) {
    uint8_t c;
    while (esp_uart_ring_pop(&c)) {
        if (parse_len >= PARSE_BUF_MAX) {
            const size_t drop = PARSE_BUF_MAX / 2;
            memmove(parse_buf, parse_buf + drop, parse_len - drop);
            parse_len -= drop;
        }
        parse_buf[parse_len++] = c;
    }

    while (parse_len >= 9u) {
        uint8_t h = parse_buf[0];
        if (h == ESP_HDR_CONTROLLER || h == ESP_HDR_COMMAND) {
            esp_send_can_from_frame(h, parse_buf + 1);
            memmove(parse_buf, parse_buf + 9, parse_len - 9);
            parse_len -= 9u;
        } else {
            /* 再同期: 先頭 1 バイト捨て */
            memmove(parse_buf, parse_buf + 1, parse_len - 1);
            parse_len -= 1u;
        }
    }
}

static void gpio_init_all(void) {
    gpio_init(BUTTON1_PIN);
    gpio_set_dir(BUTTON1_PIN, GPIO_IN);
    gpio_pull_up(BUTTON1_PIN);

    gpio_init(BUTTON2_PIN);
    gpio_set_dir(BUTTON2_PIN, GPIO_IN);
    gpio_pull_up(BUTTON2_PIN);

    gpio_init(HIT_IO_PIN);
    gpio_set_dir(HIT_IO_PIN, GPIO_IN);

    gpio_init(LED_RUN_PIN);
    gpio_set_dir(LED_RUN_PIN, GPIO_OUT);
    gpio_init(LED1_PIN);
    gpio_set_dir(LED1_PIN, GPIO_OUT);
    gpio_init(LED2_PIN);
    gpio_set_dir(LED2_PIN, GPIO_OUT);
    gpio_init(LED_ESP_RX_PIN);
    gpio_set_dir(LED_ESP_RX_PIN, GPIO_OUT);
    gpio_init(LED_EMERG_PIN);
    gpio_set_dir(LED_EMERG_PIN, GPIO_OUT);

    gpio_put(LED_RUN_PIN, 0);
    gpio_put(LED1_PIN, 0);
    gpio_put(LED2_PIN, 0);
    gpio_put(LED_ESP_RX_PIN, 0);
    gpio_put(LED_EMERG_PIN, 0);

    /* ESP UART */
    gpio_set_function(ESP_UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(ESP_UART_RX_PIN, GPIO_FUNC_UART);
    uart_init(ESP_UART, ESP_UART_BAUD);
    uart_set_format(ESP_UART, 8, 1, UART_PARITY_NONE);
    uart_set_fifo_enabled(ESP_UART, true);
    irq_set_exclusive_handler(UART_IRQ_NUM(ESP_UART), esp_uart_irq_handler);
    irq_set_enabled(UART_IRQ_NUM(ESP_UART), true);
    uart_set_irqs_enabled(ESP_UART, true, false);
}

int main(void) {
    stdio_init_all();
    initSubCore();

    gpio_init_all();

    parse_len = 0;
    led2_state = false;

    printf("WirelessCAN: ESP UART (GP0/1) %u baud -> CAN 0x%02x / 0x%02x, heartbeat 0x%03x\r\n",
           (unsigned)ESP_UART_BAUD,
           (unsigned)CAN_ID_CONTROLLER,
           (unsigned)CAN_ID_COMMAND,
           (unsigned)CAN_ID_HEARTBEAT);

    absolute_time_t last_can_sec = get_absolute_time();
    absolute_time_t last_led_run_toggle = get_absolute_time();
    can_frame msg;

    while (true) {
        absolute_time_t now = get_absolute_time();

        bool hit_level = gpio_get(HIT_IO_PIN);
        uint32_t led_run_period_ms = hit_level ? 200u : 1000u;
        if (absolute_time_diff_us(last_led_run_toggle, now) >= (int64_t)led_run_period_ms * 1000) {
            last_led_run_toggle = now;
            gpio_put(LED_RUN_PIN, gpio_get(LED_RUN_PIN) ? 0 : 1);
        }

        while (canBufferRx.getMsg(&msg)) {
            static bool led1_state = false;
            led1_state = !led1_state;
            gpio_put(LED1_PIN, led1_state ? 1 : 0);
        }

        esp_drain_and_parse();

        if (absolute_time_diff_us(last_can_sec, now) >= 1000000) {
            last_can_sec = now;
            memset(&msg, 0, sizeof(msg));
            msg.can_id  = CAN_ID_HEARTBEAT;
            msg.can_dlc = 1;
            msg.data[0] = 0x10;
            (void)canBufferTx.putMsg(&msg);
#ifdef DEBUG_PRINTF
            printf("HB CAN 0x%03x [10]\r\n", (unsigned)CAN_ID_HEARTBEAT);
#endif
        }

        sleep_ms(2);
    }
}
