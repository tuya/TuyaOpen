# M5Stack StackChan（CoreS3）

适用于装有 StackChan 底座的 CoreS3，使用 ESP32-S3、16 MB Flash 和四线 PSRAM。
单独的 CoreS3 缺少底座控制器，初始化会失败。

## 传感器示例

从 SDK 根目录执行以下命令。示例每两秒通过 USB Serial/JTAG 输出传感器数据，
不启用舵机电源，不发送运动指令，也不联网。

```sh
. ./export.sh
tos.py check
cd boards/ESP32/M5STACK_STACKCHAN/example/stackchan_sensors
tos.py config choice -c M5STACK_STACKCHAN.config
SDKCONFIG_DEFAULTS="sdkconfig.defaults;$OPEN_SDK_ROOT/boards/ESP32/M5STACK_STACKCHAN/sdkconfig.defaults" tos.py build
```

ESP32 平台默认使用八线 PSRAM。给实机编译其他应用（包括 `switch_demo`）时，
也要在应用目录选板后使用上面的构建命令。它保留平台默认配置，再载入本板的四线设置，
无需修改 `platform/ESP32`。切换板卡或从旧构建迁移时，请重新执行选板命令。
构建后可在 `platform/ESP32/tuya_open_sdk/sdkconfig` 确认 `CONFIG_SPIRAM_MODE_QUAD=y`。

用 115200 波特率打开 USB 串口。初始化成功后会显示 `StackChan sensors ready`。
示例读取电量、总线电压、时钟、光线与接近值、加速度、角速度、磁场和三段头顶触摸。
NFC 仅读取 ST25R3916 的芯片标识。RTC 低电压或时间无效时会提示一次，不会自动校时。
如果 LTR-553 在地址 0x23 无应答，示例会提示一次并跳过光线与接近值，其他传感器继续采样。

## 板卡接口

应用从任务中调用 `board_register_hardware()`。板卡注册代码位于 `board_com_api.c`，
底座和外设驱动位于 `boards/ESP32/common/stackchan/`，仅为本板编译。

- I²C0 使用 SDA12、SCL11，速率 100 kHz。BMI270 地址为 0x69，0x68 由 SI12T 占用。
  BMM150 挂在 BMI270 辅助总线上。首次读取加速度和角速度前调用 `stackchan_imu_init()` 等待数据就绪。
- 显示和触屏使用 `DISPLAY_NAME`，分辨率 320×240，像素格式 RGB565。
  LCD D/C 与 SD MISO 共用 GPIO35，挂载 SD 前暂停刷新，挂载与卸载在同一任务中完成。
- 摄像头使用 `CAMERA_NAME`，音频使用 `AUDIO_CODEC_NAME`。音频参数为 16 kHz、16 位、单声道。
  请串行打开和关闭音频，避免从录音回调中关闭设备。
- `stackchan_rgb()` 接收 12 个 RGB565 像素。`stackchan_ir_send()` 使用 38 kHz 载波。
  NFC 接口只覆盖 ST25R3916 A 区寄存器。
- 舵机使用 UART1，TX6、RX7、1 Mbps。移动前确认位置模式、校准零点并清空运动范围。
  调用 `stackchan_servo_power(true)` 后读取当前位置，再按需调用 `stackchan_move()`。
  发送成功仅表示数据已发出。完成后调用 `stackchan_servo_power(false)`。

参考 [StackChan](https://docs.m5stack.com/en/core/StackChan_Core)、
[StackChan-BSP](https://github.com/m5stack/StackChan-BSP) 和
[CoreS3](https://docs.m5stack.com/en/core/CoreS3)。
