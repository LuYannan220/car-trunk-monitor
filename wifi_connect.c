/**
 * Copyright (c) HiSilicon (Shanghai) Technologies Co., Ltd. 2022-2023. All rights reserved.
 *
 * Description: Application core main function for standard \n
 *
 * History: \n
 * 2022-07-27, Create file. \n
 */

#include "lwip/netifapi.h"
#include "wifi_hotspot.h"
#include "wifi_hotspot_config.h"
#include "td_base.h"
#include "td_type.h"
#include "stdlib.h"
#include "uart.h"
#include "cmsis_os2.h"
#include "app_init.h"
#include "soc_osal.h"
#include "lwip/nettool/misc.h"
#include "wifi_connect.h"
#include <stdio.h> /* 新增：把WiFi失败原因码显示到OLED */

#define WIFI_IFNAME_MAX_SIZE 16
#define WIFI_MAX_SSID_LEN 33
#define WIFI_SCAN_AP_LIMIT 64
#define WIFI_MAC_LEN 6
#define WIFI_STA_SAMPLE_LOG "[WIFI_STA_SAMPLE]"
#define WIFI_NOT_AVALLIABLE 0
#define WIFI_AVALIABE 1
#define WIFI_GET_IP_MAX_COUNT 300

#define WIFI_TASK_PRIO (osPriority_t)(13)
#define WIFI_TASK_DURATION_MS 2000
#define WIFI_TASK_STACK_SIZE 0x1000

static td_void wifi_scan_state_changed(td_s32 state, td_s32 size);
static td_void wifi_connection_changed(td_s32 state, const wifi_linked_info_stru *info, td_s32 reason_code);

wifi_event_stru wifi_event_cb = {
    .wifi_event_connection_changed = wifi_connection_changed,
    .wifi_event_scan_state_changed = wifi_scan_state_changed,
};

enum {
    WIFI_STA_SAMPLE_INIT = 0,     /* 0:初始态 */
    WIFI_STA_SAMPLE_SCANING,      /* 1:扫描中 */
    WIFI_STA_SAMPLE_SCAN_DONE,    /* 2:扫描完成 */
    WIFI_STA_SAMPLE_FOUND_TARGET, /* 3:匹配到目标AP */
    WIFI_STA_SAMPLE_CONNECTING,   /* 4:连接中 */
    WIFI_STA_SAMPLE_CONNECT_DONE, /* 5:关联成功 */
    WIFI_STA_SAMPLE_GET_IP,       /* 6:获取IP */
} g_wifi_state_enum;

static td_u8 g_wifi_state = WIFI_STA_SAMPLE_INIT;

/* 新增：OLED诊断字符串，最多19个字符，防止刷屏 */
static volatile char g_wifi_diag[20] = "WIFI BOOT";

/* 新增：保存最近一次连接失败原因码，并让OLED停留显示 */
static volatile char g_last_fail[20] = "CONN FAIL";
static volatile td_u32 g_fail_hold = 0;

const char *wifi_diag(void)
{
    return (const char *)g_wifi_diag;
}

static void wifi_set_diag(const char *text)
{
    if (text == TD_NULL) {
        return;
    }
    size_t len = strlen(text);
    if (len >= sizeof(g_wifi_diag)) {
        len = sizeof(g_wifi_diag) - 1;
    }
    (void)memcpy_s((char *)g_wifi_diag, sizeof(g_wifi_diag), text, len);
    g_wifi_diag[len] = '\0';
}

/*****************************************************************************
  STA 扫描事件回调函数
*****************************************************************************/
static td_void wifi_scan_state_changed(td_s32 state, td_s32 size)
{
    UNUSED(state);
    UNUSED(size);
    PRINT("%s::Scan done!.\r\n", WIFI_STA_SAMPLE_LOG);
    wifi_set_diag("SCAN DONE"); /* 说明：OLED显示扫描完成 */
    g_wifi_state = WIFI_STA_SAMPLE_SCAN_DONE;
    return;
}

