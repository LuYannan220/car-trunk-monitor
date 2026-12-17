#ifndef KEY_LED_H
#define KEY_LED_H

void key_led_entry(void);

/* 后备箱状态：1=开启(OPEN)，0=关闭(CLOSE)，供上报任务读取 */
int key_led_get_box_state(void);

#endif
