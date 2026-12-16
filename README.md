# 汽车后备箱储物环境监测

> 基于 **LiteOS + 星闪开发板（WS63E）+ 华为云 IoTDA** 的物联网期末小项目。
> 监测后备箱内部温湿度，按键切换"开箱/闭箱"状态指示，数据每 5 秒上云留痕，防止存放物品高温受潮损坏。

---

## 团队成员与分工

| 成员 | 负责部分 | 对应代码 |
|---|---|---|
| 黄冰雪 | 温湿度采集与 OLED 显示 | `aht20.c/.h`、`ssd1306.c/.h`、`ssd1306_fonts.c/.h` |
| 徐晨曦 | 主程序与按键状态指示（开/闭箱灯） | `car_trunk.c` 主任务、`car_trunk_key_task`、LED 驱动 |
| 卢彦楠 | 数据上云华为云 IoTDA（MQTT 上报） | `car_trunk_cloud.c/.h`、`cjson_demo.c/.h` |
| 沈彤 | WiFi 配网与 AP 热点 | `wifi_connect.c/.h`、`car_trunk_ap.c/.h` |

> 四人各负责一个完整功能模块、工作量均衡；课程评分中"讲解与说明页"的"分工明确"占 4 分，上台讲解时每人讲自己这一块。若实际分工与上表不同，告诉助手调整即可。

---

## 一、场景一句话

**在汽车后备箱放置一块开发板：屏幕实时显示箱内温湿度，按一下按键切换"开箱/闭箱"指示灯，同时每 5 秒把温湿度上传到华为云，随时回看箱内环境，避免物品高温受潮损坏。**

对应课程"读得到、看得见、按得动、传得上"三件事：

| 三件事 | 在本项目中的样子 | 实现方式 |
|---|---|---|
| 读出来，显示出来 | AHT20 读温湿度 → OLED 显示，哈气/捂住数字会变 | `aht20.c` + `ssd1306.c` |
| 按一下，状态变 | 按一下按键，三色灯亮/灭切换，代表开箱/闭箱 | `car_trunk.c` 的 `car_trunk_key_task` |
| 传上去，看得见 | 每 5 秒上报华为云 IoTDA，控制台可见且与屏幕一致 | `car_trunk_cloud.c` + `cjson_demo.c` |

> 说明：OLED 底行 `TRUNK:OPN` 表示"开箱"、`TRUNK:CLS` 表示"闭箱"；三色灯开箱亮暖黄、闭箱熄灭。命名与后备箱场景一一对应，不影响运行。

---

## 二、接线说明

| 模块 | 开发板引脚 | 说明 |
|---|---|---|
| AHT20 温湿度 | I2C1：SCL=GPIO15，SDA=GPIO16，地址 `0x38` | 传感器数据 |
| SSD1306 OLED | I2C1，地址 `0x3C`，128×64 | 显示温湿度与状态 |
| 按键 | GPIO14（兜底）/ ADC1=GPIO08（OLED 板 S1/S2 分压键） | 切换开箱/闭箱 |
| 三色灯 | GPIO5（WS2812 单线归零码） | 开箱亮暖黄，闭箱灭 |
| 蜂鸣器 | GPIO09 | 开机拉低关闭（本项目不用） |
| WiFi | 板载 STA，连 2.4G 路由器 | 上云通道 |

> 📷 **接线照片（待补）**：把实物接线照片放到 `docs/wiring.jpg`，然后在下方插入：
> `![接线照片](docs/wiring.jpg)`

---

## 三、主程序流程图

系统上电后先拉起云上报任务（连 WiFi → 连 MQTT），再创建温湿度采集显示任务和按键扫描任务，三者以独立任务并发运行，互不阻塞（上报走消息队列，主循环里不等待）。

