/**
 * ESP-NOW Bridge - Controller Side (コントローラ側)
 * XIAO ESP32-C3
 *
 * PC (USB UART) <----> [このESP] <==ESP-NOW==> [ロボット側ESP] <----> ロボットMCU
 *
 * ロボット側がブロードキャストするビーコン (magic 0xB0) を受信すると、
 * シリアルに [BEACON] 行を出力する (robot_esp の RobotBeacon と同一形式)。
 *
 * 手順:
 *   1. ロボット側ESPを先に起動し、シリアルモニタでMACアドレスを確認
 *   2. 下のROBOT_MACに貼り付けてこちらをビルド・書き込み
 *
 * PC からの送信先切替行 (改行区切り、MCU には転送しない):
 *   #BRIDGE_SET_PEER:AA:BB:CC:DD:EE:FF
 * バイナリ 9 バイトフレーム (種別 1B + データ 8B) は docs/WebESPシリアルフォーマット.md を参照。
 */

#include <cstring>

#include <esp_now.h>
#include <esp_wifi.h>
#include <WiFi.h>

#if __has_include("esp_rom_sys.h")
#include "esp_rom_sys.h"
#define AGENT_ROM_LOG(fmt, ...) esp_rom_printf("AGENT_ROM: " fmt "\n", ##__VA_ARGS__)
#else
#define AGENT_ROM_LOG(fmt, ...) ((void)0)
#endif



static void agentLog(const char *hypothesisId, const char *location, const char *message) {
    Serial.printf(
        "{\"sessionId\":\"f2ad96\",\"hypothesisId\":\"%s\",\"location\":\"%s\",\"message\":\"%s\","
        "\"data\":{\"uptime_ms\":%lu},\"timestamp\":%lu,\"runId\":\"post-fix\"}\r\n",
        hypothesisId, location, message, (unsigned long)millis(), (unsigned long)millis());
    Serial.flush();
}
// #endregion

// ========== 設定 ==========
// ロボット側ESPのMACアドレス (起動時にロボット側シリアルモニタで確認)
uint8_t ROBOT_MAC[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};

#define PC_BAUD         115200   // PCとのUART速度
#define ESPNOW_CHANNEL  12       // ESP-NOW / WiFi チャンネル (ロボット側と同一にすること)
#define MAX_DATA_LEN    240      // ESP-NOW最大250バイト - ヘッダ分
#define INTER_PKT_GAP_MS 5      // バイト間隔がこの時間を超えたらパケット送信
// ==========================

#define PKT_TYPE_CMD    0x43    // 'C' - コントローラ→ロボット
#define PKT_TYPE_RESP   0x52    // 'R' - ロボット→コントローラ

#define BEACON_MAGIC    0xB0    // robot_esp と一致

/** robot_esp の RobotBeacon と同一レイアウト (可変長: 先頭 8 + name_len バイト) */
typedef struct __attribute__((packed)) {
    uint8_t magic;
    uint8_t mac[6];
    uint8_t name_len;
    uint8_t name_utf8[15];
} RobotBeacon;

typedef struct __attribute__((packed)) {
    uint8_t type;
    uint8_t len;
    uint8_t data[MAX_DATA_LEN];
} Packet;

static Packet txPkt;
static uint8_t pcBuf[MAX_DATA_LEN];
static int     pcBufLen  = 0;
static unsigned long lastByteMs = 0;

static void printMacToSerial(const uint8_t *m) {
    for (int i = 0; i < 6; i++) {
        if (i) {
            Serial.print(":");
        }
        Serial.printf("%02X", m[i]);
    }
}

