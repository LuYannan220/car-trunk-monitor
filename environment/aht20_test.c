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
#include "tcxo.h"
#include "aht20.h"
#include "app_init.h"
#include "aht20_test.h"
#include "car-trunk.h"

#define CONFIG_I2C_SCL_MASTER_PIN 15
#define CONFIG_I2C_SDA_MASTER_PIN 16
#define CONFIG_I2C_MASTER_PIN_MODE 2
#define I2C_MASTER_ADDR 0x0
#define I2C_SLAVE1_ADDR 0x38
#define I2C_SET_BANDRATE 400000
#define I2C_TASK_STACK_SIZE 0x1000
#define I2C_TASK_PRIO 17

/*
 * 温度误差治理（车载后备箱储物环境监测）
 *  1) 触发测量后必须等 >=75ms 再读，原代码发完 0xAC 立刻读，拿到的是未转换完的值；
 *  2) 5 秒采一次而不是 1 秒，避免 AHT20 与 WS63/WiFi 自热把温度顶高 2~5 度；
 *  3) 一阶低通 + 合理性范围，剔除 I2C 误码造成的离谱跳变；
 *  4) TEMP_OFFSET_C 做实测标定，抵消板子固定热源带来的系统偏差。
 */
#define AHT20_MEASURE_WAIT_MS 80
#define AHT20_SAMPLE_INTERVAL_MS 5000
#define FILTER_ALPHA 0.25f

/* 标定方法：板子和一支准确温度计一起静放在后备箱 10 分钟，
   用「屏幕读数 - 温度计读数」得到偏差 D，把 D 的相反数填到这里（单位 ℃）。
   例如屏幕 28.6℃、实际 25.0℃，就填 -3.6f。湿度同理。 */
#define TEMP_OFFSET_C 0.0f
#define HUMI_OFFSET_RH 0.0f

const unsigned char HEAD_SIZE[] = {64, 64};
static char g_templine[32] = {0};
static char g_humiline[32] = {0};
static char g_statusline[32] = {0};
/* 一次采样只格式化一次：OLED、串口、云端上报共用这两串，保证三处数值完全一致 */
static char g_report_temp[16] = {0};
static char g_report_humi[16] = {0};

static float g_temp_filtered = 0.0f;
static float g_humi_filtered = 0.0f;
static int g_valid_sample_count = 0;
static uint64_t g_last_sample_ms = 0;
static int g_new_sample = 0;   /* 本轮完成了一次真实采样，供上报任务对齐节拍 */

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
void temp_hum_chinese(void)
{
    const uint32_t w = 16;
    /* -- ID:0,字符:"温",ASCII编码:CEC2,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
    /* -- ID:0,字符:"度",ASCII编码:B6C8,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
    /* -- ID:0,字符:"湿",ASCII编码:CEC2,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
    /* -- ID:0,字符:"度",ASCII编码:B6C8,对应字:宽x高=16x16,画布:宽W=16 高H=16,共32字节 */
    uint8_t fonts[][32] = {
        {
            0x00, 0x08, 0x43, 0xFC, 0x32, 0x08, 0x12, 0x08, 0x83, 0xF8, 0x62, 0x08, 0x22, 0x08, 0x0B, 0xF8,
            0x10, 0x00, 0x27, 0xFC, 0xE4, 0xA4, 0x24, 0xA4, 0x24, 0xA4, 0x24, 0xA4, 0x2F, 0xFE, 0x20, 0x00
        },
        {
            0x01, 0x00, 0x00, 0x84, 0x3F, 0xFE, 0x22, 0x20, 0x22, 0x28, 0x3F, 0xFC, 0x22, 0x20, 0x23, 0xE0,
            0x20, 0x00, 0x2F, 0xF0, 0x22, 0x20, 0x21, 0x40, 0x20, 0x80, 0x43, 0x60, 0x8C, 0x1E, 0x30, 0x04
        }
    };
    uint8_t fonts2[][32] = {
        {
            0x00, 0x08, 0x47, 0xFC, 0x34, 0x08, 0x14, 0x08, 0x87, 0xF8, 0x64, 0x08, 0x24, 0x08, 0x0F, 0xF8,
            0x11, 0x20, 0x21, 0x20, 0xE9, 0x24, 0x25, 0x28, 0x23, 0x30, 0x21, 0x24, 0x3F, 0xFE, 0x20, 0x00
        },
        {
            0x01, 0x00, 0x00, 0x84, 0x3F, 0xFE, 0x22, 0x20, 0x22, 0x28, 0x3F, 0xFC, 0x22, 0x20, 0x23, 0xE0,
            0x20, 0x00, 0x2F, 0xF0, 0x22, 0x20, 0x21, 0x40, 0x20, 0x80, 0x43, 0x60, 0x8C, 0x1E, 0x30, 0x04
        }
    };
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        ssd1306_draw_region(i * w, 3, w, fonts[i], sizeof(fonts[0])); // x轴坐标i*w，y轴坐标3，宽度为16
    }
    for (size_t j = 0; j < sizeof(fonts2) / sizeof(fonts2[0]); j++) {
        ssd1306_draw_region(j * w, 35, w, fonts2[j], sizeof(fonts2[0])); // x轴坐标i*w，y轴坐标35，宽度为16
    }
}

