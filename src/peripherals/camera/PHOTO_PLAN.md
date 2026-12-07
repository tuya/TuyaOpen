# 摄像头帧管理与同步拍照实施方案

状态：原始设计方案（2026 年 11 月 27 日），保留当时的设计背景。

2026-11-30 执行进度：受控帧接口、同步拍照组件及 ARM 测试代码已落地；
`your_chat_bot` 当前只启用本地预览，拍照和相册按用户要求暂缓。
当前接口与验证结果见 [组件说明](README.md) 和
[Chatbot 预览记录](../../../apps/tuya.ai/your_chat_bot/CAMERA_PREVIEW.md)。
板上拍照性能、内存峰值和完整回归仍待验收；大帧 DMA 分段属于 GD32H77X 平台
后端限制，已登记在
[DVP DMA 分段文档](../../../platform/GD32H77X/docs/dvp-dma-segmentation.md)，本轮只记录，后续修复。

目标是在摄像头驱动组件中提供安全帧管理和同步拍照能力，替换 `your_chat_bot` 摄像头链路中分散的内存分配和裸指针访问。GD32H779 的大块帧数据存放在 PSRAM，实际 PSRAM 读写必须使用对齐的 32 位访问。

## 已确定的行为

- 摄像头持续输出 YUV422，用于预览和拍照，不要求同时输出 JPEG。
- 拍照使用调用时最近一张完整 YUV 帧，不做人为延时，不等待下一帧。
- 没有可用帧立即返回未就绪；已有拍照请求在处理时立即返回忙。
- 拍照接口同步返回 JPEG 帧句柄。同步包含复制和编码耗时，不承诺立即完成。
- 拍照功能由 TDL camera 提供，JPEG 算法放在 `tal_image`，应用只负责展示、保存、上传和识别。
- 第一版不增加延时拍照和异步拍照回调，不修改传感器为 JPEG 模式。

## 当前实现与需要替换的位置

| 位置 | 当前行为 | 计划 |
| --- | --- | --- |
| [TDL 帧管理](tdl_camera/src/tdl_camera_manage.c) | 帧结构暴露数据指针，回调返回后归还采集帧；分配依据 `ENABLE_EXT_RAM` | 增加受控帧接口、GD32 PSRAM 分配策略和最新完整帧管理 |
| [GD32 DVP](../../../platform/GD32H77X/tuyaos/tuyaos_adapter/src/driver/tkl_dvp.c) | 仅支持 YUV422，DMA 使用 32 位宽度 | 保留 YUV 路径，补齐地址、容量和所有权检查，验证 DMA 直写 PSRAM |
| [AI video](../../ai_components/ai_video/src/ai_video_input.c) | 请求 JPEG 与 YUV 同时输出；JPEG 回调保存一次，获取照片时再申请并复制一次 | 改为 YUV 采集，调用 TDL 同步拍照，移除旧 JPEG 等待和复制路径 |
| [应用 UI 动作](../../../apps/tuya.ai/your_chat_bot/src/app_ui_action.c) | 将 YUV 裸指针传给 UI，拍照取得连续 JPEG 地址 | 传递受控帧，明确消息和照片的所有权 |
| [微信摄像头 UI](../../ai_components/ai_ui/src/wechat/ai_ui_wechat_camera.c) | 每帧申请 RGB565 缓存后转换并交给 LVGL | 复用显示缓存，分块读取 YUV，审查 LVGL 的直接像素读取 |
| [引导式微信摄像头 UI](../../ai_components/ai_ui/src/guided_wechat/guided_wechat_camera.c) | 存在类似预览分配与转换路径 | 与微信摄像头 UI 同步迁移 |
| [JPEG 抽象](../../tal_image/include/tal_image_jpeg_codec.h) | 仅有信息查询和解码 API | 增加面向受控输入输出的 JPEG 编码能力 |
| [JPEG 库内存管理](../../libjpegturbo/src/jmemnobs.c) | 混用 `tal_malloc` 与可能映射到 PSRAM 的 `Malloc` | 编码器工作对象和工作区明确放 SRAM |

## 模块职责

TKL 与 TDD 负责传感器和 DCI DMA 采集。TDL camera 负责采集帧生命周期、最新完整帧、应用帧缓存、同步拍照以及资源回收。`tal_image` 负责通用 JPEG 编码算法，通过输入读取和输出回调连接帧存储，不反向依赖 TDL camera。

`ai_video` 负责应用侧摄像头使用流程，不再管理照片原始内存。相册、识别、上传和 UI 是照片的消费者，不进入摄像头驱动组件。

## 帧接口契约

以下名称和签名用于表达契约，实施时对齐仓库命名和错误码。

