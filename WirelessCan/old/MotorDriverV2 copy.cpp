#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/pwm.h"
#include "hardware/spi.h"
#include "hardware/gpio.h"
#include "subCore.hpp"

#define PIN_SW0  23
#define PIN_SW1  24
#define PIN_LED1 25
#define PIN_LED2 26
#define PIN_LED3 27
struct can_frame tx, rx;
uint8_t counta = 0;

// ピン定義（PinAssign.mdより）
#define BUTTON1_PIN 23
#define BUTTON2_PIN 24
#define LED_RUN_PIN 27
#define LED1_PIN 25
#define LED2_PIN 26

// モーター1～4 PWMピン（PinAssign.md: 4個のモータードライバ駆動基板）
#define MOTOR1_PWMA_PIN 1
#define MOTOR1_PWMB_PIN 2
#define MOTOR2_PWMA_PIN 3
#define MOTOR2_PWMB_PIN 4
#define MOTOR3_PWMA_PIN 5
#define MOTOR3_PWMB_PIN 6
#define MOTOR4_PWMA_PIN 13
#define MOTOR4_PWMB_PIN 14

// PWM設定
// 125MHz / ((PWM_WRAP + 1) * CLKDIV) = PWM_FREQ_HZ
// → PWM_FREQ_HZ=1kHz, PWM_WRAP=999, CLKDIV=125 でちょうど1kHz
#define PWM_FREQ_HZ 1000   // 1kHz
#define PWM_WRAP 999       // 125MHz / (1000Hz * 125) - 1 = 999
#define MOTOR_MAX_SPEED 1000  // 最大速度（0-1000）

// モーター番号
#define MOTOR1 0
#define MOTOR2 1
#define MOTOR3 2
#define MOTOR4 3
#define NUM_MOTORS 4

// グローバル変数：PWMスライス番号とチャンネル（各ピンごとに独立）
static uint motor1_pwma_slice, motor1_pwma_channel, motor1_pwmb_slice, motor1_pwmb_channel;
static uint motor2_pwma_slice, motor2_pwma_channel, motor2_pwmb_slice, motor2_pwmb_channel;
static uint motor3_pwma_slice, motor3_pwma_channel, motor3_pwmb_slice, motor3_pwmb_channel;
static uint motor4_pwma_slice, motor4_pwma_channel, motor4_pwmb_slice, motor4_pwmb_channel;

/**
 * モーター速度設定
 * @param motor モーター番号 (0=Motor1, 1=Motor2, 2=Motor3, 3=Motor4)
 * @param speed 速度 (-1000～+1000, 負の値=後進, 正の値=前進, 0=停止)
 */
void motor_set_speed(uint motor, int16_t speed) {
    uint pwma_slice, pwma_channel;
    uint pwmb_slice, pwmb_channel;
    
    switch (motor) {
        case MOTOR1:
            pwma_slice = motor1_pwma_slice; pwma_channel = motor1_pwma_channel;
            pwmb_slice = motor1_pwmb_slice; pwmb_channel = motor1_pwmb_channel;
            break;
        case MOTOR2:
            pwma_slice = motor2_pwma_slice; pwma_channel = motor2_pwma_channel;
            pwmb_slice = motor2_pwmb_slice; pwmb_channel = motor2_pwmb_channel;
            break;
        case MOTOR3:
            pwma_slice = motor3_pwma_slice; pwma_channel = motor3_pwma_channel;
            pwmb_slice = motor3_pwmb_slice; pwmb_channel = motor3_pwmb_channel;
            break;
        case MOTOR4:
            pwma_slice = motor4_pwma_slice; pwma_channel = motor4_pwma_channel;
            pwmb_slice = motor4_pwmb_slice; pwmb_channel = motor4_pwmb_channel;
            break;
        default:
            return;  // 無効なモーター番号
    }
    
    // 速度を制限
    if (speed > MOTOR_MAX_SPEED) speed = MOTOR_MAX_SPEED;
    if (speed < -MOTOR_MAX_SPEED) speed = -MOTOR_MAX_SPEED;
    
    // フルブリッジ制御（PWMAとPWMBは別のスライス）
    if (speed > 0) {
        // 前進: PWMA = PWM, PWMB = 0
        uint16_t level = (speed * PWM_WRAP) / MOTOR_MAX_SPEED;
        pwm_set_chan_level(pwma_slice, pwma_channel, level);
        pwm_set_chan_level(pwmb_slice, pwmb_channel, 0);
    } else if (speed < 0) {
        // 後進: PWMA = 0, PWMB = PWM
        uint16_t level = (-speed * PWM_WRAP) / MOTOR_MAX_SPEED;
        pwm_set_chan_level(pwma_slice, pwma_channel, 0);
        pwm_set_chan_level(pwmb_slice, pwmb_channel, level);
    } else {
        // 停止: PWMA = 0, PWMB = 0
        pwm_set_chan_level(pwma_slice, pwma_channel, 0);
        pwm_set_chan_level(pwmb_slice, pwmb_channel, 0);
    }
}

