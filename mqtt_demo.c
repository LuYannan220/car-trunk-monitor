#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "MQTTClient.h"
#include "MQTTClientPersistence.h"
#include "osal_debug.h"
#include "MQTTClient.h"
#include "los_memory.h"
#include "los_task.h"
#include "soc_osal.h"
#include "app_init.h"
#include "common_def.h"
#include "wifi_connect.h"
#include "watchdog.h"
#include "tcxo.h"
#include "ssd1306.h"
#include "ssd1306_fonts.h"
#include "cjson_demo.h"
#include "aht20_test.h"
#include "aht20.h"
#include "pwm_demo.h"
#include "mqtt_demo.h"
#include "car-trunk.h"
#include "mqtt_config.h"  /* 本地连接配置（真实凭据见此，不上传） */

#define TOPIC "MQTT Examples"
#define PAYLOAD "Hello World!"
#define QOS 1

#define MQTT_STA_TASK_PRIO 24
#define MQTT_STA_TASK_STACK_SIZE 0x1000
#define TIMEOUT 10000L
#define MSG_MAX_LEN 28
#define MSG_QUEUE_SIZE 32

/*
 * 车载后备箱储物环境监测：默认只上云 temp / humi（与现有华为云产品模型一致，保证事3 能过）。
 * 如果想把「后备箱开/关」也上云：先在华为云产品模型 environment 服务里
 * 新增 string 类型属性 box_state，再把下面的 0 改成 1。
 */
#define REPORT_BOX_STATE 0

static unsigned long g_msg_queue;
volatile MQTTClient_deliveryToken deliveredtoken;
char *g_username = MQTT_USERNAME; // deviceId or nodeId（凭据见 mqtt_config.h）
char *g_password = MQTT_PASSWORD; // 凭据见 mqtt_config.h
MQTTClient client;
extern int MQTTClient_init(void);

void delivered(void *context, MQTTClient_deliveryToken dt)
{
    unused(context);
    printf("Message with token value %d delivery confirmed\r\n", dt);
    deliveredtoken = dt;
}
int msgArrved(void *context, char *topic_name, int topic_len, MQTTClient_message *message)
{
    unused(context);
    unused(topic_len);
    MQTT_msg *receive_msg = osal_kmalloc(sizeof(MQTT_msg), 0);
    if (receive_msg == NULL) {
        return -1;
    }
    memset(receive_msg, 0, sizeof(MQTT_msg));
    printf("mqtt_message_arrive() success, the topic is %s, the payload is %s \n", topic_name, message->payload);
    /* payload 由 MQTT 库在回调返回后回收，必须自己复制一份再放进队列 */
    char *payload_copy = osal_kmalloc((uint32_t)message->payloadlen + 1, 0);
    if (payload_copy == NULL) {
        osal_kfree(receive_msg);
        return -1;
    }
    memcpy(payload_copy, message->payload, (uint32_t)message->payloadlen);
    payload_copy[message->payloadlen] = '\0';
    receive_msg->msg_type = EN_MSG_PARS;
    receive_msg->receive_payload = payload_copy;
    /* 非阻塞：本回调在 MQTT 接收线程上下文，队列满时绝不能永久阻塞该线程 */
    uint32_t ret = osal_msg_queue_write_copy(g_msg_queue, receive_msg, sizeof(MQTT_msg), 0);
    if (ret != 0) {
        printf("ret = %#x\r\n", ret);
        osal_kfree(payload_copy);
        osal_kfree(receive_msg);
        return -1;
    }
    osal_kfree(receive_msg); /* 队列是值拷贝，本地结构可释放，原来这里漏了 free */
    return 1;
}

void connlost(void *context, char *cause)
{
    unused(context);
    printf("mqtt_connection_lost() error, cause: %s\n", cause);
}

int mqtt_subscribe(const char *topic)
{
    printf("subscribe start\r\n");
    MQTTClient_subscribe(client, topic, QOS);
    return 0;
}