```c
typedef struct tdl_camera_frame *TDL_CAMERA_FRAME_HANDLE_T;

OPERATE_RET tdl_camera_frame_create(
    uint32_t capacity, TDL_CAMERA_FRAME_HANDLE_T *out_frame);
OPERATE_RET tdl_camera_frame_copy(
    TDL_CAMERA_FRAME_HANDLE_T dst, TDL_CAMERA_FRAME_HANDLE_T src);
OPERATE_RET tdl_camera_frame_get_info(
    TDL_CAMERA_FRAME_HANDLE_T frame, TDL_CAMERA_FRAME_INFO_T *out_info);
OPERATE_RET tdl_camera_frame_read(
    TDL_CAMERA_FRAME_HANDLE_T frame, uint32_t offset,
    void *sram_dst, uint32_t len);
OPERATE_RET tdl_camera_frame_release(TDL_CAMERA_FRAME_HANDLE_T frame);
```

- 句柄隐藏存储地址。公开信息包含格式、宽高、有效长度；YUV 还包含行步长和 UYVY 或 YUYV 顺序。JPEG 不使用原始图像步长。
- `create` 分配容量，初始有效长度为零。容量和有效数据长度分开记录；尺寸、容量计算检查溢出。
- `copy` 检查源帧有效性和目标容量，同时复制有效数据与图像信息。失败后目标标为无有效数据，不能继续使用旧信息解释部分新数据。
- `read` 支持任意字节偏移和长度，检查有效数据边界；调用者提供可按字节访问的 SRAM 目标。底层负责 PSRAM 上的对齐读取与尾部处理。
- `release` 释放应用创建或拍照返回的帧。回调借用帧在回调结束后失效，应用不能释放或异步持有它。
- 帧存储模块保留内部写入和追加能力，供编码输出使用，不向业务暴露通用裸指针写入接口。
- `release` 不表示归还复用池。应用预创建的帧处理完放回空闲队列，退出时才 `release`。

应用需要异步处理预览时，初始化创建有限数量缓存；回调取得空闲缓存后 `copy` 并入队；处理线程使用完归还。无空闲缓存时丢帧，不无限分配。

## 同步拍照接口

```c
OPERATE_RET tdl_camera_take_photo(
    TDL_CAMERA_HANDLE_T camera,
    const TDL_CAMERA_PHOTO_CFG_T *cfg,
    TDL_CAMERA_FRAME_HANDLE_T *out_photo);
```

第一版配置包含 JPEG 质量，输出尺寸沿用采集尺寸，不引入缩放、裁剪和延时参数。JPEG 输出容量受组件配置上限约束，容量不足明确失败，不能发布截断照片。

调用开始先将 `*out_photo` 设为 `NULL`。成功时交付完整 JPEG，所有权交给调用者；调用者完成所有消费后 `frame_release`。失败时组件清理中间资源，不交付半成品。同一摄像头只允许一个拍照请求在途。

调用方使用应用工作线程。不得从摄像头采集或帧回调调用同步拍照，避免重入和依赖等待；不得在 UI 线程或持有 LVGL 锁时执行编码。同步编码可由调用线程执行，工作内存在组件管理的堆或工作区中，不需要为此强制创建额外编码线程。

## 最新帧与拍照期间的所有权

```text
持续采集 → TDL 发布最新完整 YUV 帧 → 预览消费
                    ↓ 同步拍照
          固定源帧所有权并复制到独立 YUV 缓存
                    ↓ 释放源帧保护
               分块编码 JPEG
                    ↓
               返回照片句柄
```

最新帧必须有组件内部的所有权记录，不能仅保存一个回调返回后可能失效的地址。发布最新帧、拍照取得源帧保护和归还旧帧应采用短临界区或短时锁；完整图像复制和编码不能在临界区执行。

实施时先设计内部引用或占用状态，保证采集 DMA 不会覆盖拍照正在复制的帧。源帧只保护到复制结束，编码处理独立副本。采集缓冲区数量必须覆盖最新帧、采集中帧和复制中可能被替换的旧帧；根据实际状态迁移核定数量，不直接假设两帧足够。资源不足采用明确的丢帧或忙策略。

关闭摄像头时先阻止新请求，再等待已有复制和编码结束，最后释放最新帧及内部工作区。已成功交付给应用的 JPEG 保持有效，直到应用释放。停止预览和关闭采集的语义应分别核对。

## JPEG 编码与 PSRAM 访问

优先验证仓库已有 `libjpegturbo` 的普通顺序 JPEG 编码路径，通过 `jpeg_write_raw_data` 分批送入 Y、Cb、Cr。它需要分量数据，摄像头的 UYVY 或 YUYV 不能直接作为输入平面传入。

