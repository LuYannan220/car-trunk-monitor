/*
 * 汽车后备箱储物环境监测 —— 华为云 IoTDA 上报模块（新增）
 * 参考官方示例 vendor\HiHope_NearLink_DK_WS63E_V03\demo\mqtt\mqtt_demo.c 改写：
 *   - 去掉蜂鸣器命令处理
 *   - service_id 改成任务书要求的 Terminal
 *   - 上报周期 5 秒（由上层控制，本模块只管发）
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "MQTTClient.h"
#include "MQTTClientPersistence.h"
#include "osal_debug.h"
#include "los_memory.h"
#include "los_task.h"
#include "soc_osal.h"
#include "app_init.h"
#include "common_def.h"
#include "wifi_connect.h"
#include "cjson_demo.h"
#include "car_trunk_cloud.h"
#include "car_trunk_ap.h"
/* 连接参数（WiFi / 华为云密钥）统一放在本地 car_trunk_config.h，
 * 该文件被 .gitignore 忽略，不会上传；模板见 car_trunk_config.example.h */
#include "car_trunk_config.h"

#define CAR_TRUNK_SERVICE_ID     "Terminal"         /* 任务书规定的 service_id */
#define CAR_TRUNK_REPORT_TOPIC   "$oc/devices/" CAR_TRUNK_USERNAME "/sys/properties/report"
#define CAR_TRUNK_CMD_TOPIC      "$oc/devices/" CAR_TRUNK_USERNAME "/sys/commands/#"

#define CLOUD_TASK_PRIO         24
#define CLOUD_TASK_STACK_SIZE   0x2000
#define CLOUD_QUEUE_DEPTH       8
#define CLOUD_TIMEOUT           10000L
#define CLOUD_QOS               1

volatile uint8_t g_cloud_connected = 0;

/* 新增：OLED云端状态，最多19个字符 */
static volatile char g_cloud_status[20] = "CLOUD BOOT";

const char *car_trunk_cloud_status(void)
{
    return (const char *)g_cloud_status;
}

static void cloud_set_status(const char *text)
{
    size_t len;
    if (text == NULL) {
        return;
    }
    len = strlen(text);
    if (len >= sizeof(g_cloud_status)) {
        len = sizeof(g_cloud_status) - 1;
    }
    (void)memcpy_s((char *)g_cloud_status, sizeof(g_cloud_status), text, len);
    g_cloud_status[len] = '\0';
}

/* 新增：wifi_connect.c里的WiFi初始化状态查询函数，这里先声明，用于开热点前等待底层就绪 */
extern int wifi_is_wifi_inited(void);

static unsigned long g_msg_queue;
static MQTTClient g_client;
extern int MQTTClient_init(void);

static void cloud_delivered(void *context, MQTTClient_deliveryToken dt)
{
    unused(context);
    unused(dt);
}

static int cloud_msg_arrived(void *context, char *topic_name, int topic_len, MQTTClient_message *message)
{
    unused(context);
    unused(message);
    printf("[CAR_TRUNK] cloud cmd on %s (len %d), ignored\r\n", topic_name, topic_len);
    return 1;
}

static void cloud_conn_lost(void *context, char *cause)
{
    unused(context);
    printf("[CAR_TRUNK] mqtt connection lost: %s\r\n", cause);
    g_cloud_connected = 0;
}

/* 上报一次温湿度 */
static int cloud_publish(MQTT_msg *report_msg)
{
    MQTTClient_message pubmsg = MQTTClient_message_initializer;
    MQTTClient_deliveryToken token;
    int rc;
    char *msg = make_json(CAR_TRUNK_SERVICE_ID, report_msg->temp, report_msg->humi);
    if (msg == NULL) {
        return -1;
    }
    pubmsg.payload = msg;
    pubmsg.payloadlen = (int)strlen(msg);
    pubmsg.qos = CLOUD_QOS;
    pubmsg.retained = 0;
    rc = MQTTClient_publishMessage(g_client, CAR_TRUNK_REPORT_TOPIC, &pubmsg, &token);
    printf("[CAR_TRUNK] report %s -> %s\r\n", msg, (rc == MQTTCLIENT_SUCCESS) ? "OK" : "FAILED");
    osal_kfree(msg);
    return rc;
}

static int cloud_mqtt_connect(void)
{
    MQTTClient_connectOptions conn_opts = MQTTClient_connectOptions_initializer;
    int rc;
    cloud_set_status("MQTT CONN"); /* 说明：WiFi已通，正在连华为云 */
    MQTTClient_init();
    MQTTClient_create(&g_client, CAR_TRUNK_MQTT_ADDR, CAR_TRUNK_CLIENT_ID,
                      MQTTCLIENT_PERSISTENCE_NONE, NULL);
    conn_opts.keepAliveInterval = 120;
    conn_opts.cleansession = 1;
    conn_opts.username = CAR_TRUNK_USERNAME;
    conn_opts.password = CAR_TRUNK_PASSWORD;
    MQTTClient_setCallbacks(g_client, NULL, cloud_conn_lost, cloud_msg_arrived, cloud_delivered);
    rc = MQTTClient_connect(g_client, &conn_opts);
    if (rc != MQTTCLIENT_SUCCESS) {
        char status[20];
        printf("[CAR_TRUNK] mqtt connect failed, rc = %d\r\n", rc);
        (void)snprintf(status, sizeof(status), "MQTT ERR %d", rc); /* 说明：OLED显示错误码 */
        cloud_set_status(status);
        MQTTClient_destroy(&g_client);
        return -1;
    }
    cloud_set_status("CLOUD OK");
    printf("[CAR_TRUNK] mqtt connect success\r\n");
    return 0;
}

