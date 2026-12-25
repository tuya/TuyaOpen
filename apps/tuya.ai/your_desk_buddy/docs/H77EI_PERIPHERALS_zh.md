# H77E Desk Buddy 外设及配置

本文对应 `your_desk_buddy 1.0.1`、板型 `GD32H77EI_DESK_BUDDY` 和主控 `GD32H77EIW`。平台版本由 [platform_config.yaml](../../../../platform/platform_config.yaml) 指定。H77E 的 Watch UI 构建使用 H77E 板级目录内的显示、输入、音频和电源代码。平台时钟、PSRAM 和网络接线取自 H77E 板级配置，Flash 布局使用芯片默认分区表。以下为当前固件的代码和构建配置，实测频率及波形以板上测量为准。[应用配置](../config/GD32H77EI_DESK_BUDDY.config) · [H77E 板级构建入口](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/CMakeLists.txt) · [H77E 平台配置](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/platform_config/gd32h77x.config)

## 外设一览

| 外设 | 接口和接线 | 当前配置 |
| --- | --- | --- |
| ST77916 圆屏 | SPI3/QSPI0。SCK PE12，CS PC4，IO0 PE14，IO1 PE13，IO2 PE9，IO3 PE10。RST PF14，DCX PH5 拉高，TE PE15 输入 | 360 × 360，RGB565，旋转 90°，Mode 0，命令单线、像素四线，像素传输由 TX/RX DMA 完成中断通知。LVGL v9 局部刷新在每轮首块等待 TE 上升沿 |
| 屏幕背光 | PH6，高有效。硬件路径为 `TUYA_PWM0`（TIMER0 CH0，AF1） | 1 kHz，默认 70%，UI 调节时最低驱动占空比为 5%。PWM 配置或输出检测失败时使用 PH6 GPIO，TIMER22 实现软件 PWM |
| CST816x 触摸 | I²C2，7 位地址 `0x15`。SCL PH7，SDA PH8，RST PH3，INT PH4 | EXTI4 下降沿唤醒 `lvgl_touch`，LVGL 从队列读取原生坐标，并由 90° 显示旋转统一完成坐标和手势方向变换。X/Y 交换和镜像关闭 |
| 旋钮与按键 | A 相 PH9，B 相 PB12，按键 PA0 | A/B 下拉，轮询，4 步/格，反向计数。PB12 与 SC7A20 的 PF12 共用 EXTI12，分配给 PF12。旋钮驱动按键高有效、浮空、消抖 20 ms。AI 按键也使用 PA0，配置为高有效、下拉、定时扫描，按下和松开事件由 Watch UI 组合成长按和连击 |
| SC7A20 三轴加速度计 | I²C2，7 位地址 `0x19`，INT1 PF12 | PF12 浮空输入，EXTI12 上升沿，量程 ±2 g，25 Hz 采样，高分辨率及 BDU。数据就绪中断唤醒 `watch_io` 读取 I²C |
| PCF8563 外置 RTC | I²C2，7 位地址 `0x51`，由 VBAT 供电 | 选装器件 U10。保存 UTC，启动时读取有效时间，云端校时后写回，断网后继续读取 RTC。关闭 CLKOUT 和倒计时器，保留时钟运行 |
| CI3422 语音模块 | UART3，RX PD0，TX PD1，PA15 接 CI3422 PC1（CI_WAKEUP） | 1 Mbaud。PA15 是高有效的扬声器流控信号。录音为 16 kHz、16 bit、单声道 PCM，20 ms/帧。UART 播放默认 MP3，AI 上行使用 Opus |
| TY1 / VW553 Wi-Fi 和 BLE | SPI1。SCK PC3，MISO PC2，MOSI PC1，CS PC0，复位 PH10 | Mode 0，分频 /16，CS-only v2，启用 DMA 和 AT 启动预热。配网启用 BLE 与 Wi-Fi AP，屏幕默认显示配网进度 |
| 调试串口 | USART0，TX PF4，RX PF5，AF4，接 CH9114F | 用于固件启动日志和 CLI |
| 电源保持与检测 | PC13 高有效保持电源，PA0 高有效连接编码器按键，PE4 低有效表示充电，PF6 接 ADC2_IN8 | 外部 0.9 V 核心供电，片内 SMPS 旁路。冷启动需按住 PA0 满 5 秒才拉高 PC13；运行时按住满 5 秒通过 `TDL_PWR_DOMAIN_MAIN` 释放锁存，充电中屏蔽关机；未充电且持续低压时自动关机。USB 供电时进入软关机，松手后重新长按 5 秒恢复界面 |
| APS6408L-3OBM-BA PSRAM | OSPI0 / OSPIM Port 0。CS PG6，SCK PF10，DQS PC5，IO0–IO7 依次为 PF8、PF9、PF7、PD3、PD4、PD5、PD6、PD7，RST PB1 | 8 MiB，75 MHz，八线 DDR，映射基址 `0x90000000`。AT 队列、AI 环形缓冲、摄像帧和相册 JPEG 共用后 4 MiB 的分配池 |
| OV5640 摄像头 | DVP0。D0–D7 依次为 PC6、PC7、PB13、PH12、PH14、PB6、PB8、PB9，PCLK PE3，HSYNC PH15，VSYNC PB7。PWDN PG5 共用。CN3 的复位为 PG2，控制总线 I²C2（PH7/PH8）。CN4 的复位为 PA10，控制总线 I²C3（PD12/PD13） | 默认 CN4。320 × 240、15 fps、YUV422，PCLK 分频 /4。进入识图页后打开，快门生成 JPEG 并提交 AI 识图 |
| 摄像头补光 | PE7，两灯 WS2812 串联 | 支持关闭、自动短闪和常亮，离开识图页关闭 |
| 下载与 Flash | SWD，直启向量表 `0x08000000` | `Watch_RTOS.hex` 覆盖向量表、CNVM 应用段和 `0x08200000` 的 ECNVM 段 |

