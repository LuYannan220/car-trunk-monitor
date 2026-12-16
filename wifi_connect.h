/**
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2022-2023. All rights reserved.
 *
 * Description: Application core main function for standard \n
 *
 * History: \n
 * 2022-07-27, Create file. \n
 */

#ifndef WIFI_CONNECT_H
#define WIFI_CONNECT_H

#include <stdint.h>

int wifi_connect(const char *ssid, const char *psk);

/* 新增：给OLED显示WiFi当前阶段，避免只能靠串口排查 */
const char *wifi_diag(void);

#endif