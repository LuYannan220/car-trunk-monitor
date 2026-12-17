# 车载后备箱储物环境监测

> 基于 **LiteOS + 星闪开发板（WS63E / HiHope NearLink DK3863E）+ 华为云 IoTDA** 的物联网期末项目。
> 在汽车后备箱放置一块开发板：OLED 实时显示箱内温湿度，按一下按键切换"开箱/闭箱"状态指示，每 5 秒把数据上报华为云，随时回看箱内环境，避免存放物品高温受潮损坏。

---

## 一、团队成员与分工

| 成员 | 负责部分 | 对应代码 |
|---|---|---|
| 黄冰雪 | 温湿度采集与 OLED 显示 | `environment/aht20.c`、`aht20_test.c`、`ssd1306.c`、`ssd1306_fonts.c` |
| 徐晨曦 | 主程序与按键开/闭箱指示 | `car-trunk/car-trunk.c`、LED 驱动 |
| 卢彦楠 | 数据上云华为云 IoTDA（MQTT 上报） | `mqtt_demo.c`、`cjson/cjson_demo.c` |
| 沈彤 | WiFi 配网与连接诊断 | `wifi/wifi_connect.c`、`beep/pwm_demo.c` |

> 四人各负责一个完整功能模块、工作量均衡，上台讲解时每人讲自己这一块。

---

## 二、功能说明

对应课程"读得到、看得见、按得动、传得上"：

| 功能 | 实现方式 |
|---|---|
| 读出来、显示出来 | AHT20 读温湿度 → SSD1306 OLED 显示，哈气/捂住传感器数字会变 |
| 按一下、状态变 | 按键切换后备箱"开启/关闭"，三色灯：关闭=绿色、开启=橙红 |
| 传上去、看得见 | 每 5 秒上报华为云 IoTDA，控制台可见且与屏幕一致 |

**按键与指示灯**：核心板三色灯 SK6812 在 GPIO5（G-R-B 顺序）。后备箱关闭（密闭监测中）亮绿色，开启（取物/装卸中）亮橙红。按键采用数字滤波（连续 60ms 稳定低电平 + 松开后才能再触发），避免抖动与误触。

**上报报文**（每 5 秒一条，`service_id` 固定为 `Environment`）：

```json
{"services":[{"service_id":"Environment","properties":{"temp":26.5,"humi":58}}]}
```

上报主题：`$oc/devices/{device_id}/sys/properties/report`

---

## 三、目录结构

```
mqtt/
├── mqtt_demo.c/.h        # 主任务：WiFi+MQTT 连接、温湿度上云、命令订阅
├── mqtt_config.example.h # 连接配置模板（提交）
├── mqtt_config.h         # 真实凭据（本地，已 gitignore，不提交）
├── CMakeLists.txt        # 源文件列表
├── car-trunk/            # 按键扫描 + 开/闭箱状态指示灯
├── environment/          # AHT20 温湿度 + SSD1306 OLED 显示
├── wifi/                 # WiFi STA 连接与诊断
├── cjson/                # 上报 JSON 组包
├── beep/                 # 蜂鸣器 PWM（本项目不用，开机关闭）
├── 车载后备箱储物环境监测方案书.docx
└── README.md
```

---

## 四、编译与运行

1. 将本 `mqtt/` 目录放入 WS63E SDK 的 demo 目录（`CMakeLists.txt` 已列全源文件）。
2. 复制 `mqtt_config.example.h` 为 `mqtt_config.h`，填入你自己的 WiFi 与华为云三元组参数：
   - `ADDRESS`：设备接入域名（含端口）
   - `CLIENTID` / `MQTT_USERNAME` / `MQTT_PASSWORD`：华为云 MQTT 连接参数
   - `CONFIG_WIFI_SSID` / `CONFIG_WIFI_PWD`：2.4G WiFi 账号密码
3. 编译烧录，上电后 OLED 显示温湿度；捂住传感器数值变化；按键切换开/闭箱灯；控制台每 5 秒收到数据。
4. 华为云签名类型选"不校验时间戳"可使密码长期有效。

---

## 五、安全提示

⚠️ 真实 WiFi 密码与华为云设备密钥只放在 `mqtt_config.h`，已被 `.gitignore` 排除，**不会上传**。请勿把密钥直接写进源码或提交记录；如不慎泄露，立即在华为云控制台重置设备密钥。
