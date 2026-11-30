# 摄像头屏幕预览

GD32H77EI Desk Buddy 配置默认使用 SRAM 帧缓冲，输出 320×240 YUV422，
缩放到屏幕上的 256×192 区域。

```powershell
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
$env:GD32H77X_SWD_FREQ_HZ='10000000'
tos.py flash -p <DAP设备ID>
```

启动时打开 CN3 的 `camera`。按下板载 PA0 按键，切换到 CN4 的
`camera2`；再次按下切回。每次先关闭当前摄像头，再打开目标摄像头，
不同时采集两路。按键回调只提交切换请求，由应用任务执行切换。

如果某一路未连接或打开失败，屏幕保持黑色，仍可通过按键切换到另一路。
串口日志输出打开结果、帧计数和处理耗时。

`EXAMPLE_CAMERA_SWITCH` 控制按键切换功能；`EXAMPLE_CAMERA_NAME` 和
`EXAMPLE_CAMERA_SECOND_NAME` 分别指定启动设备和第二路设备。
PSRAM 可用 `tos.py config set ENABLE_PSRAM=y` 启用。原自动 PCLK 配置下复现了
绿线和采集丢帧；最新对照结果见 [验证记录](VALIDATION.md)。

正常图像的手动 PCLK 分频诊断配置保存为
`GD32H77EI_DESK_BUDDY_PSRAM.config`。这组配置保持 PSRAM 开启，
使用 `CAMERA_OV5640_PCLK_DIVIDER=4`，并关闭彩条。
首轮短期运行未见绿线和拒收，但重启复测再次出现拒收，因此这组配置
是诊断候选，不能视为已验证的修复。

```powershell
tos.py config choice -c GD32H77EI_DESK_BUDDY_PSRAM.config
tos.py build
```

`CAMERA_OV5640_PCLK_DIVIDER=0` 保留原自动模式；非零值会开启 0x460C[1]
并设置 0x3824[4:0]，只作用于 `CAMERA_OV5640_PCLK_NAME` 指定的设备
（默认 `camera`）；`camera2` 保持原自动模式。

需要诊断 OV5640 正常图像的绿线时，可只对一路开启内部彩条：

```powershell
tos.py config set ENABLE_CAMERA_OV5640_TEST_PATTERN=y 'CAMERA_OV5640_TEST_PATTERN_NAME="camera"'
tos.py build
```

此时 `camera` 输出彩条，`camera2` 仍输出正常图像。关闭诊断后重新构建、烧录：

```powershell
tos.py config set ENABLE_CAMERA_OV5640_TEST_PATTERN=n
tos.py build
```