[板级注册与引脚](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/board_com_api.c) · [电源与 ADC](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/tdd_power_deskbuddy.c) · [H77E Flash 分区](../../../../platform/GD32H77X/gd32h77x_os/chips/GD32H77EIW/partitions.csv)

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
| 相机预览双缓冲 | 158,720 B，248 × 160 RGB565 × 2 | 按需分配，暂停预览或关闭相机时回收 |
| 拍照工作帧 | 415,808 B，约 406.1 KiB | YUV422 副本与 JPEG 工作帧，完成后回收 |

相册 JPEG 只保存在片外 Flash 的 `/extflash/album/`。按本板构建的结构体大小、默认文件名、堆头和 8 字节对齐估算，片内 SRAM 中每张索引约 232 B，存满 200 张约 45.3 KiB。扫描和排序另需约 10.2 KiB，扫描结束即释放。以上不含解码与显示缓冲。

相册翻页使用 TJpgDec 按图块解码，保留前一行供双线性插值使用。对本机 4:2:2 JPEG，320 × 240 横图的解码工作区为 10,240 + 9 × 320 × 2 = 16,000 B，240 × 320 竖图为 14,560 B。缩放结果优先放在 PSRAM，中心裁剪后的 248 × 160 RGB565 显示缓冲每张占 79,360 B SRAM。翻页时新旧显示缓冲可能同时存在，另需计入压缩文件、堆管理和任务栈。

