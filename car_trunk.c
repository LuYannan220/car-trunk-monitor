/*
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2023-2023. All rights reserved.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "pinctrl.h"
#include "i2c.h"
#include "osal_debug.h"
#include "ssd1306_fonts.h"
#include "ssd1306.h"
#include "soc_osal.h"
#include "aht20.h"
#include "car_trunk_cloud.h"   /* 新增：华为云上报模块 */
#include "app_init.h"
#include "common_def.h"
#include "gpio.h"
#include "hal_gpio.h"
#include "tcxo.h"
#include "adc.h"                /* 新增：OLED板S1/S2是ADC分压按键，需要ADC驱动 */
#include "adc_porting.h"        /* 新增：adc_port_read读取GPIO08/ADC2电压 */
#include <string.h>             /* 新增：strcmp判断WiFi是否已拿到IP */
#include "wifi_connect.h"       /* 新增：读取WiFi连接阶段诊断字符串 */

#define CONFIG_I2C_SCL_MASTER_PIN 15
#define CONFIG_I2C_SDA_MASTER_PIN 16
#define CONFIG_I2C_MASTER_PIN_MODE 2
#define I2C_MASTER_ADDR 0x0
#define I2C_SLAVE1_ADDR 0x38
#define I2C_SET_BANDRATE 400000
#define I2C_TASK_STACK_SIZE 0x1000
#define I2C_TASK_PRIO 17

const unsigned char headSize[] = {64, 64};

void app_i2c_init_pin(void)
{
    uapi_pin_set_mode(CONFIG_I2C_SCL_MASTER_PIN, CONFIG_I2C_MASTER_PIN_MODE);
    uapi_pin_set_mode(CONFIG_I2C_SDA_MASTER_PIN, CONFIG_I2C_MASTER_PIN_MODE);
}

/**
 * 汉字字模在线： https://www.23bei.com/tool-223.html
 * 数据排列：从左到右从上到下
 * 取模方式：横向8位左高位
 * 字体总类：[HZK1616宋体]
 **/
