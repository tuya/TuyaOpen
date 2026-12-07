# 摄像头帧与拍照

摄像头组件支持受控帧缓存和同步拍照。启用 `ENABLE_CAMERA_PHOTO` 后，组件保留最新完整 YUV422 帧，调用 `tdl_camera_take_photo` 复制该帧并编码为 JPEG。没有可用帧时返回未就绪，不等待下一帧，也不做人为延时。

## 同步拍照

```c
#include "tdl_camera_manage.h"

TDL_CAMERA_PHOTO_CFG_T cfg = {.quality = 75};
TDL_CAMERA_FRAME_HANDLE_T photo = NULL;
OPERATE_RET rt = tdl_camera_take_photo(camera, &cfg, &photo);
if (rt == OPRT_OK) {
    TDL_CAMERA_FRAME_INFO_T info;
    uint8_t block[256];
    tdl_camera_frame_get_info(photo, &info);
    for (uint32_t offset = 0; offset < info.data_len;) {
        uint32_t len = info.data_len - offset;
        if (len > sizeof(block)) {
            len = sizeof(block);
        }
        rt = tdl_camera_frame_read(photo, offset, block, len);
        if (rt != OPRT_OK) {
            break;
        }
        /* 同步消费 block，例如写文件；不能将局部数组交给异步操作。 */
        offset += len;
    }
    tdl_camera_frame_release(photo);
}
```

在应用工作线程调用，接口包含帧复制和编码耗时。不得从摄像头帧回调、UI 线程、持有显示锁的代码或中断调用。摄像头开关和配置由一个应用控制线程串行管理。

| 返回值 | 含义 |
| --- | --- |
| `OPRT_OK` | 返回应用拥有的完整 JPEG，使用完必须释放 |
| `OPRT_RESOURCE_NOT_READY` | 摄像头未打开或尚无完整 YUV 帧 |
| `OPRT_EXCEED_UPPER_LIMIT` | 同一摄像头已有拍照请求 |
| `OPRT_BUFFER_NOT_ENOUGH` | JPEG 超过 `CAMERA_PHOTO_MAX_BYTES` 上限 |
| `OPRT_MALLOC_FAILED` | 帧缓存或编码工作区分配失败 |
| `OPRT_COM_ERROR` | 存储访问或编码失败 |
| `OPRT_NOT_SUPPORTED` | 未启用拍照功能 |

所有失败路径将照片输出置为 `NULL`。JPEG 质量范围为 1 到 100，照片分辨率沿用当前采集尺寸。输出容量默认上限 256 KiB，可通过 Kconfig 调整，实际 JPEG 长度通过帧信息查询。输出溢出直接失败，不返回截断图片。

## 受控帧使用

`tdl_camera_frame.h` 提供 `create`、`copy`、`get_info`、`read` 和 `release`。帧数据地址隐藏，应用不应通过私有头文件取得地址。

在 GD32 映射 PSRAM 模式下，分配和数据移动经过 PSRAM 分配器与安全复制接口。`read` 可接受任意有效字节偏移和长度，目标必须是 SRAM。底层负责实际 PSRAM 上的 32 位对齐访问。

`get_frame_handle_cb` 接收借用句柄，仅在回调期间有效，不能释放或放进异步队列。需要异步处理时，先创建应用帧缓存，再在回调中 `copy`，将副本入队。使用有限数量缓存循环复用，无空闲缓存时丢帧；退出时再释放这些缓存。

旧的裸指针回调保留兼容，但使用它的调用方仍需自行遵守存储约束；它不属于安全帧接口。新的聊天机器人预览和摄像头自检使用借用句柄。

## 内存与预览

启用拍照时采集帧池至少保留三帧，分别覆盖最新帧、采集和复制期间可能被替换的帧。拍照复制完成后立即归还源帧引用，JPEG 编码使用独立 YUV 副本。帧池按设备保留用于再次打开，当前没有设备注销或回收整个采集池的 API。

320×240 YUV422 每帧 150 KiB。拍照期间至少包括采集帧池、150 KiB YUV 副本和 JPEG 输出容量。JPEG 编码使用 SRAM 工作对象、八行分量数据和 1 KiB 输出暂存区，不分配整帧 RGB；工作区总峰值仍需板上测量。

`your_chat_bot` 在 GD32 上使用 320×240 YUV 输入。Chatbot 本地预览使用 256×192 SRAM RGB565 双缓冲；微信和引导式微信预览宽度最多为 160 像素。它们均避免 LVGL 对受限 PSRAM 作半字读取。预览和照片分辨率彼此独立。

现有相册、缩略图解码、MCP 和识别接口仍接收连续地址。`ai_video_photo_acquire()` 集中取出一份可按字节访问的 JPEG，`ai_video_photo_release()` 成对释放；`ai_video_get_jpeg_frame()` 是拍照加取出的封装。之所以必须拷贝：GD32H77X 的 mapped PSRAM 只允许对齐 word 访问，帧指针不能直接交给这些按字节读的消费者。消费阶段会额外占用一份实际 JPEG 大小的内存，不足时返回错误。后续可以为消费者增加分块读取接口以取消这份副本。

## Windows 构建与验证

在 SDK 根目录初始化环境，然后构建最小拍照示例：

```powershell
. .\export.ps1
Set-Location examples/peripherals/camera/snapshot
tos.py config choice -c GD32H779I_DESK_BUDDY.config
tos.py build
```

示例周期性调用同步拍照并输出大小、CRC 和耗时。示例中的一秒间隔只用于测试节奏，不是拍照 API 的延时。

聊天机器人统一使用 Desk Buddy 主配置（包含 Chatbot UI、预览、拍照和相册）：

```powershell
Set-Location D:\TuyaOpen\apps\tuya.ai\your_chat_bot
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

该配置默认使用 camera2，并启用预览、拍照、JPEG 编码和相册。接入与操作说明见
[your_chat_bot 本地预览](../../../apps/tuya.ai/your_chat_bot/CAMERA_PREVIEW.md)。
对应的预览 ARM 测试为：

```powershell
.venv\Scripts\python.exe src/peripherals/camera/tests/run_preview_arm_tests.py --build apps/tuya.ai/your_chat_bot/.build
```

ARM 仿真测试使用构建后的 `compile_commands.json` 和 `liblibjpegturbo.a`，另需安装 `unicorn`、`Pillow` 和 `pyelftools`。在 SDK 根目录运行：

```powershell
.venv\Scripts\python.exe src/peripherals/camera/tests/run_arm_tests.py --build examples/peripherals/camera/snapshot/.build
```

测试运行实际帧管理和编码代码，验证任意偏移读取、容量边界、两种 YUV 顺序、JPEG 解码、分配及读写失败清理，以及复制期间最新帧替换。模拟 PSRAM 接口检查访问宽度和地址对齐，不模拟真实 OSPI 控制器或 DMA 总线。

板上验收仍需测量 DCI DMA 直写 PSRAM 的稳定性、编码耗时、任务栈和堆峰值、持续预览与拍照并发，以及反复开关后的资源占用。

## 平台限制

摄像头组件本身不定义具体分辨率和 DMA 分段能力，这些由平台 TKL 后端决定。GD32H77X
当前的大帧 DMA 分段限制记录在
[DVP DMA 分段文档](../../../platform/GD32H77X/docs/dvp-dma-segmentation.md)。