/*****************************************************************************
  STA 关联事件回调函数
*****************************************************************************/
static td_void wifi_connection_changed(td_s32 state, const wifi_linked_info_stru *info, td_s32 reason_code)
{
    UNUSED(info);

    if (state == WIFI_NOT_AVALLIABLE) {
        PRINT("%s::Connect fail!. reason=%d, try agin !\r\n", WIFI_STA_SAMPLE_LOG, (int)reason_code);
        /* 说明：显示具体原因码，例如15通常是握手/密码/加密方式不匹配 */
        (void)snprintf((char *)g_last_fail, sizeof(g_last_fail), "FAIL R%d", (int)reason_code);
        wifi_set_diag((const char *)g_last_fail);
        g_fail_hold = 500; /* 约5秒，避免马上被SCAN覆盖 */
        g_wifi_state = WIFI_STA_SAMPLE_INIT;
    } else {
        PRINT("%s::Connect succ!.\r\n", WIFI_STA_SAMPLE_LOG);
        wifi_set_diag("ASSOC OK"); /* 说明：已关联，正在获取IP */
        g_wifi_state = WIFI_STA_SAMPLE_CONNECT_DONE;
    }
}

/* 新增：和官方STA示例一致，按指定SSID扫描；当前直连方案暂不使用，保留备用 */
__attribute__((unused)) static td_s32 example_sta_scan_ssid(const char *ssid)
{
    wifi_scan_params_stru scan_params = {0};
    td_s32 ret;

    ret = memcpy_s(scan_params.ssid, sizeof(scan_params.ssid), ssid, strlen(ssid) + 1);
    if (ret != EOK) {
        return -1;
    }
    scan_params.scan_type = WIFI_SSID_SCAN;
    scan_params.ssid_len = (td_u8)strlen(ssid);
    scan_params.ssid[scan_params.ssid_len] = '\0';
    return wifi_sta_scan_advance(&scan_params);
}

/*****************************************************************************
  STA 匹配目标AP
*****************************************************************************/
td_s32 example_get_match_network(wifi_sta_config_stru *expected_bss, const char *ssid, const char *psk)
{
    td_s32 ret;
    td_u32 num = 64; /* 64:扫描到的Wi-Fi网络数量 */
    // td_char ssid[] = "test";
    // td_char key[] = "WIFI_PASSWORD"; /* 待连接的网络接入密码 */
    td_bool find_ap = TD_FALSE;
    td_u8 bss_index;
    /* 获取扫描结果 */
    td_u32 scan_len = sizeof(wifi_scan_info_stru) * WIFI_SCAN_AP_LIMIT;
    wifi_scan_info_stru *result = osal_kmalloc(scan_len, OSAL_GFP_ATOMIC);
    if (result == TD_NULL) {
        return -1;
    }
    memset_s(result, scan_len, 0, scan_len);
    ret = wifi_sta_get_scan_info(result, &num);
    if (ret != 0) {
        osal_kfree(result);
        return -1;
    }
    /* 筛选扫描到的Wi-Fi网络，选择待连接的网络 */
    for (bss_index = 0; bss_index < num; bss_index++) {
        if (strlen(ssid) == strlen(result[bss_index].ssid)) {
            if (memcmp(ssid, result[bss_index].ssid, strlen(ssid)) == 0) {
                find_ap = TD_TRUE;
                break;
            }
        }
    }
    /* 未找到待连接AP,可以继续尝试扫描或者退出 */
    if (find_ap == TD_FALSE) {
        osal_kfree(result);
        return -1;
    }
    /* 找到网络后复制网络信息和接入密码 */
    if (memcpy_s(expected_bss->ssid, WIFI_MAX_SSID_LEN, ssid, strlen(ssid)) != 0) {
        osal_kfree(result);
        return -1;
    }
    if (memcpy_s(expected_bss->bssid, WIFI_MAC_LEN, result[bss_index].bssid, WIFI_MAC_LEN) != 0) {
        osal_kfree(result);
        return -1;
    }
    expected_bss->security_type = result[bss_index].security_type;
    if (memcpy_s(expected_bss->pre_shared_key, WIFI_MAX_SSID_LEN, psk, strlen(psk)) != 0) {
        osal_kfree(result);
        return -1;
    }
    expected_bss->ip_type = 1; /* 1：IP类型为动态DHCP获取 */
    osal_kfree(result);
    return 0;
}