```mermaid
flowchart TD
    A[上电 app_run] --> B[car_trunk_cloud_start<br/>建消息队列 + 起 CloudTask]
    B --> C1[CloudTask: 等 WiFi 初始化]
    C1 --> C2[连接路由器 WiFi<br/>失败每 3s 重试]
    C2 --> C3[连接华为云 MQTT<br/>失败每 3s 重试]
    C3 --> C4[订阅命令主题后<br/>循环读队列并上报]

    B --> D1[Aht20TestTask: 初始化 I2C/OLED/AHT20]
    D1 --> D2[读温湿度 → OLED 显示<br/>+ 网络状态 + 开箱/闭箱状态]
    D2 --> D3{计数到 5 秒?}
    D3 -- 是 --> D4[temp/hum 写入消息队列]
    D4 --> D2
    D3 -- 否 --> D2

    B --> E1[car_trunk_key_task: 初始化三色灯/ADC]
    E1 --> E2[扫描按键 + 软件消抖]
    E2 --> E3{检测到按下?}
    E3 -- 是 --> E4[翻转开箱/闭箱状态<br/>三色灯亮/灭]
    E4 --> E2
    E3 -- 否 --> E2

    D4 -.消息队列.-> C4
```

**上报报文**（每 5 秒一条，`service_id` 固定为 `Terminal`）：

```json
{"services":[{"service_id":"Terminal","properties":{"temp":26.5,"hum":58}}]}
```

上报主题：`$oc/devices/{device_id}/sys/properties/report`

---

## 四、云端说明与截图

在华为云 IoTDA 控制台 → **设备 → 设备详情 → 最新上报数据**，可看到 `Terminal` 服务下 `temp`、`hum` 两个属性每 5 秒刷新一次，数值与 OLED 屏幕一致。

> 📷 **云端截图（待补）**：把控制台"最新上报数据"截图放到 `docs/cloud.png`，然后在下方插入：
> `![云端上报截图](docs/cloud.png)`

**关键参数**（在 `car_trunk_config.h` 中配置，该文件不上传）：

- WiFi：SSID / 密码（2.4G）
- 华为云：设备接入域名、client_id、username（设备ID）、password（HMAC-SHA256 签名）
- 上报字段：`temp`（温度，1 位小数）、`hum`（湿度，整数）；可选 `rssi`、`uptime`

---

## 五、目录结构

```
car-trunk-monitor/
├── car_trunk.c            # 主程序：任务创建、OLED显示、按键扫描、上报触发
├── aht20.c / aht20.h     # AHT20 温湿度传感器驱动
├── ssd1306.c / ssd1306.h # SSD1306 OLED 驱动
├── ssd1306_fonts.c/.h    # 字库（含中文"温/湿/度"字模）
├── wifi_connect.c/.h     # WiFi STA 连接与诊断
├── car_trunk_cloud.c/.h   # 华为云 IoTDA MQTT 上报
├── car_trunk_ap.c/.h      # 板载热点（备用，默认关闭）
├── cjson_demo.c/.h       # 上报 JSON 组包
├── CMakeLists.txt        # 源文件列表
├── car_trunk_config.example.h  # 配置模板（提交）
├── car_trunk_config.h     # 真实密钥（本地，已 gitignore，不提交）
├── LICENSE               # Apache-2.0
└── README.md             # 本说明
```

---

## 六、编译与运行

1. 将本目录源码放入 LiteOS / WS63E SDK 的对应 demo 目录（`CMakeLists.txt` 已列全源文件）。
2. 复制 `car_trunk_config.example.h` 为 `car_trunk_config.h`，填入你自己的 WiFi 与华为云三元组参数。
3. 编译烧录，上电后 OLED 亮起并显示温湿度；按住传感器数值变化；按键切换开/闭箱灯；控制台每 5 秒收到数据。
4. 签名类型选"不校验时间戳"可使密码长期有效；若用校验时间戳方式，需按控制台工具重新生成 password。

---

## 七、安全提示

⚠️ 真实 WiFi 密码与华为云设备密钥只放在 `car_trunk_config.h`，已被 `.gitignore` 排除，**不会上传**。请勿把密钥直接写进源码或提交记录；如不慎泄露，立即在华为云控制台重置设备密钥。