1. 从受控 YUV 帧分块读取到 SRAM。
2. 在 SRAM 中拆分 Y、Cb、Cr，按照编码器 MCU 行要求组织和补齐边缘。
3. 编码器对象、分量缓冲区及输出暂存区均放 SRAM；避免内部 `Malloc` 跟随外部 RAM 开关落到受限 PSRAM。
4. JPEG 输出先写 SRAM 暂存区，再由组件内部追加接口安全写入 PSRAM；记录真实字节长度，尾部通过对齐访问处理。
5. 采用质量参数，不将原来的 JPEG 目标大小配置直接解释为相同编码语义。第一版关闭需要全图系数缓存的渐进式与全图 Huffman 优化路径。
6. 编码失败通过错误返回清理资源，禁止库默认错误处理终止整个系统。

32 位对齐表示地址按 4 字节对齐且实际读写宽度为 32 位。缓冲区可继续按 32 字节分配，以兼顾 DMA 和缓存维护；这不能替代对访问宽度的约束。不得用普通 `memcpy`、字节或半字解引用绕过安全路径。初始化诊断、CRC、JPEG 头检查同样适用。

320×240 YUV422 的有效数据为 153600 字节，即 150 KiB。一份独立拍照副本增加 150 KiB PSRAM 占用，另需采集帧池、JPEG 输出及 SRAM 编码工作区；最终峰值须实测。编码结果大小随画面内容和质量变化，不能固定按原始帧的百分比保证容量。

## 显示和照片消费者的边界

帧句柄安全不等于 LVGL 渲染安全。当前 canvas 直接读取 RGB565 地址，不能直接把受限 PSRAM 缓冲区交给它。先根据 SRAM 预算选择缩小后的 SRAM 预览缓存；若必须把显示图像放 PSRAM，则需适配图像读取或绘制路径，并审查字节和半字读取。

JPEG 缩略图解码、相册保存、AI 上传也要审查。支持流式消费的接口通过 `frame_read` 获取 SRAM 数据块；只接受连续指针的接口须增加读取适配或明确的 SRAM 中转方案。不得仅改变 `ai_video_get_jpeg_frame` 返回类型，却在下游重新暴露 PSRAM 地址。

## 实施动作与验收顺序

| 步骤 | 动作与涉及模块 | 完成条件 |
| --- | --- | --- |
| 1 | 核定接口、错误码、YUV 顺序、行步长、最新帧状态及 SRAM 和 PSRAM 预算 | 明确源帧、应用帧和照片的所有权，确定首个验证分辨率为 320×240 |
| 2 | 在 TDL 增加受控帧模块及 GD32 PSRAM 存储适配 | `create/copy/get_info/read/release` 可用；覆盖越界、任意偏移、尾部、容量不足和失败清理 |
| 3 | 接通最新完整帧发布和内部保护，核定采集帧池数量 | 无帧立即失败；连续采集、复制、关闭交错时无覆盖、悬空指针和帧池泄漏 |
| 4 | 在 `tal_image` 验证编码器跨平台构建，增加分块输入输出适配 | 测试 YUV 能生成可解码 JPEG；尺寸、字节顺序、边缘补齐和失败处理正确 |
| 5 | TDL 集成同步拍照，加入请求互斥及资源管理 | 最新帧复制后编码返回；忙、内存不足、输出溢出和关闭均有确定行为 |
| 6 | 替换 `ai_video` 和 `your_chat_bot` 的拍照调用 | YUV 单路采集；移除旧 JPEG 双份复制和等待下一帧机制；拍照在应用工作线程执行 |
| 7 | 迁移预览、缩略图、相册、识别和上传调用链 | 帧数据不再由业务自行申请并裸指针读写；各 UI 变体使用相同安全路径 |
| 8 | 完成 GD32H779 板上验证和回归 | 测量复制与编码耗时、栈和 SRAM 峰值、PSRAM 峰值及预览影响；持续拍照和反复开关无资源增长 |

先完成帧和编码单元验证，再跑最小摄像头拍照示例，最后接入完整 `your_chat_bot`。GD32 DMA 直写 PSRAM 的可靠性单独验证，32 位 DMA 配置本身不代表总线路径已经验证。硬件测试覆盖高细节画面、高质量大输出、资源不足、并发拍照和关闭场景。

## 交付内容

- 摄像头受控帧 API 与同步拍照 API，配套所有权和线程调用说明。
- GD32 PSRAM 安全存储适配及最新帧管理。
- JPEG 编码输入输出适配与明确的 SRAM 内存策略。
- 最小拍照示例和有意义的边界、错误路径测试。
- `your_chat_bot`、`ai_video` 和实际启用的 UI 及照片消费者迁移。
- 板上性能、内存峰值、稳定性结果，以及未完成的消费者适配清单。