void TempHumChinese(void)
{
    const uint32_t W = 16;
    uint8_t fonts[][32] = {
        {/* -- ID:0,字符:"温",ASCII编码:CEC2,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
         0x00, 0x08, 0x43, 0xFC, 0x32, 0x08, 0x12, 0x08, 0x83, 0xF8, 0x62, 0x08, 0x22, 0x08, 0x0B, 0xF8,
         0x10, 0x00, 0x27, 0xFC, 0xE4, 0xA4, 0x24, 0xA4, 0x24, 0xA4, 0x24, 0xA4, 0x2F, 0xFE, 0x20, 0x00},
        {/* -- ID:0,字符:"度",ASCII编码:B6C8,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
         0x01, 0x00, 0x00, 0x84, 0x3F, 0xFE, 0x22, 0x20, 0x22, 0x28, 0x3F, 0xFC, 0x22, 0x20, 0x23, 0xE0,
         0x20, 0x00, 0x2F, 0xF0, 0x22, 0x20, 0x21, 0x40, 0x20, 0x80, 0x43, 0x60, 0x8C, 0x1E, 0x30, 0x04}};
    uint8_t fonts2[][32] = {
        {/* -- ID:0,字符:"湿",ASCII编码:CEC2,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
         0x00, 0x08, 0x47, 0xFC, 0x34, 0x08, 0x14, 0x08, 0x87, 0xF8, 0x64, 0x08, 0x24, 0x08, 0x0F, 0xF8,
         0x11, 0x20, 0x21, 0x20, 0xE9, 0x24, 0x25, 0x28, 0x23, 0x30, 0x21, 0x24, 0x3F, 0xFE, 0x20, 0x00},
        {/* -- ID:0,字符:"度",ASCII编码:B6C8,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
         0x01, 0x00, 0x00, 0x84, 0x3F, 0xFE, 0x22, 0x20, 0x22, 0x28, 0x3F, 0xFC, 0x22, 0x20, 0x23, 0xE0,
         0x20, 0x00, 0x2F, 0xF0, 0x22, 0x20, 0x21, 0x40, 0x20, 0x80, 0x43, 0x60, 0x8C, 0x1E, 0x30, 0x04}};
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        ssd1306_DrawRegion(i * W, 3, W, fonts[i], sizeof(fonts[0])); // x轴坐标i*w，y轴坐标3，宽度为16
    }
    for (size_t j = 0; j < sizeof(fonts2) / sizeof(fonts2[0]); j++) {
        ssd1306_DrawRegion(j * W, 35, W, fonts2[j], sizeof(fonts2[0])); // x轴坐标i*w，y轴坐标35，宽度为16
    }
}

/* 新增：上云周期，任务书要求每 5 秒上报一次温湿度 */
#define CAR_TRUNK_REPORT_SECONDS 5

/* ---------------- 新增开始：按键控制开/闭箱指示（第2件事） ---------------- */
#define CAR_TRUNK_KEY_PIN 14              /* 旧红绿灯板按键GPIO14，保留作兜底；OLED板S1/S2实际走ADC1 */
/* 修正：SDK映射GPIO08=ADC_CHANNEL_1；通道2是GPIO09蜂鸣器，之前读错脚导致A值乱跳 */
#define CAR_TRUNK_KEY_ADC_CHANNEL 1
#define CAR_TRUNK_KEY_ADC_LOW_MV 2200     /* 新增：低于2.2V认为有按键按下（分压按键的保守阈值） */
#define CAR_TRUNK_LED_PIN 5               /* 三色灯：核心板板载 RGB 灯，官方 tricolored 用的是 GPIO5 */
#define CAR_TRUNK_LED_PIN_MODE 4          /* 三色灯引脚复用功能号，官方示例同值 */
#define CAR_TRUNK_BUZZER_PIN 9             /* 新增：环境监测板蜂鸣器BEEP=GPIO09(PWM0)，任务书不要求蜂鸣器，开机拉低关闭 */
#define CAR_TRUNK_KEY_SCAN_MS 20          /* 按键扫描周期，兼做消抖 */
#define CAR_TRUNK_KEY_TASK_STACK_SIZE 0x1000
#define CAR_TRUNK_KEY_TASK_PRIO 24

extern errcode_t uapi_tcxo_delay_count(uint16_t ticks_delay);

static volatile uint8_t g_lamp_on = 0;   /* 0=开/闭箱指示灯关，1=开/闭箱指示灯开 */
static volatile uint16_t g_key_adc_mv = 0; /* 新增：OLED显示按键ADC电压，方便调阈值 */

/* 三色灯是单线归零码（WS2812 类），只能靠翻转 GPIO 电平+精确延时发码
 * 下面 one_num / zero_num 与官方 tricolored 示例完全一致，只是把"发一个字节"拆成按位发 */
static void led_bit_one(void)
{
    uapi_reg_setbit(0x44028030, CAR_TRUNK_LED_PIN);  /* GPIO 拉高 */
    uapi_tcxo_delay_count(8);
    uapi_reg_setbit(0x44028034, CAR_TRUNK_LED_PIN);  /* GPIO 拉低 */
    uapi_tcxo_delay_us(2);
}

static void led_bit_zero(void)
{
    volatile uint32_t preg = 0;
    uapi_reg_setbit(0x44028030, CAR_TRUNK_LED_PIN);
    for (int i = 0; i < 7; i++) {
        /* 读一次寄存器约 50ns，用读操作代替 1us 以下的延时 */
        preg = uapi_reg_read_val32(0x44028030);
    }
    uapi_reg_setbit(0x44028034, CAR_TRUNK_LED_PIN);
    uapi_tcxo_delay_us(2);
    (void)preg;
}

static void led_send_byte(uint8_t val)
{
    for (int i = 7; i >= 0; i--) {
        if ((val >> i) & 0x01) {
            led_bit_one();
        } else {
            led_bit_zero();
        }
    }
}

/* 发一帧颜色：这颗灯的字节顺序是 绿、红、蓝 */
static void led_send_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    led_send_byte(g);
    led_send_byte(r);
    led_send_byte(b);
}

/* 开/闭箱指示：开箱=暖黄光（红+绿），闭箱=全灭 */
static void car_trunk_lamp_set(uint8_t on)
{
    if (on) {
        led_send_rgb(0xFF, 0xFF, 0x00);
    } else {
        led_send_rgb(0x00, 0x00, 0x00);
    }
}

static void car_trunk_key_task(void)
{
    uint16_t adc_mv = 3300;
    uint16_t idle_mv = 3300;
    uint8_t stable_pressed = 0;   /* 消抖后的按键状态：1=按下 */
    uint8_t stable_cnt = 0;
    uint8_t press_latched = 0;    /* 一次按下只触发一次，松开后才允许下一次 */
    uint32_t loop_cnt = 0;
    uint8_t i;

    uapi_pin_set_mode(CAR_TRUNK_LED_PIN, CAR_TRUNK_LED_PIN_MODE);
    uapi_gpio_set_dir(CAR_TRUNK_LED_PIN, GPIO_DIRECTION_OUTPUT);
    uapi_reg_setbit(0x44028034, CAR_TRUNK_LED_PIN);
    uapi_tcxo_delay_us(100);               /* 三色灯上电需要 >80us 才稳定 */

    /* 旧GPIO14保留为兜底输入 */
    uapi_pin_set_mode(CAR_TRUNK_KEY_PIN, HAL_PIO_FUNC_GPIO);
    uapi_gpio_set_dir(CAR_TRUNK_KEY_PIN, GPIO_DIRECTION_INPUT);
    uapi_pin_set_pull(CAR_TRUNK_KEY_PIN, PIN_PULL_TYPE_UP);

    /* 新增：初始化ADC2，并在开机未按键时记录空闲电压，用于自适应分压阈值 */
    uapi_adc_init(ADC_CLOCK_NONE);
    for (i = 0; i < 10; i++) {
        if (adc_port_read(CAR_TRUNK_KEY_ADC_CHANNEL, &adc_mv) == ERRCODE_SUCC) {
            if (adc_mv > idle_mv) {
                idle_mv = adc_mv;
            }
        }
        osal_msleep(20);
    }
    printf("[CAR_TRUNK] key ADC init, idle=%umv\r\n", idle_mv);

    car_trunk_lamp_set(g_lamp_on);
    while (1) {
        uint8_t gpio_pressed = (uapi_gpio_get_val(CAR_TRUNK_KEY_PIN) == GPIO_LEVEL_LOW) ? 1 : 0;
        uint8_t adc_pressed = 0;
        uint8_t raw_pressed;

        adc_mv = 0;
        if (adc_port_read(CAR_TRUNK_KEY_ADC_CHANNEL, &adc_mv) == ERRCODE_SUCC) {
            g_key_adc_mv = adc_mv; /* 说明：给OLED显示当前电压 */
            /* 固定低压阈值 + 相对空闲电压下降25%，两种判断满足一个就算按下 */
            if ((adc_mv < CAR_TRUNK_KEY_ADC_LOW_MV) ||
                (adc_mv < (uint16_t)(idle_mv * 3U / 4U))) {
                adc_pressed = 1;
            }
        }
        raw_pressed = (gpio_pressed || adc_pressed) ? 1 : 0;

        /* 改：按下连续4次（约80ms）才确认；松开连续5次（约100ms）才允许下一次 */
        if (raw_pressed) {
            if (stable_cnt < 10) {
                stable_cnt++;
            }
            if (stable_cnt == 4) {
                stable_pressed = 1;
            }
        } else {
            if (stable_cnt > 0) {
                stable_cnt--;
            }
            if (stable_cnt == 0) {
                stable_pressed = 0;
            }
        }

        if (stable_pressed && (press_latched == 0)) {
            press_latched = 1;
            g_lamp_on = (g_lamp_on == 0) ? 1 : 0;
            car_trunk_lamp_set(g_lamp_on);
            printf("[CAR_TRUNK] key pressed, lamp = %s, adc=%umv\r\n",
                   (g_lamp_on != 0) ? "ON" : "OFF", adc_mv);
        }
        if (stable_pressed == 0) {
            press_latched = 0;
        }

        /* 每秒重发一次当前灯色，避免单线灯偶发丢帧；同时打印ADC方便定位 */
        if ((loop_cnt % 50U) == 0U) {
            car_trunk_lamp_set(g_lamp_on);
            printf("[CAR_TRUNK] key scan adc=%umv idle=%umv lamp=%s\r\n",
                   adc_mv, idle_mv, (g_lamp_on != 0) ? "ON" : "OFF");
        }
        loop_cnt++;
        osal_msleep(CAR_TRUNK_KEY_SCAN_MS);
    }
}
/* ---------------- 新增结束：按键控制开/闭箱指示 ---------------- */

void Aht20TestTask(void)
{
    uint32_t retval = 0;
    float temp = 0.0f;
    float humi = 0.0f;
    static char templine[32] = {0};
    static char humiline[32] = {0};
    uint32_t baudrate = I2C_SET_BANDRATE;
    uint32_t hscode = I2C_MASTER_ADDR;
    uint8_t report_cnt = 0;   /* 新增：上报计时用 */
    /* 新增：把环境板蜂鸣器GPIO09配成普通输出并拉低，防止上电悬空一直叫（任务书不要求蜂鸣器） */
    uapi_pin_set_mode(CAR_TRUNK_BUZZER_PIN, HAL_PIO_FUNC_GPIO);
    uapi_gpio_set_dir(CAR_TRUNK_BUZZER_PIN, GPIO_DIRECTION_OUTPUT);
    uapi_gpio_set_val(CAR_TRUNK_BUZZER_PIN, GPIO_LEVEL_LOW);
    app_i2c_init_pin();
    errcode_t ret = uapi_i2c_master_init(1, baudrate, hscode);
    if (ret != 0) {
        printf("i2c init failed, ret = %0x\r\n", ret);
    }
    ssd1306_Init();
    ssd1306_Fill(Black);
    ssd1306_SetCursor(0, 0);
    while (AHT20_Calibrate() != 0) {
        printf("AHT20 sensor init failed!\r\n");
        osal_mdelay(100); // 10ms在判断设备是否复位成功
    }
    while (1) {
        TempHumChinese();
        retval = AHT20_StartMeasure();
        printf("AHT20_StartMeasure: %d\r\n", retval);
        retval = AHT20_GetMeasureResult(&temp, &humi);
        if (retval != 0) {
            printf("get humidity data failed!\r\n");
        }
        ssd1306_SetCursor(32, 8); /* x坐标为32，y轴坐标为8 */
        /* 改：温度显示1位小数，和云端报文 temp=26.5 格式一致（原来是%.2f） */
        int ret = sprintf(templine, ": %.1f", temp);
        if (ret < 0) {
            printf("temp failed\r\n");
        }
        ssd1306_DrawString(templine, Font_7x10, White);
        /* 改：湿度显示整数，和云端报文 hum=58 格式一致（原来是%.2f） */
        ret = sprintf(humiline, ": %.0f", humi);
        if (ret < 0) {
            printf("humi failed\r\n");
        }
        printf("temp = %s, humi = %s\r\n", templine, humiline);
        ssd1306_SetCursor(32, 40); /* x坐标为32，y轴坐标为40 */
        ssd1306_DrawString(humiline, Font_7x10, White);

        /* 新增：温湿度和底部状态之间显示WiFi/MQTT阶段，不用串口也能判断卡在哪 */
        const char *net_diag;
        if (g_cloud_connected != 0) {
            net_diag = "CLOUD OK";
        } else if (strcmp(wifi_diag(), "IP OK") == 0) {
            net_diag = car_trunk_cloud_status();
        } else {
            net_diag = wifi_diag();
        }
        ssd1306_SetCursor(0, 24);
        ssd1306_DrawString("                  ", Font_7x10, Black);
        ssd1306_SetCursor(0, 24);
        ssd1306_DrawString((char *)net_diag, Font_7x10, White); /* 说明：OLED驱动参数未加const，这里显式转换 */

        /* 新增：屏幕最底部显示开/闭箱指示状态（第2件事） */
        ssd1306_SetCursor(0, 52);
        ssd1306_DrawString((g_lamp_on != 0) ? "TRUNK:OPN" : "TRUNK:CLS", Font_7x10, White);
        /* 说明：右侧临时显示按键ADC电压，调完阈值后可改回NET状态 */
        ret = sprintf(humiline, "A:%4u", (unsigned int)g_key_adc_mv);
        if (ret < 0) {
            printf("adc line failed\r\n");
        }
        ssd1306_SetCursor(70, 52);
        ssd1306_DrawString(humiline, Font_7x10, White);
        ssd1306_UpdateScreen();
        /* 新增：每 5 秒向华为云上报一次温湿度（第3件事） */
        report_cnt++;
        if (report_cnt >= CAR_TRUNK_REPORT_SECONDS) {
            report_cnt = 0;
            if ((temp != 0.0f) && (humi != 0.0f)) {
                car_trunk_cloud_report(temp, humi);
            }
        }
        osal_mdelay(1000); // 1s监测一次
    }
}

void Aht20Test(void)
{
    osal_task *task_handle = NULL;
    osal_task *key_task = NULL;
    /* 新增：先把 WiFi + 华为云上报任务拉起来（第3件事） */
    car_trunk_cloud_start();
    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)Aht20TestTask, 0, "PwmTask", I2C_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        osal_kthread_set_priority(task_handle, I2C_TASK_PRIO);
        osal_kfree(task_handle);
    }
    /* 新增：创建按键扫描任务，负责按键翻转开/闭箱指示灯（第2件事） */
    key_task = osal_kthread_create((osal_kthread_handler)car_trunk_key_task, 0, "KeyTask",
                                   CAR_TRUNK_KEY_TASK_STACK_SIZE);
    if (key_task != NULL) {
        osal_kthread_set_priority(key_task, CAR_TRUNK_KEY_TASK_PRIO);
        osal_kfree(key_task);
    }
    osal_kthread_unlock();
}

app_run(Aht20Test);