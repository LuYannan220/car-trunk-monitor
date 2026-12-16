/*
 * 汽车后备箱储物环境监测 —— 板载热点（新增）
 * 作用：板子一边连随身WiFi上云（STA），一边自己开一个热点，热点名用自己名字，
 *       验收时同学/老师搜 WiFi 列表就能认出是谁的板子。
 * 代码来自之前验证过能跑通的 softap_sample.c（SSID/密码见 car_trunk_config.h、WPA2、信道6）。
 */
#ifndef CAR_TRUNK_AP_H
#define CAR_TRUNK_AP_H

/* 启动板载热点，返回 0 成功 */
int car_trunk_softap_start(void);

#endif /* CAR_TRUNK_AP_H */
