# M5Stack StackChan（CoreS3）

使用 TuyaOpen ESP32 平台提交 `b4e609ba8a360b42c6e877bbc8860b9745ce188f`、
ESP-IDF v5.4、16 MB Flash 和 USB Serial/JTAG。启动后从应用任务调用一次
`board_register_hardware()`。需要完整底座。请勿将本配置用于单独的 CoreS3。
初始化使能底座供电，关闭舵机电源，清空 RGB，注册媒体设备。

在 SDK 根目录加载环境后可构建示例。

```sh
. ./export.sh
cd boards/ESP32/M5STACK_STACKCHAN/example/stackchan_probe
tos.py config choice -c M5STACK_STACKCHAN.config
tos.py build
```

示例输出传感器数据和三段触摸强度。编译验证时将此示例放在独立的 robot 目录。
在板卡目录运行 `python3 tests/test_servo.py` 可用模拟 UART 检查舵机协议。

## 外设接口

- I²C0 SDA12/SCL11，100 kHz。AXP2101 电量、背光和 INA226 毫伏读数分别使用
  `stackchan_battery`、`stackchan_backlight`、`stackchan_bus_mv`。
- `stackchan_touch` 返回三段强度 0–3。`stackchan_rgb` 一次写入 12 个主机字节序 RGB565 值。
- `stackchan_imu_init` 后调用 `stackchan_imu_read` 获取六轴原始值。
  `stackchan_mag_read` 通过 BMI270 AUX 接口访问 BMM150，返回未校准原始值。
  `stackchan_light_read` 返回可见光加红外、红外、接近度原始值。
  传感器首次初始化由一个任务串行完成。
- `stackchan_clock_read` 在 BM8563 电压低标志置位时返回错误。可显式调用
  `stackchan_clock_set` 写入 24 小时制时分秒，日期不变。
- 屏幕和触屏使用 DISPLAY_NAME，320×240 RGB565。摄像头使用 CAMERA_NAME，
  GC0308 请求原始 YUV422。音频使用 AUDIO_CODEC_NAME，16 kHz 单声道 PCM16，
  I²S1 内部双声道，应用应串行执行打开、播放和关闭，勿从录音回调关闭设备。
- LCD DC 与 SD MISO 共用 GPIO35。暂停显示刷新，再在同一任务中配对调用
  `stackchan_sd_mount`、`stackchan_sd_unmount`。挂载点为 /sdcard，不自动格式化。
- `stackchan_nfc_read/write` 仅覆盖 ST25R3916 A 区寄存器，尚无寻卡或 NDEF 协议。
  `stackchan_ir_send/receive` 使用 GPIO5/10，38 kHz 发射，单位微秒，最多发送 96 对脉冲。
  接收长度参数传入容量，返回实际对数。过长帧报错。
- 舵机使用独立 UART1 TX6/RX7，1 Mbps，SCSCL 位置模式。
  `stackchan_servo_power(true)` 后可用 `stackchan_servo_position` 获取反馈。
  `stackchan_move` 需要明确提供校准零点、角度和时长。出厂参考零点分别为
  460 和 620。水平范围 −128° 至 128°，俯仰范围 0° 至 90°，时长至少 20 ms。
  发送成功仅表示数据发出。先确认机械零点和位置模式，再命令运动，结束后断开舵机电源。

## 验证范围

ESP32-S3 v0.2 实机 RAM 测试使用本目录板级代码、TuyaOpen TKL I²C、
Bosch 驱动和独立 FreeRTOS 测试入口。测试入口用三色条回调替代显示注册，
没有运行完整应用。读到 PY32 版本 0x41、BMI270 ID 0x24、GC0308 ID 0x9b、
NFC ID 0x2a。加速度、磁场、光距、三段触摸、电池和总线电压读取成功。
RTC 原始秒寄存器 0xd7，时间无效。RGB 和显示写入成功，未确认视觉效果。
未实测舵机动作、红外收发、SD 读写、音频录放、摄像头出图或触屏坐标。

参考 [StackChan](https://docs.m5stack.com/en/StackChan)、
[CoreS3](https://docs.m5stack.com/en/core/CoreS3)、
[StackChan-BSP](https://github.com/m5stack/StackChan-BSP)、
[M5Unified](https://github.com/m5stack/M5Unified) 与 [M5GFX](https://github.com/m5stack/M5GFX)。