/*****************************************************************************
  STA 关联状态查询
*****************************************************************************/
__attribute__((unused)) td_bool example_check_connect_status(td_void) /* 说明：保留官方函数，避免-Werror未使用报错 */
{
    td_u8 index;
    wifi_linked_info_stru wifi_status;
    /* 获取网络连接状态，共查询5次，每次间隔500ms */
    for (index = 0; index < 5; index++) {
        (void)osDelay(50); /* 50: 延时500ms */
        memset_s(&wifi_status, sizeof(wifi_linked_info_stru), 0, sizeof(wifi_linked_info_stru));
        if (wifi_sta_get_ap_info(&wifi_status) != 0) {
            continue;
        }
        if (wifi_status.conn_state == 1) {
            return 0; /* 连接成功退出循环 */
        }
    }
    return -1;
}

/*****************************************************************************
  STA DHCP状态查询
*****************************************************************************/
td_bool example_check_dhcp_status(struct netif *netif_p, td_u32 *wait_count)
{
    if ((ip_addr_isany(&(netif_p->ip_addr)) == 0) && (*wait_count <= WIFI_GET_IP_MAX_COUNT)) {
        /* DHCP成功 */
        PRINT("%s::STA DHCP success.\r\n", WIFI_STA_SAMPLE_LOG);
        wifi_set_diag("IP OK"); /* 说明：WiFi已拿到IP，接下来由云任务连MQTT */
        return 0;
    }

    if (*wait_count > WIFI_GET_IP_MAX_COUNT) {
        PRINT("%s::STA DHCP timeout, try again !.\r\n", WIFI_STA_SAMPLE_LOG);
        wifi_set_diag("DHCP TIMEOUT");
        *wait_count = 0;
        g_wifi_state = WIFI_STA_SAMPLE_INIT;
    }
    return -1;
}