/** ロボット側ビーコンをシリアルへ (PC がパースしやすい 1 行) */
static void printRobotBeacon(const uint8_t *sender_mac, const uint8_t *data, int len) {
    if (len < 8 || data[0] != BEACON_MAGIC) {
        return;
    }
    const RobotBeacon *b = reinterpret_cast<const RobotBeacon *>(data);
    const uint8_t nl = b->name_len;
    if (nl > sizeof(b->name_utf8) || len < 8 + (int)nl) {
        return;
    }

    Serial.print("[BEACON] sender=");
    printMacToSerial(sender_mac);
    Serial.print(" robot_mac=");
    printMacToSerial(b->mac);
    Serial.print(" name=");
    Serial.write(b->name_utf8, nl);
    Serial.printf(" len=%u\r\n", (unsigned)len);
}

static const char kPeerPrefix[] = "#BRIDGE_SET_PEER:";
static const int kPeerPrefixLen = 17;

static int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

/** s がちょうど 17 バイト "AA:BB:CC:DD:EE:FF" 形式であること */
static bool parseColonMac17(const uint8_t *s, uint8_t mac[6]) {
    for (int i = 0; i < 6; i++) {
        int hi = hexNibble((char)s[i * 3]);
        int lo = hexNibble((char)s[i * 3 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        mac[i] = (uint8_t)((hi << 4) | (unsigned)lo);
        if (i < 5 && s[i * 3 + 2] != ':') {
            return false;
        }
    }
    return true;
}

static bool applyRobotMac(const uint8_t mac[6]) {
    if (memcmp(mac, ROBOT_MAC, 6) == 0) {
        Serial.print("[BRIDGE] OK PEER ");
        printMacToSerial(ROBOT_MAC);
        Serial.print("\r\n");
        return true;
    }

    uint8_t oldMac[6];
    memcpy(oldMac, ROBOT_MAC, 6);

    if (esp_now_is_peer_exist(ROBOT_MAC)) {
        esp_now_del_peer(ROBOT_MAC);
    }
    memcpy(ROBOT_MAC, mac, 6);

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, ROBOT_MAC, 6);
    peer.channel = ESPNOW_CHANNEL;
    peer.encrypt = false;

    if (esp_now_add_peer(&peer) != ESP_OK) {
        memcpy(ROBOT_MAC, oldMac, 6);
        memcpy(peer.peer_addr, ROBOT_MAC, 6);
        if (esp_now_add_peer(&peer) != ESP_OK) {
            Serial.println("[BRIDGE] ERR restore peer failed");
        }
        Serial.println("[BRIDGE] ERR esp_now_add_peer");
        return false;
    }

    Serial.print("[BRIDGE] OK PEER ");
    printMacToSerial(ROBOT_MAC);
    Serial.print("\r\n");
    return true;
}

/** 1 行ぶんが #BRIDGE_SET_PEER:... ならピア更新。改行は含まない */
static bool tryApplyPeerLine(const uint8_t *line, int lineLen) {
    if (lineLen < 34) {
        return false;
    }
    if (memcmp(line, kPeerPrefix, (size_t)kPeerPrefixLen) != 0) {
        return false;
    }
    uint8_t mac[6];
    if (!parseColonMac17(line + kPeerPrefixLen, mac)) {
        return false;
    }
    applyRobotMac(mac);
    return true;
}

/** バッファ先頭から改行終端のピア設定行だけ除去。残りを前方詰め */
static void stripLeadingPeerLines(uint8_t *buf, int &len) {
    int consumed = 0;
    while (consumed < len) {
        int nl = -1;
        for (int i = consumed; i < len; i++) {
            if (buf[i] == '\n') {
                nl = i;
                break;
            }
        }
        if (nl < 0) {
            break;
        }

        int lineStart = consumed;
        int lineEnd = nl;
        while (lineEnd > lineStart && buf[lineEnd - 1] == '\r') {
            lineEnd--;
        }
        const int lineLen = lineEnd - lineStart;

        if (!tryApplyPeerLine(buf + lineStart, lineLen)) {
            break;
        }
        consumed = nl + 1;
    }

    if (consumed > 0) {
        memmove(buf, buf + consumed, (size_t)(len - consumed));
        len -= consumed;
    }
}

// ---------- ESP-NOW コールバック ----------
void onSent(const uint8_t *mac, esp_now_send_status_t status) {
    (void)mac;
    (void)status;
}

void onRecv(const uint8_t *mac_addr, const uint8_t *data, int len) {
    if (len >= 8 && data[0] == BEACON_MAGIC) {
        printRobotBeacon(mac_addr, data, len);
        return;
    }

    if (len < 2) {
        return;
    }
    const Packet *pkt = (const Packet *)data;
    if (pkt->type == PKT_TYPE_RESP
        && pkt->len > 0
        && pkt->len <= MAX_DATA_LEN
        && pkt->len <= (len - 2)) {
        // ロボットからの返答をPCへ転送
        Serial.write(pkt->data, pkt->len);
    }
}

// ---------- 送信 ----------
void sendToRobot(const uint8_t *data, uint8_t len) {
    txPkt.type = PKT_TYPE_CMD;
    txPkt.len  = len;
    memcpy(txPkt.data, data, len);
    esp_now_send(ROBOT_MAC, (uint8_t *)&txPkt, 2 + len);
}

// ---------- セットアップ ----------
void setup() {

    Serial.begin(PC_BAUD);
    // USB CDC: host の列挙完了を待つ。while (!Serial) は C3 で出力欠落/ブロック報告があるため使わない。
    delay(800);

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    if (esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
        Serial.println("[WARN] esp_wifi_set_channel failed (ESP-NOW は想定チャンネルとずれる可能性)");
    }

    Serial.println("=== ESP-NOW Controller ===");
    Serial.print("  My MAC   : ");
    Serial.println(WiFi.macAddress());
    Serial.printf("  Channel  : %u (ESP-NOW)\r\n", (unsigned)ESPNOW_CHANNEL);
    Serial.print("  Robot MAC: ");
    for (int i = 0; i < 6; i++) {
        if (i) Serial.print(":");
        Serial.printf("%02X", ROBOT_MAC[i]);
    }
    Serial.println();

    if (esp_now_init() != ESP_OK) {
        Serial.println("[ERROR] ESP-NOW init failed");
        while (1) delay(500);
    }
    esp_now_register_send_cb(onSent);
    esp_now_register_recv_cb(onRecv);

    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, ROBOT_MAC, 6);
    peer.channel = ESPNOW_CHANNEL;
    peer.encrypt = false;

    if (esp_now_add_peer(&peer) != ESP_OK) {
        Serial.println("[ERROR] Failed to add peer. ROBOT_MAC を確認してください。");
    } else {
        Serial.println("[OK] Ready. PC入力をロボットへ転送します。");
        Serial.println("      ロボットのビーコンは [BEACON] 行でシリアル出力されます。");
        Serial.println("      送信先変更: #BRIDGE_SET_PEER:AA:BB:CC:DD:EE:FF");
    }
    // #region agent log
    agentLog("H4", "main.cpp:setup", "setup_complete_before_loop");
    AGENT_ROM_LOG("setup_complete");
    // #endregion
}

// ---------- メインループ ----------
void loop() {
    // PCからのデータを読み込みバッファへ
    while (Serial.available()) {
        int c = Serial.read();
        if (c < 0) break;
        if (pcBufLen < MAX_DATA_LEN) {
            pcBuf[pcBufLen++] = (uint8_t)c;
        }
        lastByteMs = millis();
    }

    // タイムアウトまたはバッファ満杯でESP-NOW送信
    if (pcBufLen > 0) {
        bool timeout = (millis() - lastByteMs) >= INTER_PKT_GAP_MS;
        bool full    = (pcBufLen >= MAX_DATA_LEN);
        if (timeout || full) {
            int n = pcBufLen;
            stripLeadingPeerLines(pcBuf, n);
            if (n > 0) {
                sendToRobot(pcBuf, (uint8_t)n);
            }
            pcBufLen = 0;
        }
    }
}