static void cloud_task(void)
{
    MQTT_msg report_msg;
    uint32_t msg_size = sizeof(MQTT_msg);
    /* 说明：热点先关闭，避免AP+STA并发时影响手机热点连接；需要自建热点时再恢复这段。 */
#if 0
    uint8_t ap_started = 0;   /* 新增：记录板载热点是否已成功开启，避免重复enable */
    uint8_t ap_retry = 0;     /* 新增：开机阶段热点重试次数 */
#endif

    /* 新增：先等WiFi底层初始化完成，否则会报 Softap is enabled or Wi-Fi is not initialized */
    cloud_set_status("WIFI WAIT");
    while (wifi_is_wifi_inited() == 0) {
        osal_msleep(100);
    }

#if 0
    /* 改：热点不依赖随身WiFi和华为云，开机先尝试开启，手机随时能连自建热点 */
    for (ap_retry = 0; (ap_retry < 10) && (ap_started == 0); ap_retry++) {
        if (car_trunk_softap_start() == 0) {
            ap_started = 1;
        } else {
            osal_msleep(500);   /* WiFi底层可能还没初始化完，0.5秒后重试 */
        }
    }
#endif

    cloud_set_status("WIFI CONN");
    while (wifi_connect(CAR_TRUNK_WIFI_SSID, CAR_TRUNK_WIFI_PWD) != 0) {
        cloud_set_status("WIFI RETRY");
        printf("[CAR_TRUNK] wifi connect failed, retry in 3s\r\n");
        osal_msleep(3000);
    }
    cloud_set_status("WIFI OK");
    printf("[CAR_TRUNK] wifi connected\r\n");

#if 0
    /* 改：如果开机时热点没开成功，连上随身WiFi后再补开一次；已经开了就不重复 */
    if (ap_started == 0) {
        if (car_trunk_softap_start() == 0) {
            ap_started = 1;
        } else {
            printf("[CAR_TRUNK] softap start failed (不影响上云)\r\n");
        }
    }
#endif

    while (cloud_mqtt_connect() != 0) {
        cloud_set_status("MQTT RETRY");
        printf("[CAR_TRUNK] mqtt retry in 3s\r\n");
        osal_msleep(3000);
    }
    /* 订阅命令主题：本项目不处理命令，订阅只为避免云端提示"设备未订阅" */
    MQTTClient_subscribe(g_client, CAR_TRUNK_CMD_TOPIC, CLOUD_QOS);
    g_cloud_connected = 1;

    while (1) {
        if (osal_msg_queue_read_copy(g_msg_queue, &report_msg, &msg_size, OSAL_WAIT_FOREVER) != OSAL_SUCCESS) {
            printf("[CAR_TRUNK] queue read failed\r\n");
            osal_msleep(500);
            msg_size = sizeof(MQTT_msg);
            continue;
        }
        if (report_msg.msg_type == EN_MSG_REPORT) {
            if (cloud_publish(&report_msg) != MQTTCLIENT_SUCCESS) {
                g_cloud_connected = 0;   /* 发失败就重新连 */
                cloud_set_status("PUB RETRY");
                while (cloud_mqtt_connect() != 0) {
                    osal_msleep(3000);
                }
                g_cloud_connected = 1;
                cloud_set_status("CLOUD OK");
            }
        }
        msg_size = sizeof(MQTT_msg);
    }
}

void car_trunk_cloud_start(void)
{
    osal_task *task_handle = NULL;
    uint32_t ret = osal_msg_queue_create("car_trunkq", CLOUD_QUEUE_DEPTH, &g_msg_queue, 0, sizeof(MQTT_msg));
    if (ret != OSAL_SUCCESS) {
        printf("[CAR_TRUNK] create queue failed, ret = %#x\r\n", ret);
        return;
    }
    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)cloud_task, 0, "CloudTask", CLOUD_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        osal_kthread_set_priority(task_handle, CLOUD_TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();
}

int car_trunk_cloud_report(float temp, float humi)
{
    MQTT_msg msg;
    if (g_cloud_connected == 0) {
        return -1;                 /* 没联网就不占队列 */
    }
    memset(&msg, 0, sizeof(msg));
    msg.msg_type = EN_MSG_REPORT;
    snprintf(msg.temp, sizeof(msg.temp), "%.1f", temp);
    snprintf(msg.humi, sizeof(msg.humi), "%.0f", humi);
    return (osal_msg_queue_write_copy(g_msg_queue, &msg, sizeof(MQTT_msg), 0) == OSAL_SUCCESS) ? 0 : -1;
}
