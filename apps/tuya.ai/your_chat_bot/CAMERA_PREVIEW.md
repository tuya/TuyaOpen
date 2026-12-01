# GD32H77EI 本地摄像头预览

本配置保留 Chatbot 表情与聊天 UI，在圆屏下方中央增加摄像头图标。
点击进入预览，点击下方关闭图标返回聊天界面。不使用微信式 UI。

当前统一使用 `GD32H77EI_DESK_BUDDY.config`，同时启用本地预览、拍照、JPEG 编码和相册。
已知偶发绿线单独记录，暂缓排查，见
[摄像头示例验证记录](../../../examples/peripherals/camera/output_display_roi/VALIDATION.md)。

## 构建与烧录

从仓库根目录初始化环境：

```powershell
. .\export.ps1
Set-Location apps/tuya.ai/your_chat_bot
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
$env:GD32H77X_SWD_FREQ_HZ='10000000'
tos.py flash -p 202608131200
```

设备 ID 为本次实机的 DAP，换调试器后需重新枚举。
Desk Buddy 只保留 `GD32H77EI_DESK_BUDDY.config` 一个主配置。

## 配置与数据路径

- 板型：`GD32H77EI_DESK_BUDDY`，默认使用 CN4 的 `camera2`。
- 输入：320×240 YUV422，配置请求 15 fps；实际帧率以实机日志为准。
- 采集：两帧原始缓冲位于 PSRAM；所有实际 PSRAM 复制经过安全访问接口。
- 应用：`ai_video` 接收组件的借用帧句柄，`your_chat_bot` 同步提交给 UI 工作线程。
  UI 处理完成后回调才返回，不将借用句柄留在异步队列中。
- 显示：通过 `frame_read` 逐行读到 SRAM，转换、缩放为 256×192 RGB565，
  与 ROI 示例一样，360×360 屏幕中左上角为 (52,84)。
  使用两份 SRAM 预览缓冲（合计 196608 字节）；不把 PSRAM 裸地址交给 LVGL。
- 退出：先停止预览回调，UI 分离 canvas 后释放两份显示缓冲；关闭后图标重新出现。
- 圆屏：入口与关闭按钮均为 48×48，位于下方中央，底部内缩 36 像素。
- 触摸：`ENABLE_LVGL_TP=y`，不只是启用板级触摸驱动。
- 当前 E 板显示未旋转，TP 的 XY 交换和 X/Y 镜像均关闭。
- 触摸采用 GPIO 中断：CST816X 的 PH4 下降沿只发送信号量，唤醒 LVGL 任务。
  LVGL 使用 `LV_INDEV_MODE_EVENT`，在显示锁内读取 I2C 并调用 `lv_indev_read()`；
  不在 ISR 中读 I2C 或调用 LVGL。中断脉冲结束后仍读取触摸报告，长按时使用缓存状态，
  按下/移动/松开均由芯片报告更新。空闲时不轮询 I2C；其他不支持中断的驱动保留轮询。

切换用于预览的设备：

```powershell
tos.py config set COMP_AI_VIDEO_DEVICE_NAME=camera2
```

`ENABLE_COMP_AI_VIDEO_PHOTO=n` 表示仅预览。它不会选择
`ENABLE_CAMERA_PHOTO` 或 `ENABLE_JPEG_ENCODER`；拍照 API 返回不支持。
其他已有拍照配置默认保留拍照能力，不由本预览配置替它们开启相册。

## 验证

ARM 仿真测试使用当前应用的编译参数，运行实际帧访问、预览缩放和 AI video 代码：

```powershell
$env:PYTHONPATH='D:\TuyaOpen\.cache\camera-test-deps'
.venv\Scripts\python.exe src/peripherals/camera/tests/run_preview_arm_tests.py --build apps/tuya.ai/your_chat_bot/.build
```

测试依赖 Unicorn 和 pyelftools；上述目录为本机已有的测试依赖目录。
覆盖设备选择/打开失败重试、预览回调启停、关闭拍照、两种 YUV 字节顺序、
带行填充的缩放、内存与读取失败清理，并检测 PSRAM 非 32 位或未对齐访问。

## 2026-11-30 实机结果

- E 板已通过 10 MHz SWD 烧录、启动；固件选择 Chatbot UI，未编译微信 UI。
- 从实际 LVGL 对象读回摄像头入口范围为 `(156,276)`～`(203,323)`，
  48×48 图标按钮的四角均在 360×360 圆屏内。
- TP 运行状态读回为已打开，范围 360×360，交换/镜像标志全部为 0。
- 设备日志确认打开→关闭→再次打开预览，并持续输出
  `Chatbot preview frame ...: 256x192`，第二次打开记录到 480 帧后关闭。
- 256×192 预览采用实际对应尺寸的 SRAM 缓冲，没有使用 160×120 图像放大。
  调整前运行状态测得约 374 KiB 可用 SRAM，足以容纳增加的双缓冲开销。
- ARM 预览测试通过，模拟 PSRAM 共 1944 次访问均为对齐的 32 位操作。
- 已知绿线未标记为修复，按用户要求仅保留记录。

本机固件、配置、补丁、测试和交互日志保存在
`.cache/camera-checkpoints/20261130-chatbot-local-preview/`；该目录不随 Git 提交。

## 触摸中断验证

