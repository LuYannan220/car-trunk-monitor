/*
 * 汽车后备箱储物环境监测 —— 华为云 IoTDA 上报模块（新增）
 * 结构参考官方示例 vendor\HiHope_NearLink_DK_WS63E_V03\demo\mqtt
 */
#ifndef CAR_TRUNK_CLOUD_H
#define CAR_TRUNK_CLOUD_H

#include <stdint.h>

typedef enum {
    EN_MSG_PARS = 1,     /* 云端下发命令（本项目暂不处理） */
    EN_MSG_REPORT = 2,   /* 上报温湿度 */
} en_msg_type_t;

typedef struct {
    int msg_type;
    char temp[10];
    char humi[10];
    char *receive_payload;
} MQTT_msg;

/* 1 = WiFi 与 MQTT 都已连上，可以上报 */
extern volatile uint8_t g_cloud_connected;

/* 新增：OLED显示MQTT阶段，例如 MQTT CONN / MQTT ERR 4 */
const char *car_trunk_cloud_status(void);

/* 启动云上报：建消息队列 + 起一个任务做 WiFi 连接、MQTT 连接、循环上报 */
void car_trunk_cloud_start(void);

/* 传感器任务调用：把一次温湿度读数丢进队列，由云任务负责发出去 */
int car_trunk_cloud_report(float temp, float humi);

#endif /* CAR_TRUNK_CLOUD_H */
