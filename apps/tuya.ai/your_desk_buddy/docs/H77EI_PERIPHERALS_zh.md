# H77E Desk Buddy 外设及配置

本文对应 `your_desk_buddy 1.0.1`、板型 `GD32H77EI_DESK_BUDDY` 和主控 `GD32H77EIW`。基线为 TuyaOpen `7c441045`、GD32H77X `f6a1f22` 及当前工作区的改动。H77E 的 Watch UI 构建使用 H77E 板级目录内的显示、输入、音频和电源代码。平台时钟、PSRAM、网络接线和 Flash 布局取自 H77E 板级配置。以下为当前固件的代码和构建配置，实测频率及波形以板上测量为准。[应用配置](../app_default.config) · [H77E 板级构建入口](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/CMakeLists.txt) · [H77E 平台配置](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/platform_config/gd32h77x.config)

## 外设一览

| 外设 | 接口和接线 | 当前配置 |
| --- | --- | --- |
| ST77916 圆屏 | SPI3/QSPI0。SCK PE12，CS PC4，IO0 PE14，IO1 PE13，IO2 PE9，IO3 PE10。RST PF14，DCX PH5 拉高，TE PE15 输入 | 360 × 360，RGB565，旋转 90°，Mode 0，命令单线、像素四线，像素传输由 TX/RX DMA 完成中断通知。LVGL v9 局部刷新在每轮首块等待 TE 上升沿 |
| 屏幕背光 | PH6，高有效。硬件路径为 `TUYA_PWM0`（TIMER0 CH0，AF1） | 1 kHz，默认 70%，UI 调节时最低驱动占空比为 5%。PWM 配置或输出检测失败时使用 PH6 GPIO，TIMER22 实现软件 PWM |
| CST816x 触摸 | I²C2，7 位地址 `0x15`。SCL PH7，SDA PH8，RST PH3，INT PH4 | EXTI4 下降沿唤醒 `lvgl_touch`，LVGL 从队列读取原生坐标，并由 90° 显示旋转统一完成坐标和手势方向变换。X/Y 交换和镜像关闭 |
| 旋钮与按键 | A 相 PH9，B 相 PB12，按键 PA0 | A/B 下拉，轮询，4 步/格，反向计数。PB12 与 SC7A20 的 PF12 共用 EXTI12，分配给 PF12。旋钮驱动按键高有效、浮空、消抖 20 ms。AI 按键也使用 PA0，配置为高有效、下拉、定时扫描，按下和松开事件由 Watch UI 组合成长按和连击 |
| SC7A20 三轴加速度计 | I²C2，7 位地址 `0x19`，INT1 PF12 | PF12 浮空输入，EXTI12 上升沿，量程 ±2 g，10 Hz 采样，高分辨率及 BDU。数据就绪中断唤醒 `watch_io` 读取 I²C |
| PCF8563 外置 RTC | I²C2，7 位地址 `0x51`，由 VBAT 供电 | 选装器件 U10。保存 UTC，启动时读取有效时间，云端校时后写回，断网后继续读取 RTC。关闭 CLKOUT 和倒计时器，保留时钟运行 |
| CI3422 语音模块 | UART3，RX PD0，TX PD1，PA15 接 CI3422 PC1（CI_WAKEUP） | 1 Mbaud。PA15 是高有效的扬声器流控信号。录音为 16 kHz、16 bit、单声道 PCM，20 ms/帧。UART 播放默认 MP3，AI 上行使用 Opus |
| TY1 / VW553 Wi-Fi 和 BLE | SPI1。SCK PC3，MISO PC2，MOSI PC1，CS PC0，复位 PH10 | Mode 0，分频 /16，CS-only v2，启用 DMA 和 AT 启动预热。配网启用 BLE 与 Wi-Fi AP，屏幕默认显示配网进度 |
| 调试串口 | USART0，TX PF4，RX PF5，AF4，接 CH9114F | 用于固件启动日志和 CLI |
| 电源保持与检测 | PC13 高有效保持电源，PE4 低有效表示充电，PF6 接 ADC2_IN8 | 外部 0.9 V 核心供电，片内 SMPS 旁路。当前调试配置持续拉高 PC13，按键关机和低压关机关闭，电压与充电状态仍会采样 |
| APS6408L-3OBM-BA PSRAM | OSPI0 / OSPIM Port 0。CS PG6，SCK PF10，DQS PC5，IO0–IO7 依次为 PF8、PF9、PF7、PD3、PD4、PD5、PD6、PD7，RST PB1 | 8 MiB，75 MHz，八线 DDR，映射基址 `0x90000000`。AT 队列、AI 环形缓冲、摄像帧和相册 JPEG 共用后 4 MiB 的分配池 |
| OV5640 摄像头 | DVP0。D0–D7 依次为 PC6、PC7、PB13、PH12、PH14、PB6、PB8、PB9，PCLK PE3，HSYNC PH15，VSYNC PB7。PWDN PG5 共用。CN3 的复位为 PG2，控制总线 I²C2（PH7/PH8）。CN4 的复位为 PA10，控制总线 I²C3（PD12/PD13） | 默认 CN4。320 × 240、15 fps、YUV422，PCLK 分频 /4。进入识图页后打开，快门生成 JPEG 并提交 AI 识图 |
| 摄像头补光 | PE7，两灯 WS2812 串联 | 支持关闭、自动短闪和常亮，离开识图页关闭 |
| 下载与 Flash | SWD，直启向量表 `0x08000000` | `Watch_RTOS.hex` 覆盖向量表、CNVM 应用段和 `0x08200000` 的 ECNVM 段 |