td_s32 example_sta_function(const char *ssid, const char *psk)
{
    td_char ifname[WIFI_IFNAME_MAX_SIZE + 1] = "wlan0"; /* 创建的STA接口名 */
    wifi_sta_config_stru expected_bss = {0};            /* 连接请求信息 */
    struct netif *netif_p = TD_NULL;
    td_u32 wait_count = 0;
    td_u32 connect_wait = 0; /* 新增：连接超时计数 */

    /* 新增：先关闭可能残留的热点模式，避免AP/STA并发导致连接异常 */
    (void)wifi_softap_disable();

    /* 创建STA接口 */
    if (wifi_sta_enable() != 0) {
        return -1;
    }
    PRINT("%s::STA enable succ.\r\n", WIFI_STA_SAMPLE_LOG);

    do {
        (void)osDelay(1); /* 1: 等待10ms后判断状态 */
        if (g_wifi_state == WIFI_STA_SAMPLE_INIT) {
            /* 说明：失败原因码先停留约5秒，避免一闪而过 */
            if (g_fail_hold > 0) {
                wifi_set_diag((const char *)g_last_fail);
                g_fail_hold--;
                (void)osDelay(10);
                continue;
            }

            PRINT("%s::Direct connect start: %s\r\n", WIFI_STA_SAMPLE_LOG, ssid);
            wifi_set_diag("CONNECT..."); /* 说明：跳过扫描回调，直接发起连接 */
            connect_wait = 0;
            wait_count = 0;
            memset_s(&expected_bss, sizeof(expected_bss), 0, sizeof(expected_bss));
            if (memcpy_s(expected_bss.ssid, sizeof(expected_bss.ssid), ssid, strlen(ssid)) != 0 ||
                memcpy_s(expected_bss.pre_shared_key, sizeof(expected_bss.pre_shared_key), psk, strlen(psk)) != 0) {
                wifi_set_diag("CFG FAIL");
                g_wifi_state = WIFI_STA_SAMPLE_INIT;
                continue;
            }
            /* 手机热点常用WPA2/WPA混合加密；bssid和channel留空，由驱动自动扫描/选择 */
            expected_bss.security_type = WIFI_SEC_TYPE_WPA2_WPA_PSK_MIX;
            expected_bss.ip_type = DHCP;
            g_wifi_state = WIFI_STA_SAMPLE_CONNECTING;

            if (wifi_sta_connect(&expected_bss) != 0) {
                wifi_set_diag("CONN API FAIL");
                g_fail_hold = 300;
                g_wifi_state = WIFI_STA_SAMPLE_INIT;
                continue;
            }
        } else if (g_wifi_state == WIFI_STA_SAMPLE_CONNECTING) {
            /* 新增：约15秒没有关联成功就断开重试，防止一直卡在连接中 */
            connect_wait++;
            if (connect_wait >= 1500) {
                wifi_set_diag("CONN TIMEOUT");
                (void)wifi_sta_disconnect();
                g_fail_hold = 300;
                g_wifi_state = WIFI_STA_SAMPLE_INIT;
            }
        } else if (g_wifi_state == WIFI_STA_SAMPLE_CONNECT_DONE) {
            PRINT("%s::DHCP start.\r\n", WIFI_STA_SAMPLE_LOG);
            wifi_set_diag("DHCP..."); /* 说明：已连上WiFi，正在获取IP */
            g_wifi_state = WIFI_STA_SAMPLE_GET_IP;
            netif_p = netifapi_netif_find(ifname);
            if (netif_p == TD_NULL) {
                wifi_set_diag("NO NETIF");
                g_fail_hold = 300;
                g_wifi_state = WIFI_STA_SAMPLE_INIT;
                continue;
            }
            (void)netifapi_dhcp_stop(netif_p); /* 说明：重试前先停止旧DHCP，忽略未启动时的错误 */
            if (netifapi_dhcp_start(netif_p) != 0) {
                wifi_set_diag("DHCP FAIL");
                g_fail_hold = 300;
                g_wifi_state = WIFI_STA_SAMPLE_INIT;
                continue;
            }
        } else if (g_wifi_state == WIFI_STA_SAMPLE_GET_IP) {
            if (example_check_dhcp_status(netif_p, &wait_count) == 0) {
                netifapi_netif_common(netif_p, dhcp_clients_info_show, NULL);
                break;
            }
            wait_count++;
        }
    } while (1);

    return 0;
}

int wifi_connect(const char *ssid, const char *psk)
{
    /* 注册事件回调 */
    if (wifi_register_event_cb(&wifi_event_cb) != 0) {
        PRINT("%s::wifi_event_cb register fail.\r\n", WIFI_STA_SAMPLE_LOG);
        return -1;
    }
    PRINT("%s::wifi_event_cb register succ.\r\n", WIFI_STA_SAMPLE_LOG);

    /* 等待wifi初始化完成 */
    while (wifi_is_wifi_inited() == 0) {
        (void)osDelay(10); /* 1: 等待100ms后判断状态 */
    }
    PRINT("%s::wifi init succ.\r\n", WIFI_STA_SAMPLE_LOG);

    if (example_sta_function(ssid, psk) != 0) {
        PRINT("%s::example_sta_function fail.\r\n", WIFI_STA_SAMPLE_LOG);
        return -1;
    }
    return 0;
}
