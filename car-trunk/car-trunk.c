/*
 * 车载后备箱储物环境监测：按键标记后备箱「开启 / 关闭」
 *
 * 核心板三色灯 SK6812 在 GPIO5（G-R-B 顺序）。
 *   CLOSE 关闭（密闭监测中） -> 绿色
 *   OPEN  开启（取物/装卸中）-> 橙红
 *
 * 灯「一会很亮一会暗一点」的根因与治理：
 *   SK6812 内部自带 PWM，收到 24bit 后会一直自持同一亮度，不存在渐变。
 *   亮度会变，只可能是又收到了一帧新码。原来有两处反复发码：
 *     1) 每 1 秒定时重发一次当前颜色 —— 每次发码都是一次错码机会，
 *        ns 级单线时序抖一位就能把 0x20 变成 0xA0（明显变亮），
 *        下一秒重发又恢复，看上去就是周期性的明暗跳动。
 *     2) 13 个空闲引脚轮询时，噪声/板载信号造成的假下降沿让状态在
 *        CLOSE(0x20) 与 OPEN(0x08+0x30) 之间来回翻转，两种颜色总亮度不同。
 *   现在：只在「确认按键」时发码，且连续发 2 帧相同数据后彻底不再动灯；
 *   按键改为「连续 60ms 稳定低电平 + 释放后才能再触发」的数字滤波。
 *
 * 发码期间 LOS_TaskLock() 锁调度 + LOS_IntLock() 关中断，避免被抢占出错码。
 * 引脚全部内部上拉，避免浮空感应噪声。
 */

#include <stdio.h>

#include "pinctrl.h"
#include "common_def.h"
#include "soc_osal.h"
#include "gpio.h"
#include "hal_gpio.h"
#include "tcxo.h"
#include "los_task.h"
#include "los_hwi.h"
#include "car-trunk.h"

#define KEY_LED_TASK_PRIO 17
#define KEY_LED_TASK_STACK_SIZE 0x1000
#define BSP_TRICOLORED_GPIO 5
#define BSP_TRICOLORED_MODE 4
#define KEY_DEBOUNCE_MS 300
#define KEY_POLL_MS 20
#define KEY_CONFIRM_COUNT 3   /* 连续 3 次(60ms)读到低电平才算真按下 */
#define KEY_STUCK_TICKS 150   /* 连续 150 次(3s)低电平 = 引脚卡住，屏蔽到松开 */
#define LED_LATCH_US 100
#define LED_REPEAT_FRAMES 2   /* 状态变化时连发 2 帧相同数据，提高锁存成功率 */
#define KEY_LEVEL_REPORT_MS 5000
#define KEY_ALIVE_REPORT_MS 30000

/* 排除已占用：5=三色灯, 9=蜂鸣器, 15/16=I2C SCL/SDA */
static const pin_t g_key_pins[] = {14, 13, 12, 11, 10, 8, 7, 6, 4, 3, 2, 1, 0};
#define KEY_PIN_NUM (sizeof(g_key_pins) / sizeof(g_key_pins[0]))
static uint8_t g_low_count[KEY_PIN_NUM];
static uint8_t g_pressed[KEY_PIN_NUM];  /* 1=本次按下已处理，等释放后才能再触发 */
static uint8_t g_pin_disabled[KEY_PIN_NUM]; /* 1=该脚电平卡住，屏蔽到重新读到高电平 */
static uint32_t g_low_ticks[KEY_PIN_NUM];   /* 连续读到低电平的轮询次数 */

/* 亮度压低：灯本身是发热源，全亮会把旁边的 AHT20 温度顶高好几度 */
#define CLOSE_G 0x20
#define CLOSE_R 0x00
#define CLOSE_B 0x00
#define OPEN_G  0x08
#define OPEN_R  0x30
#define OPEN_B  0x00

extern errcode_t uapi_tcxo_delay_count(uint16_t ticks_delay);

static volatile int g_box_open = 0;      /* 0=后备箱关闭, 1=后备箱开启 */
static uint64_t g_last_press_ms = 0;

static void one_num(void)
{
    uapi_reg_setbit(0x44028030, 5);
    uapi_tcxo_delay_count(8);
    uapi_reg_setbit(0x44028034, 5);
    uapi_tcxo_delay_us(2);
}

static void zero_num(void)
{
    uint32_t preg = 0;
    preg = preg;
    uapi_reg_setbit(0x44028030, 5);
    for (int i = 0; i < 7; i++) {
        uapi_reg_read32(0x44028030, preg);
    }
    uapi_reg_setbit(0x44028034, 5);
    uapi_tcxo_delay_us(2);
}

static void send_byte(uint8_t byte)
{
    for (int i = 0; i < 8; i++) {
        if ((byte << i) & 0x80) {
            one_num();
        } else {
            zero_num();
        }
    }
}

/* SK6812 数据顺序 G-R-B；每帧发完后需 >80us 低电平锁存。
   锁存延时也放在关中断区间内，整帧时序不受任何 ISR 影响。 */
static void led_show(uint8_t g, uint8_t r, uint8_t b)
{
    LOS_TaskLock();                    /* 整段不允许任务切换 */
    for (int frame = 0; frame < LED_REPEAT_FRAMES; frame++) {
        UINT32 int_save = LOS_IntLock();
        send_byte(g);
        send_byte(r);
        send_byte(b);
        uapi_tcxo_delay_us(LED_LATCH_US);
        LOS_IntRestore(int_save);
    }
    LOS_TaskUnlock();
}

