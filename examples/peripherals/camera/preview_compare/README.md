# 摄像头最小预览对照

仅包含 `camera2`、PSRAM 帧和屏幕，不启动 Chatbot、网络、表情、触摸、相册或 JPEG 编码。
板型固定 GD32H77EI Desk Buddy，320×240 YUV422 输入，256×192 RGB565 输出，位置 (52,84)。两条路径的初始基线均不旋转；canvas 在示例内先覆盖板级 90° 元数据为 0°，再按下述时间表切换旋转，不修改板级配置。

两条显示路径共用相同的逐行帧读取、YUV 转换和缩放函数。PSRAM 仅通过组件帧接口读取到 SRAM；
两个输出缓冲也在 SRAM，canvas 不直接引用 PSRAM 数据。直接刷屏时按屏幕要求交换 RGB565 字节序。

- `GD32H77EI_DESK_BUDDY_DIRECT.config`：转换后直接提交显示 ROI，等待传输结束再复用缓冲。
- `GD32H77EI_DESK_BUDDY_CANVAS.config`：只显示一个 LVGL canvas。前 20 秒不主动唤醒 LVGL，
  随后自动开启每帧唤醒，在同一固件、相同内容下比较调度影响；之后保持开启。到第 40 秒切换 90° 软件旋转，第 60 秒切回 0°，用于覆盖正式工程的旋转路径。
- `GD32H77EI_DESK_BUDDY_CANVAS_WAKE.config`：启动即开启每帧唤醒；同样在第 40/60 秒切换 90°/0°。

```powershell
. .\export.ps1
Set-Location examples/peripherals/camera/preview_compare
tos.py config choice -c GD32H77EI_DESK_BUDDY_CANVAS.config
tos.py build
$env:GD32H77X_SWD_FREQ_HZ='10000000'
tos.py flash -p 202608131200
```

每 5 秒一行 `PREVIEW/5s` 统计：

- `in`：回调收到的完整帧数；`submit`：成功转换并提交的帧数。
- `render`：直刷模式为完成的屏幕传输数；canvas 模式为 LVGL 实际执行的绘制周期数，
  由 `LV_EVENT_RENDER_READY` 计数，并非仅更新 canvas 指针的次数。
- `chunks`：canvas 模式调用屏幕 flush 的分块数。
- `convert_ms`：这一窗口转换缩放总耗时；`submit_ms`：提交或等待传输总耗时。
- `render_ms`：LVGL 绘制周期累计耗时（可包含分块等待传输的时间）；`convert_max_ms`：启动以来最慢转换。

`render` 是渲染/传输侧计数，不代表对面板物理显示做了光学测量。
所有对照使用相同的 DVP 内存侧 INC4 配置；不在此示例继续排查已暂缓的绿线问题。

## 已完成的实机基线

直刷模式连续 5 个统计窗口（25 秒），实际完成屏幕传输 480 帧，平均 19.2 帧/秒，
单帧转换约 6.01 ms，等待传输约 5.43 ms；该段串口未记录 DVP 拒收告警。
用户确认当前直刷示例较流畅。canvas 同固件对照中，不主动唤醒时输入约 18.95 fps、实际绘制 2.0 fps；逐帧唤醒后实际绘制约 19.275 fps。用户确认 canvas 此时也流畅。90° 软件旋转也已完成同固件对照。

## 同固件旋转对照结果

| 阶段 | 统计窗口 | 输入 fps | LVGL 绘制 fps |
| --- | ---: | ---: | ---: |
| 0°，不主动唤醒 | 4 × 5 s | 19.15 | 2.00 |
| 0°，逐帧唤醒 | 4 × 5 s | 19.30 | 19.25 |
| 90°，逐帧唤醒 | 4 × 5 s | 19.25 | 19.30 |
| 返回 0°，逐帧唤醒 | 5 × 5 s | 19.28 | 19.36 |

该轮已记录串口中 DVP 拒收告警 0 条。旋转切换会额外触发一次界面重绘，
因此绘制次数可能略高于输入帧数。正式 Chatbot 工程的板级 90° 配置保持原样。

本机固件、配置、日志与统计位于 `.cache/camera-checkpoints/20261130-preview-compare/`。

验证后已将逐帧唤醒接回 Chatbot，保留正式工程的 90°旋转，用户确认正式预览“流畅多了”。