/**
 * モーター停止
 * @param motor モーター番号 (0=Motor1, 1=Motor2, 2=Motor3, 3=Motor4)
 */
void motor_stop(uint motor) {
    motor_set_speed(motor, 0);
}

// 指定スライスが既に初期化済みかチェック用
static bool slice_initialized[8] = { false };

static void pwm_init_slice_if_needed(uint slice, pwm_config* pconfig) {
    if (slice < 8 && !slice_initialized[slice]) {
        pwm_init(slice, pconfig, true);
        slice_initialized[slice] = true;
    }
}


/**
 * PWM初期化（4モーター対応）
 * PWMAとPWMBは別のPWMスライスであることを前提とする
 */
void pwm_init_motors(void) {
    for (int i = 0; i < 8; i++) slice_initialized[i] = false;

    pwm_config config = pwm_get_default_config();
    pwm_config_set_clkdiv(&config, 12.0f);
    pwm_config_set_wrap(&config, PWM_WRAP);
    pwm_config_set_phase_correct(&config, false);

    // Motor1: GPIO38, GPIO0
    gpio_set_function(MOTOR1_PWMA_PIN, GPIO_FUNC_PWM);
    motor1_pwma_slice = pwm_gpio_to_slice_num(MOTOR1_PWMA_PIN);
    motor1_pwma_channel = pwm_gpio_to_channel(MOTOR1_PWMA_PIN);
    pwm_init_slice_if_needed(motor1_pwma_slice, &config);
    gpio_set_function(MOTOR1_PWMB_PIN, GPIO_FUNC_PWM);
    motor1_pwmb_slice = pwm_gpio_to_slice_num(MOTOR1_PWMB_PIN);
    motor1_pwmb_channel = pwm_gpio_to_channel(MOTOR1_PWMB_PIN);
    pwm_init_slice_if_needed(motor1_pwmb_slice, &config);

    // Motor2: GPIO1, GPIO2
    gpio_set_function(MOTOR2_PWMA_PIN, GPIO_FUNC_PWM);
    motor2_pwma_slice = pwm_gpio_to_slice_num(MOTOR2_PWMA_PIN);
    motor2_pwma_channel = pwm_gpio_to_channel(MOTOR2_PWMA_PIN);
    pwm_init_slice_if_needed(motor2_pwma_slice, &config);
    gpio_set_function(MOTOR2_PWMB_PIN, GPIO_FUNC_PWM);
    motor2_pwmb_slice = pwm_gpio_to_slice_num(MOTOR2_PWMB_PIN);
    motor2_pwmb_channel = pwm_gpio_to_channel(MOTOR2_PWMB_PIN);
    pwm_init_slice_if_needed(motor2_pwmb_slice, &config);

    // Motor3: GPIO3, GPIO4
    gpio_set_function(MOTOR3_PWMA_PIN, GPIO_FUNC_PWM);
    motor3_pwma_slice = pwm_gpio_to_slice_num(MOTOR3_PWMA_PIN);
    motor3_pwma_channel = pwm_gpio_to_channel(MOTOR3_PWMA_PIN);
    pwm_init_slice_if_needed(motor3_pwma_slice, &config);
    gpio_set_function(MOTOR3_PWMB_PIN, GPIO_FUNC_PWM);
    motor3_pwmb_slice = pwm_gpio_to_slice_num(MOTOR3_PWMB_PIN);
    motor3_pwmb_channel = pwm_gpio_to_channel(MOTOR3_PWMB_PIN);
    pwm_init_slice_if_needed(motor3_pwmb_slice, &config);

    // Motor4: GPIO5, GPIO6
    gpio_set_function(MOTOR4_PWMA_PIN, GPIO_FUNC_PWM);
    motor4_pwma_slice = pwm_gpio_to_slice_num(MOTOR4_PWMA_PIN);
    motor4_pwma_channel = pwm_gpio_to_channel(MOTOR4_PWMA_PIN);
    pwm_init_slice_if_needed(motor4_pwma_slice, &config);
    gpio_set_function(MOTOR4_PWMB_PIN, GPIO_FUNC_PWM);
    motor4_pwmb_slice = pwm_gpio_to_slice_num(MOTOR4_PWMB_PIN);
    motor4_pwmb_channel = pwm_gpio_to_channel(MOTOR4_PWMB_PIN);
    pwm_init_slice_if_needed(motor4_pwmb_slice, &config);

    motor_stop(MOTOR1);
    motor_stop(MOTOR2);
    motor_stop(MOTOR3);
    motor_stop(MOTOR4);
}

