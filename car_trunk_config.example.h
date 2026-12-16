/*
 * 汽车后备箱储物环境监测 —— 本地连接配置模板（提交到仓库的版本）
 *
 * 使用方法：
 *   1. 复制本文件，重命名为 car_trunk_config.h
 *   2. 把下面每一项改成你自己的真实值
 *   3. car_trunk_config.h 已被 .gitignore 忽略，不会被上传
 *
 * 所有敏感信息（WiFi 密码、华为云设备密钥）都只放在 car_trunk_config.h 里。
 */
#ifndef CAR_TRUNK_CONFIG_H
#define CAR_TRUNK_CONFIG_H

/* ======== WiFi（设备要连接的路由器，需 2.4G） ======== */
#define CAR_TRUNK_WIFI_SSID      "YOUR_WIFI_SSID"
#define CAR_TRUNK_WIFI_PWD       "YOUR_WIFI_PASSWORD"

/* ======== 华为云 IoTDA 设备接入信息（控制台 设备详情 → MQTT连接参数） ======== */
/* 设备接入域名 + 1883 端口 */
#define CAR_TRUNK_MQTT_ADDR      "tcp://YOUR_DEVICE_ID.st1.iotda-device.cn-north-4.myhuaweicloud.com:1883"
/* client_id = 设备ID_0_0_时间戳 */
#define CAR_TRUNK_CLIENT_ID      "YOUR_DEVICE_ID_0_0_TIMESTAMP"
/* username = 设备ID */
#define CAR_TRUNK_USERNAME       "YOUR_DEVICE_ID"
/* password = HMAC-SHA256(时间戳, 设备密钥)，用控制台的"生成密码"工具得到 */
#define CAR_TRUNK_PASSWORD       "YOUR_HMAC_SHA256_PASSWORD"

/* ======== 板载热点（可选，验收时方便认出自己的板子） ======== */
#define CAR_TRUNK_AP_SSID        "YOUR_AP_SSID"
#define CAR_TRUNK_AP_PWD         "YOUR_AP_PASSWORD"

#endif /* CAR_TRUNK_CONFIG_H */