[板级注册与引脚](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/board_com_api.c) · [电源与 ADC](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/board_power.c) · [H77E Flash 分区](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/platform_config/partitions.csv) · [H77E 原理图](<../../../../platform/document/H77e_TY1  SCH 20261123 PSRAM.pdf>)

## 内存分布

下表为 `your_desk_buddy 1.0.1` 的链接结果和运行时配置。AXI SRAM 的 FreeRTOS 堆容量和 DTCM 任务堆容量来自链接器，运行时剩余量随任务、联网、界面和拍照状态变化。

| 区域 | 地址 | 容量或占用 |
| --- | --- | --- |
| AXI SRAM | `0x24000000` | 768 KiB。静态数据、RAM 代码及对齐共 49.1 KiB，libc 堆预留 16 KiB，FreeRTOS 共享堆预留 694.9 KiB，主栈预留 8 KiB |
| DTCM | `0x20000000` | 链接区 256 KiB。本版静态段 0 B，任务栈及 TCB 分配池预留 224 KiB |
| PSRAM 映射窗口 | `0x90000000` | 8 MiB，当前分配池从 `0x90400000` 开始，保留末尾 32 B 后可分配 4,194,272 B |
| CNVM 烧录镜像 | `0x08000000` | 72,840 B，包含向量表和段间填充 |
| ECNVM 程序及资源 | `0x08200000` | 1,765,287 B |

| PSRAM 使用项 | 占用 | 生效时机 |
| --- | ---: | --- |
| AT 事件数据和文本槽 | 51,200 B | AT 启动时分配，验证失败时使用板内 SRAM |
| 录音环形缓冲 | 16,001 B 请求，按 32 字节取整为 16,032 B | 录音组件初始化 |
| AI 上行环形缓冲 | 20,480 B／会话，最多两个会话 | 按需创建 |
| AI 下行环形缓冲 | 20,480 B | AI 输出初始化 |
| 播放器环形缓冲 | 16,384 B | 播放器内存输入初始化 |
| 摄像头原始帧池 | 460,992 B，约 450.2 KiB | 320 × 240 YUV422 × 3，含帧地址对齐，退出识图页后回收 |
| 拍照工作帧 | 415,808 B，约 406.1 KiB | YUV422 副本与 JPEG 工作帧，完成后回收 |
| 相册 JPEG | 按每张 JPEG 的实际长度向上取整至 32 字节边界，最多保留 10 张 | 每次拍照保存，最多保留约 2.5 MiB 的本地拍照 JPEG，断电清空 |

LVGL 的两块局部刷新缓冲各为 25,920 B，共 51,840 B 像素空间，另计分配对齐。识图预览沿用分支的双缓冲方案，在 AXI SRAM 按需分配两块 256 × 192 RGB565 像素缓冲，共 196,608 B。退出识图页或切换摄像头后释放。JPEG 编码工作区和上传所需的字节可访问副本也使用板内 SRAM。本版沿用分支 PSRAM 相册后端和安全拷贝接口。映射区仅执行 4 字节对齐的 32 位读写，零头通过 SRAM 中的字处理。串口每 10 秒输出 `Free heap size` 和 `Free psram heap size`，单位为字节。