void aht20_init(void)
{
    uint32_t baudrate = I2C_SET_BANDRATE;
    uint32_t hscode = I2C_MASTER_ADDR;
    app_i2c_init_pin();
    errcode_t ret = uapi_i2c_master_init(1, baudrate, hscode);
    if (ret != 0) {
        printf("i2c init failed, ret = %0x\r\n", ret);
    }
    ssd1306_init();
    ssd1306_fill(BLACK);
    ssd1306_set_cursor(0, 0);
    while (aht20_calibrate() != 0) {
        printf("AHT20 sensor init failed!\r\n");
        osal_mdelay(100); // 100ms在判断设备是否复位成功
    }
}

/* 单次采集：触发 -> 等转换完成 -> 读结果 -> 合理性检查 */
static int aht20_read_once(float *temp, float *humi)
{
    if (aht20_start_measure() != 0) {
        printf("AHT20 trigger measure failed\r\n");
        return -1;
    }
    osal_mdelay(AHT20_MEASURE_WAIT_MS); /* 芯片手册要求 >=75ms，原来漏了这步 */
    if (aht20_get_measure_result(temp, humi) != 0) {
        printf("AHT20 read result failed\r\n");
        return -1;
    }
    if (*temp < -40.0f || *temp > 85.0f || *humi < 0.0f || *humi > 100.0f) {
        printf("AHT20 out of range, drop: %.2f / %.2f\r\n", *temp, *humi);
        return -1;
    }
    return 0;
}

/*
 * 带节流的采集：OLED 每 1 秒调用一次本函数刷新，但真实测量 5 秒才做一次。
 * 返回 0 表示拿到了有效值（首次之前返回 -1）。
 */
int aht20_read_environment(float *temp, float *humi)
{
    uint64_t now = uapi_tcxo_get_ms();
    if (g_valid_sample_count == 0 || (now - g_last_sample_ms) >= AHT20_SAMPLE_INTERVAL_MS) {
        float t = 0.0f, h = 0.0f;
        if (aht20_read_once(&t, &h) == 0) {
            t += TEMP_OFFSET_C;
            h += HUMI_OFFSET_RH;
            if (h < 0.0f) {
                h = 0.0f;
            } else if (h > 100.0f) {
                h = 100.0f;
            }
            if (g_valid_sample_count == 0) {
                g_temp_filtered = t;
                g_humi_filtered = h;
            } else {
                g_temp_filtered = g_temp_filtered * (1.0f - FILTER_ALPHA) + t * FILTER_ALPHA;
                g_humi_filtered = g_humi_filtered * (1.0f - FILTER_ALPHA) + h * FILTER_ALPHA;
            }
            g_valid_sample_count++;
            g_last_sample_ms = now;
            g_new_sample = 1;
            printf("AHT20 raw=%.2fC/%.2f%%, filtered=%.2fC/%.2f%%\r\n",
                   t, h, g_temp_filtered, g_humi_filtered);
        }
    }
    if (g_valid_sample_count == 0) {
        return -1;
    }
    *temp = g_temp_filtered;
    *humi = g_humi_filtered;
    return 0;
}

/* 读取并清除「本轮有新采样」标志：上报节奏与 AHT20 采样严格对齐 */
int aht20_take_new_sample(void)
{
    int v = g_new_sample;
    g_new_sample = 0;
    return v;
}

/* 供上报任务取用：拿到的是 OLED 正在显示的那两串字符，不再重新格式化浮点数 */
void aht20_get_report_strings(char *temp_str, size_t temp_len, char *humi_str, size_t humi_len)
{
    if (temp_str != NULL && temp_len > 0) {
        snprintf(temp_str, temp_len, "%s", g_report_temp);
    }
    if (humi_str != NULL && humi_len > 0) {
        snprintf(humi_str, humi_len, "%s", g_report_humi);
    }
}

void aht20_test_task(environment_msg *msg)
{
    /* 每帧清屏，避免数字位数变化时留下残影 */
    ssd1306_fill(BLACK);
    temp_hum_chinese();

    if (aht20_read_environment(&msg->temperature, &msg->humidity) != 0) {
        msg->temperature = 0;
        msg->humidity = 0; /* 上报层会跳过 0 值 */
    }

    /* 精度与上报报文统一为 2 位小数，验收时 OLED 与控制台「最新上报数据」逐位相同 */
    sprintf(g_report_temp, "%.2f", msg->temperature);
    sprintf(g_report_humi, "%.2f", msg->humidity);

    ssd1306_set_cursor(32, 8); /* x坐标为32，y轴坐标为8 */
    int ret = sprintf(g_templine, ":%sC", g_report_temp);
    if (ret < 0) {
        printf("temp failed\r\n");
    }
    ssd1306_draw_string(g_templine, g_font_7x10, WHITE);
    ret = sprintf(g_humiline, ":%s%%", g_report_humi);
    if (ret < 0) {
        printf("humi failed\r\n");
    }
    ssd1306_set_cursor(32, 40); /* x坐标为32，y轴坐标为40 */
    ssd1306_draw_string(g_humiline, g_font_7x10, WHITE);

    /* 第三行：后备箱开/关标记，和按键状态一致 */
    ssd1306_set_cursor(0, 54);
    sprintf(g_statusline, "BOX:%s", key_led_get_box_state() ? "OPEN" : "CLOSE");
    ssd1306_draw_string(g_statusline, g_font_7x10, WHITE);

    ssd1306_update_screen();
}