static void show_box_state(void)
{
    if (g_box_open) {
        led_show(OPEN_G, OPEN_R, OPEN_B);
    } else {
        led_show(CLOSE_G, CLOSE_R, CLOSE_B);
    }
}

static void print_all_levels(void)
{
    printf("keyled: level");
    for (uint32_t i = 0; i < KEY_PIN_NUM; i++) {
        printf(" %d:%d", (int)g_key_pins[i], (int)uapi_gpio_get_val(g_key_pins[i]));
    }
    printf("\r\n");
}

int key_led_get_box_state(void)
{
    return (int)g_box_open;
}

static int key_led_task(const char *arg)
{
    (void)arg;

    uapi_pin_set_mode(BSP_TRICOLORED_GPIO, BSP_TRICOLORED_MODE);
    uapi_gpio_set_dir(BSP_TRICOLORED_GPIO, GPIO_DIRECTION_OUTPUT);
    uapi_reg_setbit(0x44028034, 5);
    uapi_tcxo_delay_us(LED_LATCH_US); /* 初始化延时，不能改 */

    for (uint32_t i = 0; i < KEY_PIN_NUM; i++) {
        pin_t pin = g_key_pins[i];
        uapi_pin_set_mode(pin, HAL_PIO_FUNC_GPIO);
        uapi_gpio_set_dir(pin, GPIO_DIRECTION_INPUT);
        uapi_pin_set_pull(pin, PIN_PULL_TYPE_UP);  /* 不浮空，否则噪声就是假按键 */
    }

    show_box_state(); /* 上电默认绿色：后备箱关闭，监测中。此后不再周期性发码 */
    printf("keyled: task start, polling %u pins, led latched once\r\n",
           (unsigned)KEY_PIN_NUM);
    print_all_levels();

    uint64_t last_report_ms = uapi_tcxo_get_ms();
    uint64_t last_alive_ms = last_report_ms;

    while (1) {
        uint64_t now = uapi_tcxo_get_ms();

        /* 纯轮询 + 数字滤波：不依赖中断注册，也不会被单周期毛刺误触发 */
        for (uint32_t i = 0; i < KEY_PIN_NUM; i++) {
            uint8_t level = (uint8_t)uapi_gpio_get_val(g_key_pins[i]);
            if (level == 0) {
                if (g_low_count[i] < KEY_CONFIRM_COUNT) {
                    g_low_count[i]++;
                }
                if (g_low_ticks[i] <= KEY_STUCK_TICKS) {
                    g_low_ticks[i]++;
                }
                /* 关键自恢复：某脚电平若长期卡低，原来 g_pressed 会永久锁死，
                   表现为「跑一阵子按不动了」。这里把该脚屏蔽到重新读到高电平，
                   其他脚不受影响，松开后自动恢复，且不会反复翻转状态。 */
                if ((g_low_ticks[i] >= KEY_STUCK_TICKS) && (g_pin_disabled[i] == 0)) {
                    g_pin_disabled[i] = 1;
                    g_pressed[i] = 0;
                    printf("keyled: gpio%d stuck low, disable until release\r\n",
                           (int)g_key_pins[i]);
                }
            } else {
                g_low_count[i] = 0;
                g_low_ticks[i] = 0;
                g_pressed[i] = 0;       /* 松开后才解锁，一次按下只切一次状态 */
                g_pin_disabled[i] = 0;  /* 电平恢复，重新启用该脚 */
            }

            if ((g_pin_disabled[i] == 0) && (g_low_count[i] >= KEY_CONFIRM_COUNT) &&
                (g_pressed[i] == 0) &&
                ((g_last_press_ms == 0) || (now - g_last_press_ms >= KEY_DEBOUNCE_MS))) {
                g_pressed[i] = 1;   /* 消抖窗口内的连按也直接锁住，避免来回翻转 */
                g_last_press_ms = now;
                g_box_open = !g_box_open;
                show_box_state();   /* 唯一会再次发码的地方 */
                printf("key gpio%d -> trunk box %s\r\n",
                       (int)g_key_pins[i], g_box_open ? "OPEN" : "CLOSE");
            }
        }

        /* 低频打印电平：按住按键看哪个脚从 1 变 0，用于固定引脚号 */
        if (now - last_report_ms >= KEY_LEVEL_REPORT_MS) {
            last_report_ms = now;
            print_all_levels();
        }
        /* 存活心跳：10 分钟验收时，串口持续出现这行就说明按键任务没死、没重启 */
        if (now - last_alive_ms >= KEY_ALIVE_REPORT_MS) {
            last_alive_ms = now;
            printf("keyled: alive %u s, box=%s\r\n", (unsigned)(now / 1000),
                   g_box_open ? "OPEN" : "CLOSE");
        }

        osal_msleep(KEY_POLL_MS); /* 让出 CPU，不卡住采集与上报任务 */
    }
    return 0;
}

void key_led_entry(void)
{
    osal_task *task_handle = NULL;
    osal_kthread_lock();
    task_handle = osal_kthread_create((osal_kthread_handler)key_led_task, 0,
                                      "TrunkBoxState", KEY_LED_TASK_STACK_SIZE);
    if (task_handle != NULL) {
        osal_kthread_set_priority(task_handle, KEY_LED_TASK_PRIO);
        osal_kfree(task_handle);
    }
    osal_kthread_unlock();
}