LVGL 的两块局部刷新缓冲各为 25,920 B，共 51,840 B 像素空间，另计分配对齐。识图预览在 AXI SRAM 按需分配一块 248 × 160 RGB565 显示缓冲，大小为 79,360 B。转换后的像素逐行通过 `tkl_system_memcpy()` 写入 PSRAM。UI 持有显示锁时将完整帧拷回 SRAM，LVGL 只读取 SRAM 显示缓冲。退出识图页或切换摄像头后释放。JPEG 编码工作区和上传所需的字节可访问副本也使用板内 SRAM。映射区仅执行 4 字节对齐的 32 位读写，零头通过 SRAM 中的字处理。串口每 10 秒输出 `Free heap size` 和 `Free psram heap size`，单位为字节。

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
- PF6 使用 ADC2_IN8，与 ADC0_CH21 的 VREFINT 交替各采 4 次，均为 12 位。根据 [GD32H77Exx 手册表 4-45](https://www.gd32mcu.com/data/documents/datasheet/GD32H77Exx_Datasheet_Rev0.9RC1.pdf#page=151)，出厂参考电压为 3.3 V。样板 0x1FF0F7D0 的低 12 位与 12 位实测码相符，按此估算 VREFP（mV）= 3300 × 校准码 / VREFINT 采样码。ADC0/1 已被占用、校准值或采样无效时回退到板级配置的 3.3 V。日志中 PF6 与 VREFINT 为原始码，VDD 为按 1:1 分压还原的系统电压。PF6 经 R56/R59 测量开关后的 VDD。USB 供电时，VDD 可由 D4 和 Q3B 供电，无法据此计算电芯电量。PE4 翻转时重新初始化电压滤波。

## 电池显示与 USB 供电推断

应用通过 [tdl_power_battery_get_status](../../../../src/peripherals/power/tdl_power/include/tdl_power_manage.h) 读取同一轮采样的电压、充电引脚有效性和瞬时状态、供电状态、电量档位及采样编号。驱动不支持该能力时返回 `OPRT_NOT_SUPPORTED`。原有 `tdl_power_battery_get_percent` 仍按设备信息换算，未校准为实际电芯 SOC，状态栏使用驱动返回的档位。

[DeskBuddy 电源驱动](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/tdd_power_deskbuddy.c) 首次读取电压或状态时启动 250 ms 周期采样。读取缓存不会推动状态变化，定时器不可用时按需采样，间隔至少 250 ms。原有充电状态接口保留即时读引脚的行为。[电池状态估算](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/private/tdd_power_estimator.h) 仅在驱动内部使用，每个设备的历史保存在 RAM 中。ETA4056 的 STDBY 未接入 MCU，USB_CTRL 也没有独立采样输入。PE4 高电平不能确认充满或拔线。以下时间按正常采样周期估算，所有电压均为板端 VDD。

- PE4 连续 3 次有效采样确认变化。低电平显示充电图标，高电平停止显示充电。状态不明时保留电池图标，日志使用 `unknown`。
- 电池冷启动等供电来源未知的场景，若不在停充观察期，PE4 未指示充电且 VDD 持续 5 秒低于 3.95 V，推测为电池供电。引脚或 ADC 读取失败会中断计时。这样即使开机后从未充电，也能触发主页低电提示和低电调光。
- 停充后观察 20 秒。若 VDD 连续 8 秒至少为 3.98 V，且相对充电末段的平滑值下降不超过 60 mV，显示疑似 USB 供电。若窗口结束时仍低于 3.98 V，暂按电池供电处理。即使没有历史，连续 8 秒达到 4.30 V 也会显示 USB 图标。
- 已推断 USB 供电后，若 VDD 低于 4.30 V 且相对确认时下降至少 120 mV 或降至 3.95 V 以下，持续 5 秒后切回电池显示。降至 3.50 V 或以下时立即退出 USB 显示。已推断电池供电后，VDD 相对近期平滑值升高至少 150 mV 且达到 4.00 V，持续 8 秒也可推断重新接入。负载变化可能引起误判。
- 电池图标的下降分界为 3.75 V、3.60 V、3.50 V，回升增加 40 mV。满格仅表示最高电压档。停充或推断拔线后保护原有档位约 30 秒，普通降档再连续确认 10 秒，每次下降一档。低电告警单独确认 2 秒，不受保护窗口限制。无有效电池历史时按当前电压初始化。
- 推断结果仅用于显示，不参与长按或低压保护。未充电且连续读到 3 个不同采样编号的有效电压不高于 3.30 V 时触发低压关机；充电中屏蔽 5 秒长按关机。运行时长按 5 秒或低压保护通过 `tdl_power_domain_set(..., TDL_PWR_DOMAIN_MAIN, FALSE)` 拉低 PC13；电池供电时直接掉电，USB 供电时进入软关机，松手后重新长按 5 秒会重新置为开启并恢复 UI。[电源采样](../../../../boards/GD32H77X/GD32H77EI_DESK_BUDDY/tdd_power_deskbuddy.c) · [状态刷新](../src/desk_buddy_ui.c)


### 主机验证

在仓库根目录执行 `sh boards/GD32H77X/GD32H77EI_DESK_BUDDY/tests/run.sh`，验证驱动定时采样、重复读取、状态去抖、采样故障、低电告警及 TDL 可选接口分发。脚本只在主机使用模拟输入。加入 `--replay` 可从标准输入逐行读取时间标签、充电有效电平是否激活（1 或 0）、滤波后 VDD（mV）和保持的 250 ms 周期数量，用空格分隔。回放聚合日志只能近似还原变化过程。
