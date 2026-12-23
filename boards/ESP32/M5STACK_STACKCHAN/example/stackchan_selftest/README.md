# StackChan CoreS3 自检

每次上电或复位都会自动运行。请放在平整桌面并清空头部周围。
程序从舵机位置反馈计算水平 5°、俯仰 7° 的短行程，依次测试水平和俯仰，
回到起点后关闭供电。位置读取异常时不发送运动指令。

从 TuyaOpen SDK 根目录执行以下命令。首次构建需应用随附的 ESP32 平台补丁，以选择四线 PSRAM。已应用时跳过 git apply。验证使用 ESP32 平台
`b4e609ba8a360b42c6e877bbc8860b9745ce188f` 和 ESP-IDF v5.4。

```sh
git -C platform/ESP32 apply "$PWD/boards/ESP32/M5STACK_STACKCHAN/example/stackchan_selftest/esp32-quad.patch"
. ./export.sh
cd boards/ESP32/M5STACK_STACKCHAN/example/stackchan_selftest
tos.py config choice -c M5STACK_STACKCHAN.config
tos.py build
```

## 操作

1. 用 USB-C 数据线连接，串口使用 USB Serial/JTAG，115200。日志行以 `SC` 开头。
2. 检查屏幕红绿蓝白黑色条和亮度变化，观察 12 个彩灯逐个点亮。
3. 听两声提示音，观察摄像头短暂显示的灰度画面。录音和图像不保存。
4. 自动测试完后，轻点触屏，再依次触摸头顶三个区域。用红外遥控器向接收端发射。
5. 如需 SD 测试，先断电插入 FAT 格式卡再上电。仅挂载与卸载，不格式化。
6. Wi-Fi 仅扫描并报告数量，BLE 测试被动扫描启动和停止，不配网。
   NFC 读取 ST25R3916 身份寄存器，未测试读卡。RTC 无效时不自动校时。

## 结果

面板 OK 表示满足该项程序判据，FAIL 表示失败，CHECK 表示需要外部输入或人工确认，
SKIP 表示无法执行。屏幕、灯效、声音和红外发射需目视、试听或外部接收器确认。
HEAD、TOUCH 和 IR RX 会在自动流程后继续更新。串口 `SC END AUTO` 标志自动流程完成。

保存串口文本后运行 `python3 check_log.py < run.log`，汇总最后一轮的 20 项结果。
退出码 1 表示有失败项，2 表示日志不完整，0 表示没有 FAIL，仍需核对 CHECK 和 SKIP。
仅测试单声道采样变化与削波比例，未单独校准两颗麦克风。RTC 如果时间失效但秒寄存器仍在走动，
标记为 CHECK。BLE 结果只表示控制器接受了扫描命令，不表示收到广播或已建立连接。