int mqtt_publish(const char *topic, MQTT_msg *report_msg)
{
    MQTTClient_message pubmsg = MQTTClient_message_initializer;
    MQTTClient_deliveryToken token;
    int rc = 0;
    char buf[160];
#if REPORT_BOX_STATE
    snprintf(buf, sizeof(buf),
             "{\"services\":[{\"service_id\":\"environment\",\"properties\":{\"temp\":\"%s\",\"humi\":\"%s\",\"box_state\":\"%s\"}}]}",
             report_msg->temp, report_msg->humi,
             key_led_get_box_state() ? "OPEN" : "CLOSE");
#else
    /* service_id / 属性名必须与华为云产品模型一致；值直接复用 OLED 显示的那两串，
       不再 atof 后重新格式化，避免 OLED 与控制台「最新上报数据」出现尾数差异 */
    snprintf(buf, sizeof(buf), "{\"services\":[{\"service_id\":\"environment\",\"properties\":{\"temp\":\"%s\",\"humi\":\"%s\"}}]}",
             report_msg->temp, report_msg->humi);
#endif
    char *msg = buf;
    pubmsg.payload = msg;
    pubmsg.payloadlen = (int)strlen(msg);
    pubmsg.qos = QOS;
    pubmsg.retained = 0;
    rc = MQTTClient_publishMessage(client, topic, &pubmsg, &token);
    if (rc != MQTTCLIENT_SUCCESS) {
        printf("mqtt_publish failed\r\n");
    }
    printf("mqtt_publish(), the payload is %s, the topic is %s\r\n", msg, topic);
    //osal_kfree(msg);
    //msg = NULL;
    return rc;
}

/* 连接选项提成静态，断线时复用同一 client 重连，不重新 MQTTClient_create，避免句柄泄漏 */
static MQTTClient_connectOptions g_conn_opts = MQTTClient_connectOptions_initializer;

int mqtt_connect(void)
{
    int rc;
    printf("start mqtt sync subscribe...\r\n");
    MQTTClient_init();
    MQTTClient_create(&client, ADDRESS, CLIENTID, MQTTCLIENT_PERSISTENCE_NONE, NULL);
    g_conn_opts.keepAliveInterval = 120; // 保持间隔为120秒，每120秒发送一次消息
    g_conn_opts.cleansession = 1;
    /* 初始化器默认 connectTimeout=30s：断网时 MQTT 任务会持全局锁僵住半分钟，
       足以让整板看起来「卡死」。压到 5 秒，掉线后能快速退回正常循环。 */
    g_conn_opts.connectTimeout = 5;
    if (g_username != NULL) {
        g_conn_opts.username = g_username;
        g_conn_opts.password = g_password;
    }
    MQTTClient_setCallbacks(client, NULL, connlost, msgArrved, delivered);
    if ((rc = MQTTClient_connect(client, &g_conn_opts)) != MQTTCLIENT_SUCCESS) {
        printf("Failed to connect, return code %d\n", rc);
        return -1;
    }
    printf("connect success\r\n");
    return rc;
}

/* 10 分钟连续运行兜底：链路意外断开时自动重连，返回 0 表示可继续上报。
   加最小间隔，避免弱网下每 5 秒就重连一次把 socket / 线程资源打爆。 */
#define RECONNECT_MIN_INTERVAL_MS 10000
static uint64_t g_last_reconnect_ms = 0;

static int mqtt_ensure_connected(void)
{
    if (MQTTClient_isConnected(client)) {
        return 0;
    }
    uint64_t now = uapi_tcxo_get_ms();
    if ((g_last_reconnect_ms != 0) && (now - g_last_reconnect_ms < RECONNECT_MIN_INTERVAL_MS)) {
        return -1;  /* 冷却期内直接丢弃本条，不做无谓的连接尝试 */
    }
    g_last_reconnect_ms = now;
    printf("mqtt link down, reconnecting...\r\n");
    if (MQTTClient_connect(client, &g_conn_opts) != MQTTCLIENT_SUCCESS) {
        printf("mqtt reconnect failed\r\n");
        return -1;
    }
    printf("mqtt reconnect success\r\n");
    return 0;
}

