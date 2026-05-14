/**
 * ESP-NOW Bridge - Robot Side (ロボット側・受信専用)
 * XIAO ESP32-C3
 *
 * - コントローラからの ESP-NOW (コマンド) を受信し、ロボット MCU へ UART で転送するのみ
 * - ロボット MCU → コントローラ方向の ESP-NOW 送信は行わない
 * - 2 秒ごとに自機の MAC とデバイス番号 1〜9 (ビルド時設定) をブロードキャスト
 *
 * ビルド時 scripts/prompt_device_number.py が入力を求め、
 *   include/robot_device_number.h に ROBOT_DEVICE_NUMBER を定義。
 *   非対話は環境変数 ROBOT_DEVICE_NUMBER。
 *
 * ピン (XIAO ESP32-C3 に合わせる。43/44 は S3 系のみで C3 では無効):
 *   GPIO21 TX (D6) / GPIO20 RX (D7) : ロボット MCU へ UART (RX は未使用でも begin に有効 GPIO が必要)
 *   GPIO5 / GPIO6          : ESP-NOW 受信・ビーコン送信の LED インジケータ
 *   GPIO3                  : MAC 表示 (GND に落とす)
 */

#include <cstring>

#include <esp_now.h>
#include <esp_wifi.h>
#include <WiFi.h>

#include <robot_device_number.h>

// ========== 設定 ==========
#define ROBOT_UART_RX   20  // D7 — C3 では GPIO は 0〜21 程度 (43/44 は不可)
#define ROBOT_UART_TX   21  // D6
#define ROBOT_UART_BAUD 115200

#define LED_RX          5
#define LED_TX          6
#define CONFIG_PIN      3

#define ESPNOW_CHANNEL  12
#define MAX_CMD_DATA    240
#define INTER_PKT_GAP_MS 5
#define LED_ON_MS       80

#define BEACON_INTERVAL_MS 2000
#define BEACON_MAGIC       0xB0

static const uint8_t kBroadcastMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

#define PKT_TYPE_CMD 0x43

typedef struct __attribute__((packed)) {
    uint8_t type;
    uint8_t len;
    uint8_t data[MAX_CMD_DATA];
} CmdPacket;

/** ビーキャストペイロード: magic + mac[6] + name UTF-8 (len バイト、最大15) */
typedef struct __attribute__((packed)) {
    uint8_t magic;
    uint8_t mac[6];
    uint8_t name_len;
    uint8_t name_utf8[15];
} RobotBeacon;

static uint8_t beaconMacCopy[6];
static unsigned long rxLedOffAt = 0;
static unsigned long txLedOffAt = 0;
static unsigned long lastBeaconMs = 0;

/*====================================
    LED 制御
====================================*/
inline void ledOn(int pin, unsigned long &offAt) {
    digitalWrite(pin, HIGH);
    offAt = millis() + LED_ON_MS;
}

void updateLeds() {
    unsigned long now = millis();
    if (rxLedOffAt && now >= rxLedOffAt) {
        digitalWrite(LED_RX, LOW);
        rxLedOffAt = 0;
    }
    if (txLedOffAt && now >= txLedOffAt) {
        digitalWrite(LED_TX, LOW);
        txLedOffAt = 0;
    }
}

/*====================================
    ESP-NOW コールバック
====================================*/
void onSent(const uint8_t *mac, esp_now_send_status_t status) {
    (void)mac;
    if (status == ESP_NOW_SEND_SUCCESS) {
        ledOn(LED_TX, txLedOffAt);
    }
}

void onRecv(const uint8_t *mac_addr, const uint8_t *data, int len) {
    (void)mac_addr;
    if (len < 2) return;
    const CmdPacket *pkt = (const CmdPacket *)data;
    if (pkt->type == PKT_TYPE_CMD
        && pkt->len > 0
        && pkt->len <= MAX_CMD_DATA
        && pkt->len <= (len - 2)) {
        ledOn(LED_RX, rxLedOffAt);
        Serial1.write(pkt->data, pkt->len);
    }
}

/*====================================
    ビーコン送信
====================================*/
void sendBeacon() {
    RobotBeacon b;
    b.magic = BEACON_MAGIC;
    memcpy(b.mac, beaconMacCopy, 6);

    const char *name = ROBOT_DEVICE_NAME;
    size_t nl = strlen(name);
    if (nl > sizeof(b.name_utf8)) {
        nl = sizeof(b.name_utf8);
    }
    b.name_len = (uint8_t)nl;
    memcpy(b.name_utf8, name, nl);

    const size_t payload = sizeof(b.magic) + sizeof(b.mac) + sizeof(b.name_len) + nl;
    esp_now_send(kBroadcastMac, (uint8_t *)&b, payload);
}

/*====================================
    基板初期化
====================================*/
void setup() {
    // LEDの初期化
    pinMode(LED_RX, OUTPUT);
    digitalWrite(LED_RX, LOW);
    pinMode(LED_TX, OUTPUT);
    digitalWrite(LED_TX, LOW);
    pinMode(CONFIG_PIN, INPUT_PULLUP);

    // UARTの初期化
    Serial1.begin(ROBOT_UART_BAUD, SERIAL_8N1, ROBOT_UART_RX, ROBOT_UART_TX);
    Serial.begin(115200);
    delay(800);

    // WiFiチップの初期化。MACアドレスの取得
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    if (esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
        Serial.println("[WARN] esp_wifi_set_channel failed");
    }
    WiFi.macAddress(beaconMacCopy);
    Serial.println("=== ESP-NOW Robot (RX only + beacon) ===");   
    Serial.print("[Robot] My MAC: ");
    Serial.println(WiFi.macAddress());
    Serial.printf("  ESP-NOW channel: %u\n", (unsigned)ESPNOW_CHANNEL);
    Serial.printf("  Device: %s\n", ROBOT_DEVICE_NAME);

    // ESP-NOWの初期化
    if (esp_now_init() != ESP_OK) {
        Serial.println("[ERROR] ESP-NOW init failed");
        while (1) {
            digitalWrite(LED_RX, !digitalRead(LED_RX));
            digitalWrite(LED_TX, !digitalRead(LED_TX));
            delay(100);
        }
    }
    // ESP-NOW 送信・受信コールバック関数設定
    esp_now_register_send_cb(onSent);
    esp_now_register_recv_cb(onRecv);

    // ビーコンの設定
    esp_now_peer_info_t bpeer = {};
    memcpy(bpeer.peer_addr, kBroadcastMac, 6);
    bpeer.channel = ESPNOW_CHANNEL;
    bpeer.encrypt = false;
    if (esp_now_add_peer(&bpeer) != ESP_OK) {
        Serial.println("[ERROR] Failed to add broadcast peer.");
    } else {
        Serial.printf("[OK] Beacon every %d ms | RX CMD -> UART\n", BEACON_INTERVAL_MS);
    }

    // 基板初期化完了表示
    for (int i = 0; i < 3; i++) {
        digitalWrite(LED_RX, HIGH);
        digitalWrite(LED_TX, HIGH);
        delay(120);
        digitalWrite(LED_RX, LOW);
        digitalWrite(LED_TX, LOW);
        delay(120);
    }
    lastBeaconMs = millis() - BEACON_INTERVAL_MS;
}

/*====================================
    メインループ
====================================*/
void loop() {
    unsigned long now = millis();
    if (now - lastBeaconMs >= (unsigned long)BEACON_INTERVAL_MS) {
        lastBeaconMs = now;
        sendBeacon();
    }

    updateLeds();
}
