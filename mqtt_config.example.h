/*
 * 车载后备箱储物环境监测 —— 连接配置模板
 * 用法：复制本文件为 mqtt_config.h，填入你自己的 WiFi 与华为云三元组参数。
 * mqtt_config.h 已被 .gitignore 忽略，不会上传。
 */
#ifndef MQTT_CONFIG_H
#define MQTT_CONFIG_H

#define ADDRESS          "tcp://YOUR_DEVICE_ID.st1.iotda-device.cn-north-4.myhuaweicloud.com"
#define CLIENTID         "YOUR_DEVICE_ID_mqtt-test_0_0_TIMESTAMP"
#define CONFIG_WIFI_SSID "YOUR_WIFI_SSID"
#define CONFIG_WIFI_PWD  "YOUR_WIFI_PASSWORD"
#define MQTT_USERNAME    "YOUR_DEVICE_ID"
#define MQTT_PASSWORD    "YOUR_HMAC_SHA256_PASSWORD"

#endif /* MQTT_CONFIG_H */