int mqtt_task(void)
{
    MQTT_msg *report_msg = osal_kmalloc(sizeof(MQTT_msg), 0);
    int ret = 0;
    uint32_t resize = sizeof(MQTT_msg);
    char *beep_status = NULL;
    if (report_msg == NULL) {
        printf("mqtt_task: alloc report_msg failed\r\n");
        return -1;
    }
    wifi_connect(CONFIG_WIFI_SSID, CONFIG_WIFI_PWD);
    ret = mqtt_connect();
    if (ret != 0) {
        printf("connect failed, result %d\n", ret);
    }
    osal_msleep(1000); // 1000等待连接成功
    char *cmd_topic = combine_strings(3, "$oc/devices/", g_username, "/sys/commands/#");
    ret = mqtt_subscribe(cmd_topic);
    if (ret < 0) {
        printf("subscribe topic error, result %d\n", ret);
    }
    char *report_topic = combine_strings(3, "$oc/devices/", g_username, "/sys/properties/report");
    while (1) {
        ret = osal_msg_queue_read_copy(g_msg_queue, report_msg, &resize, OSAL_WAIT_FOREVER);
        if (ret != 0) {
            /* 原来这里 break 会让上报任务直接退出，之后再也不上云。
               队列偶发读失败属可恢复错误，必须留在循环里。 */
            printf("queue_read ret = %#x\r\n", ret);
            resize = sizeof(MQTT_msg);
            osal_msleep(100);
            continue;
        }
        if (report_msg != NULL) {
            printf("report_msg->msg_type = %d, report_msg->temp = %s\r\n", report_msg->msg_type, report_msg->temp);
            switch (report_msg->msg_type) {
                case EN_MSG_PARS:
                    beep_status = parse_json(report_msg->receive_payload);
                    if (beep_status != NULL) {
                        pwm_task(beep_status);
                        free(beep_status);
                    }
                    if (report_msg->receive_payload != NULL) {
                        osal_kfree(report_msg->receive_payload);
                        report_msg->receive_payload = NULL;
                    }
                    break;
                case EN_MSG_REPORT:
                    if (mqtt_ensure_connected() == 0) {
                        mqtt_publish(report_topic, report_msg);
                    } else {
                        /* 重连失败：丢弃这条旧报文并稍等再试，不让队列堆积 */
                        osal_msleep(2000);
                    }
                    break;
                default:
                    break;
            }
            /* 这里绝不能 free(report_msg)：下一轮队列读取还要用同一块缓冲，
               原来每处理一条消息就释放，属于 use-after-free，会造成随机死机/灯乱闪 */
        }
        /* 队列读本身是 OSAL_WAIT_FOREVER 阻塞，有消息才醒；
           原来这里多睡 1 秒会把 publish 推迟最多 1 秒，破坏 5 秒节拍 */
    }
    osal_kfree(report_msg);
    return ret;
}

void environment_task_entry(void)
{
    MQTT_msg *mqtt_msg;
    environment_msg aht_msg;
    mqtt_msg = osal_kmalloc(sizeof(MQTT_msg), 0);
    // 检查内存分配
    if (mqtt_msg == NULL) {
        printf("Memory allocation failed\r\n");
    }
    aht20_init();
    pwm_init();
    /* 后备箱监测节奏：OLED 每 1 秒刷新，AHT20 每 5 秒真实采一次，云端每 5 秒收一条。
       上报直接绑定「本轮完成新采样」事件，OLED 与云端永远来自同一次采样，无时间窗口。 */
    while (1) {
        aht20_test_task(&aht_msg); /* 刷新 OLED，并把显示用的字符串缓存在 aht20 模块 */
        mqtt_msg->msg_type = EN_MSG_REPORT;
        if (aht20_take_new_sample() && (mqtt_msg != NULL) &&
            (aht_msg.temperature != 0) && (aht_msg.humidity != 0)) {
            /* 取 OLED 正在显示的同一份字符串：OLED / 串口 / 云端三者逐位相同 */
            aht20_get_report_strings(mqtt_msg->temp, sizeof(mqtt_msg->temp),
                                     mqtt_msg->humi, sizeof(mqtt_msg->humi));
            printf("trunk temp = %s C, humi = %s %%\r\n", mqtt_msg->temp, mqtt_msg->humi);
            /* 非阻塞写：队列满就丢这一条，绝不卡死采集任务导致 OLED 停止刷新 */
            uint32_t ret = osal_msg_queue_write_copy(g_msg_queue, mqtt_msg, sizeof(MQTT_msg), 0);
            if (ret != 0) {
                printf("queue full, drop one report: %#x\r\n", ret);
            }
        }
        osal_msleep(1000); // 1000ms 刷新一次 OLED 与后备箱状态
    }
    osal_kfree(mqtt_msg);
}

static void mqtt_sample_entry(void)
{
    uint32_t ret;
    uapi_watchdog_disable();
    ret = osal_msg_queue_create("name", MSG_QUEUE_SIZE, &g_msg_queue, 0, MSG_MAX_LEN);
    if (ret != OSAL_SUCCESS) {
        printf("create queue failure!,error:%x\n", ret);
    }
    printf("create the queue success! queue_id = %d\n", g_msg_queue);
    osal_task *task_handle = NULL;
    osal_task *env_task_handle = NULL;
    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)mqtt_task, 0, "MqttDemoTask", MQTT_STA_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        osal_kthread_set_priority(task_handle, MQTT_STA_TASK_PRIO);
        osal_kfree(task_handle);
    }
    env_task_handle =
        osal_kthread_create((osal_kthread_handler)environment_task_entry, 0, "EnvDemoTask", MQTT_STA_TASK_STACK_SIZE);
    if (env_task_handle != NULL) {
        osal_kthread_set_priority(env_task_handle, MQTT_STA_TASK_PRIO);
        osal_kfree(env_task_handle);
    }
    osal_kthread_unlock();
    key_led_entry();
}

/* Run the udp_client_sample_task. */
app_run(mqtt_sample_entry);