```powershell
$env:PYTHONPATH='D:\TuyaOpen\.cache\camera-test-deps'
.venv/Scripts/python.exe src/peripherals/tp/tests/run_irq_arm_tests.py --build apps/tuya.ai/your_chat_bot/.build
```

测试运行实际 CST816X、TDL 管理和 LVGL 输入端口的 ARM 代码，模拟 GPIO/I2C/LVGL 调度。
覆盖 INT 已恢复高电平后读取、ISR 内无 I2C/LVGL、空闲无 I2C 轮询、按下/移动/保持/松开、
读取失败保留状态并在后续任务循环重试（不依赖新的中断）、关闭禁用中断、无 INT 时轮询兼容，以及中断初始化失败的资源回收。
LVGL 自身的定时器继续处理长按与动画；这不意味着定时读取触摸芯片。

- 本轮实机 SWD 读回：PH4（GPIO 编号 116）已配置并启用中断，LVGL 输入模式为 2
  （`LV_INDEV_MODE_EVENT`），CPU 运行中，CFSR/HFSR 均为 0。
- 已移除平台驱动的周期性 `DVP frame ... capture=...` 正常采集日志，保留采集计数、
  初始化信息和异常日志。物理点击、长按与拖动的最终手感需在屏幕上确认。

## 2026-11-30 预览卡顿与 DCI 溢出对照

用户反馈持续 `DVP capture rejected` 与画面卡顿。串口多次出现 `stat1=0x12`，
包含 DCI FIFO 溢出标志。当前采集与预览读写 PSRAM 并行时，原 DMA 内存侧使用 SINGLE，
与四字 FIFO 满阈值配置组合，在本机预览负载下出现大量丢帧。

在相同固件、相同摄像头 `camera2`、相同 256×192 预览下，只在 DMA 禁用的配置阶段
切换内存侧 MBURST 位，保持外设侧 SINGLE、两侧数据宽度 32 位、FIFO 四字阈值不变。
没有修改摄像头时序或 SWD 速率。

| 状态 | 采样时间 | 采集次数 | 成功帧 | 拒收帧 | 成功采集 fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| 预览关闭，SINGLE | 9.02 s | 172 | 167 | 5 | 18.51 |
| 预览开启，SINGLE | 9.01 s | 172 | 86 | 86 | 9.54 |
| 预览开启，INC4 | 9.01 s | 173 | 173 | 0 | 19.20 |
| 回切 SINGLE | 9.01 s | 172 | 85 | 87 | 9.43 |
| 再次 INC4 | 9.01 s | 172 | 172 | 0 | 19.08 |

数据支持将 DMA 内存侧改为 `DMA_MEMORY_BURST_4_BEAT`，减少当前 PSRAM 并发访问下的溢出。
帧总字数不是 4 的倍数时回退 SINGLE；所有实际帧地址仍要求 32 字节对齐，每拍仍为 32 位。
本轮处理采集溢出和卡顿，不将此前暂缓的偶发绿线标记为已修复。
原始对照统计和筛选后的串口日志保存在本机检查点中。

## Canvas 调度与软件旋转验证

独立验证见 [摄像头最小预览对照](../../../examples/peripherals/camera/preview_compare/README.md)。
直刷约 19.2 fps；canvas 不主动唤醒 LVGL 时只绘制约 2 fps，逐帧唤醒后约 19.3 fps。
同一固件切换 90°软件旋转，仍约 19.3 fps，再切回 0°保持约 19 fps。
本轮在 Chatbot 摄像头打开、换帧与关闭后调用 lv_vendor_wake()，使事件输入模式下的新画面及时触发渲染。
保留板级 TUYA_DISPLAY_ROTATION_90 配置。


本轮正式工程已通过 10 MHz SWD 烧录启动，串口读到 `rotation:1`（90°）和
`LVGL touch input: GPIO interrupt mode`，并打开 256×192 摄像头预览。
用户确认“流畅多了”。CPU 运行中，PH4 中断已启用，CFSR/HFSR 为 0。
这是当前配置下的阶段性实机结果，不将此前暂缓的偶发绿线标记为已修复。

最后一轮正式工程采样 9.01 秒，成功采集 173 帧（19.19 fps），拒收 0 帧；该数值为采集计数，显示观感由用户确认。

## 后续待修复与日志

大分辨率的 DMA 分段支持已登记为 [CAM-001](../../../src/peripherals/camera/KNOWN_ISSUES.md)，本轮保持当前分辨率。
DVP 丢帧告警精简为 `DVP dropped=35 (+12), last=fifo overflow`：
表示累计拒收 35 帧，比上次告警增加 12 帧，最近原因是 FIFO 溢出。
首次失败立即告警，后续两次告警至少间隔 5 秒；累计数量不因成功帧而清零。
最新失败的剩余计数、DCI 状态、DMA 标志和耗时保存在 `s_dvp.last_drop_*` 中，供调试器读取。

2026-11-30 已更新到主仓库 `319eae2b`、GD32 平台 `b0323af`，保留并恢复原有本地修改，无合并冲突。
更新后的预览工程已编译并通过 10 MHz SWD 烧录启动；触摸仍为中断模式，旋转仍为 90°，CFSR/HFSR 均为 0。
本地改动备份位于 `.cache/before-pull-20261130-165309/`，对应 stash 保留。