/**
 * GPIO初期化（ボタンとLED）
 */
void gpio_init_buttons_leds(void) {
    // ボタン入力設定（プルアップ）
    gpio_init(BUTTON1_PIN);
    gpio_set_dir(BUTTON1_PIN, GPIO_IN);
    gpio_pull_up(BUTTON1_PIN);
    
    gpio_init(BUTTON2_PIN);
    gpio_set_dir(BUTTON2_PIN, GPIO_IN);
    gpio_pull_up(BUTTON2_PIN);
    
    // LED出力設定
    gpio_init(LED_RUN_PIN);
    gpio_set_dir(LED_RUN_PIN, GPIO_OUT);
    
    gpio_init(LED1_PIN);
    gpio_set_dir(LED1_PIN, GPIO_OUT);
    
    gpio_init(LED2_PIN);
    gpio_set_dir(LED2_PIN, GPIO_OUT);
    
    // 初期状態：LED消灯
    gpio_put(LED_RUN_PIN, 0);
    gpio_put(LED1_PIN, 0);
    gpio_put(LED2_PIN, 0);
}

int main() {
    stdio_init_all();
    
    printf("\n=== IR2302 Motor Driver Test Program ===\n");
    printf("Initializing...\n");
    
    // GPIO初期化
    gpio_init_buttons_leds();
    
    // PWM初期化
    pwm_init_motors();
    
    printf("PWM initialized: %d Hz (Wrap: %d)\n", PWM_FREQ_HZ, PWM_WRAP);
    printf("Motor1: PWMA slice/ch %d/%d, PWMB slice/ch %d/%d\n",
           motor1_pwma_slice, motor1_pwma_channel, motor1_pwmb_slice, motor1_pwmb_channel);
    printf("Motor2: PWMA slice/ch %d/%d, PWMB slice/ch %d/%d\n",
           motor2_pwma_slice, motor2_pwma_channel, motor2_pwmb_slice, motor2_pwmb_channel);
    printf("Motor3: PWMA slice/ch %d/%d, PWMB slice/ch %d/%d\n",
           motor3_pwma_slice, motor3_pwma_channel, motor3_pwmb_slice, motor3_pwmb_channel);
    printf("Motor4: PWMA slice/ch %d/%d, PWMB slice/ch %d/%d\n",
           motor4_pwma_slice, motor4_pwma_channel, motor4_pwmb_slice, motor4_pwmb_channel);
    printf("Ready! (4 motors)\n\n");
    
    // 起動確認：LED点滅
    for (int i = 0; i < 3; i++) {
        gpio_put(LED_RUN_PIN, 1);
        sleep_ms(200);
        gpio_put(LED_RUN_PIN, 0);
        sleep_ms(200);
    }
    gpio_put(LED_RUN_PIN, 1);  // 常時点灯
    
    // 自動テストモード（4モーターを順番にテスト）
    bool auto_test_mode = true;
    uint32_t test_start_time = 0;
    int test_phase = 0;  // 0:前進, 1:停止, 2:後進, 3:停止
    uint motor_under_test = MOTOR1;  // 0..3 (Motor1..Motor4)
    
    // ボタン状態
    bool button1_pressed = false;
    bool button2_pressed = false;
    bool button1_last = true;
    bool button2_last = true;
    
    printf("Starting test sequence (Motor1→2→3→4)...\n");
    printf("Press Button1 to control Motor1 manually\n");
    printf("Press Button2 to control Motor2 manually\n\n");

    uint16_t order_duty[4] = {0, 0, 0, 0};
    
    while (true) {
        // CANの受信処理
        if (can0.checkError()) {
            uint16_t eflg = can0.getErrorFlags();
            switch (eflg) {
            case MCP25625::EFLG_RX0OVR:
            case MCP25625::EFLG_RX1OVR: {
                can0.clearRXnOVR();
                break;
            }
            default:
                can0.clearMERR();
                can0.clearERRIF();
                break;
            }
        }
        MCP25625::ERROR err = can0.readMessage(&rx);
        printf("Receive: %d, %d\n", rx.data[0], err);
        can0.clearInterrupts();
 
        // debug要ダミーX101        
        tx.can_id  = 0x101;
        tx.can_dlc = 1;
        tx.data[0] = counta++;
        can0.sendMessage(&tx);


            uint32_t current_time = to_ms_since_boot(get_absolute_time());
            
            if (test_start_time == 0) {
                test_start_time = current_time;
            }
            
            uint32_t elapsed = (current_time - test_start_time);
            
            switch (test_phase) {
                case 0:  // 前進（2秒）
                    if (elapsed < 2000) {
                        motor_set_speed(motor_under_test, 200);
                        gpio_put(LED1_PIN, (motor_under_test == MOTOR1 || motor_under_test == MOTOR2) ? 1 : 0);
                        gpio_put(LED2_PIN, (motor_under_test == MOTOR3 || motor_under_test == MOTOR4) ? 1 : 0);
                    } else {
                        test_phase = 1;
                        test_start_time = current_time;
                        motor_stop(motor_under_test);
                        gpio_put(LED1_PIN, 0);
                        gpio_put(LED2_PIN, 0);
                    }
                    break;
                    
                case 1:  // 停止（1秒）
                    if (elapsed >= 1000) {
                        test_phase = 2;
                        test_start_time = current_time;
                    }
                    break;
                    
                case 2:  // 後進（2秒）
                    if (elapsed < 2000) {
                        motor_set_speed(motor_under_test, -200);
                        gpio_put(LED1_PIN, (motor_under_test == MOTOR1 || motor_under_test == MOTOR2) ? 1 : 0);
                        gpio_put(LED2_PIN, (motor_under_test == MOTOR3 || motor_under_test == MOTOR4) ? 1 : 0);
                    } else {
                        test_phase = 3;
                        test_start_time = current_time;
                        motor_stop(motor_under_test);
                        gpio_put(LED1_PIN, 0);
                        gpio_put(LED2_PIN, 0);
                    }
                    break;
                    
                case 3:  // 停止（1秒）
                    if (elapsed >= 1000) {
                        // 次のモーターに切り替え（Motor1→2→3→4→1...）
                        motor_under_test = (motor_under_test + 1) % NUM_MOTORS;
                        printf("Testing Motor%d...\n", motor_under_test + 1);
                        test_phase = 0;
                        test_start_time = current_time;
                    }
                    break;
            }
        
        sleep_ms(10);  // 10msループ
    }
    
    return 0;
}
