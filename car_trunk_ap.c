/*
 * 汽车后备箱储物环境监测 —— 板载热点（新增）
 * 功能与参数取自你之前跑通过的 softap_sample.c，只是包成函数方便在主程序里调用。
 */
#include <stdio.h>
#include <string.h>

#include "lwip/netifapi.h"
#include "wifi_hotspot.h"
#include "wifi_hotspot_config.h"
#include "td_base.h"
#include "td_type.h"
#include "stdlib.h"
#include "app_init.h"
#include "soc_osal.h"
#include "car_trunk_ap.h"
/* 热点名/密码同样放在本地 car_trunk_config.h（不上传） */
#include "car_trunk_config.h"

#define WIFI_IFNAME_MAX_SIZE 16
#define WIFI_MAX_KEY_LEN 65
#define WIFI_MAX_SSID_LEN 33
#define CAR_TRUNK_AP_LOG "[CAR_TRUNK-AP]"

int car_trunk_softap_start(void)
{
    td_char ssid[WIFI_MAX_SSID_LEN] = CAR_TRUNK_AP_SSID;
    td_char pre_shared_key[WIFI_MAX_KEY_LEN] = CAR_TRUNK_AP_PWD;
    softap_config_stru hapd_conf = {0};
    softap_config_advance_stru config = {0};
    td_char ifname[WIFI_IFNAME_MAX_SIZE + 1] = "ap0";
    struct netif *netif_p = TD_NULL;
    ip4_addr_t st_gw;
    ip4_addr_t st_ipaddr;
    ip4_addr_t st_netmask;

    IP4_ADDR(&st_ipaddr, 192, 168, 43, 1);
    IP4_ADDR(&st_netmask, 255, 255, 255, 0);
    IP4_ADDR(&st_gw, 192, 168, 43, 2);

    (td_void)memcpy_s(hapd_conf.ssid, sizeof(hapd_conf.ssid), ssid, sizeof(ssid));
    (td_void)memcpy_s(hapd_conf.pre_shared_key, WIFI_MAX_KEY_LEN, pre_shared_key, WIFI_MAX_KEY_LEN);
    hapd_conf.security_type = 2;   /* 2 = WPA2-PSK，手机兼容性最好 */
    hapd_conf.channel_num = 6;     /* 6 信道，国内网卡都扫得到 */
    hapd_conf.wifi_psk_type = 0;

    config.beacon_interval = 100;
    config.dtim_period = 2;
    config.gi = 0;
    config.group_rekey = 86400;
    config.protocol_mode = 4;
    config.hidden_ssid_flag = 1;   /* 本 SDK：1=不隐藏，2=隐藏 */

    if (wifi_set_softap_config_advance(&config) != 0) {
        printf("%s::set_softap_config_advance FAILED\r\n", CAR_TRUNK_AP_LOG);
        return -1;
    }
    if (wifi_softap_enable(&hapd_conf) != 0) {
        printf("%s::softap_enable FAILED\r\n", CAR_TRUNK_AP_LOG);
        return -1;
    }
    netif_p = netif_find(ifname);
    if (netif_p == TD_NULL) {
        printf("%s::netif_find ap0 FAILED\r\n", CAR_TRUNK_AP_LOG);
        (td_void)wifi_softap_disable();
        return -1;
    }
    if (netifapi_netif_set_addr(netif_p, &st_ipaddr, &st_netmask, &st_gw) != 0) {
        printf("%s::netif_set_addr FAILED\r\n", CAR_TRUNK_AP_LOG);
        (td_void)wifi_softap_disable();
        return -1;
    }
    if (netifapi_dhcps_start(netif_p, NULL, 0) != 0) {
        printf("%s::dhcps_start FAILED\r\n", CAR_TRUNK_AP_LOG);
        (td_void)wifi_softap_disable();
        return -1;
    }
    printf("%s::SoftAp start success. ssid=%s\r\n", CAR_TRUNK_AP_LOG, ssid);
    return 0;
}