[运行时内存日志](../src/desk_buddy_chat.c) · [摄像头与相册接入](../src/desk_buddy_camera.c) · [PSRAM 拷贝实现](../../../../platform/GD32H77X/tuyaos/tuyaos_adapter/src/system/tkl_memory.c)

## 显示和背光启动

1. 板级先配置 PH6 背光、PH5、PE15 和 QSPI 复用，再注册 ST77916。PH6 的 PWM 复用失败时，面板仍以 GPIO 背光配置完成注册。
2. LVGL 打开显示设备时执行面板复位和初始化，复位前等待 200 ms、低电平 300 ms、高电平 200 ms，初始化后等待 120 ms。面板驱动同步刷白后点亮背光。启动日志依次可见 `LCD R48`、`LCD startup clear complete` 和 `[BL] PH6 ... active`。
3. SPI3 的单线命令和四线像素使用同一时钟。板级请求 46.875 MHz，当前配置按 APB2 / 8 计算约 37.5 MHz。
4. LVGL v9 使用两块 360 × 36 像素的 RGB565 局部刷新缓冲，沿用 10 ms 的 LVGL 定时器周期。显示任务传输上一块区域时，LVGL 可绘制下一块。提交前等待上一块完成，随后复用提交描述符。
5. 首块提交时，显示任务等待 PE15 的 TE 上升沿，使写入起点与面板扫描同步。同一轮的其余块直接发送。首次同步成功会记录 `QSPI refresh synchronized on TE pin 79`。中断初始化失败或等待超过 25 ms 后，本次打开期间继续异步刷新。此设置影响该板全部 LVGL v9 局部刷新页面。

[面板驱动](../../../../src/peripherals/display/tdd_display/src/qspi/tdd_display_qspi.c) · [QSPI 驱动](../../../../platform/GD32H77X/tuyaos/tuyaos_adapter/src/driver/tkl_qspi.c) · [LVGL 缓冲配置](../../../../src/liblvgl/v9/port/lv_port_disp.c)

## I²C2 共用与传感器行为

- PCF8563、CST816x 和 SC7A20 共用 100 kHz I²C2。写寄存器时逐字节等待 `TI`，末字节后等待 `TC` 或 `STOP`。寄存器读取采用重复 START，逐字节等待 `RBNE`。异常时在持有总线锁期间停止事务并重置控制器，超时且 SDA 仍低时尝试恢复总线。控制器的标志等待上限为 20 ms。[共享 I²C 实现](../../../../platform/GD32H77X/tuyaos/tuyaos_adapter/src/driver/tkl_i2c.c)
- 触摸 IRQ 只发信号量，触摸任务在 LVGL 显示锁外读 I²C。读取失败时每隔 10 ms 重试一次，最多两次。长按计时使用缓存，重试耗尽后释放缓存的按压状态。[触摸输入](../../../../src/liblvgl/v9/port/lv_port_indev.c)
- SC7A20 用三轴加速度和重力方向识别摇晃、左倾、右倾、加速和拿起。加速、摇晃和侧倾触发主页 GIF 和动作标签，持续约 1.5 秒。左右动作按重力向量在 X 轴上的分量判定侧倾。读取失败后每隔 100 ms 重试当前采样。连续 3 秒无有效样本后关闭采样，按 5 秒间隔尝试重新打开。[运动识别](../src/desk_buddy_motion.c)
- RTC 的 `STOP` 或低电压标志出现时，驱动丢弃该时间。TuyaOpen 在 `tuya_iot_init()` 中初始化 RTC，并每 30 秒读取 RTC 回填系统时间；云端校时成功后由 SDK 写回 UTC。Watch UI 只读取 `tal_time`，根据系统时区显示本地时间。[SDK RTC 管理](../../../../src/tuya_cloud_service/cloud/tuya_iot.c) · [TAL RTC](../../../../src/tal_driver/rtc/tal_rtc.c) · [PCF8563 驱动](../../../../platform/GD32H77X/gd32h77x_os/components/drivers/rtc/gd32h77x_pcf8563.c) · [时间显示](../src/desk_buddy_ui.c)
- PF6 的 ADC 配置为 12 bit，参考电压 3.3 V，每次读 4 个样本并平均，板级按 1:1 分压换算。电压和充电状态每 250 ms 采样，状态栏按 4.20 V、3.75 V 和 3.50 V 附近的阈值分级显示。[电源采样](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/board_power.c) · [状态刷新](../src/desk_buddy_ui.c)
