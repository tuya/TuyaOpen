# H77EI Desk Buddy 适配指南

> 以下步骤仅用于复现早期独立移植包。使用当前仓库时，请按[应用说明](../README.md)构建，跳过旧版检出和补丁导入。

本包对应 `GD32H77EIW`、`GD32H77EI_DESK_BUDDY` 和 `your_desk_buddy 1.0.1`。H77EI 的 Watch UI 使用 `GD32H77EI_DESK_BUDDY` 目录内独立的板级实现。

## 基线与文件

| 项目 | 版本或路径 |
| --- | --- |
| TuyaOpen 主仓 | `zss/desk_buddy` 的 `7c441045fa94ce403dc563d8d4c2780309e879a9` |
| GD32H77X 平台仓 | `f6a1f22be6b5ef983b5b2917e2393820ffd783e4` |
| 主仓补丁 | `patches/01-tuyaopen-h77ei.patch`，含 Watch UI、生成字体与 GIF、板级配置、应用接入、LVGL 和外设组件 |
| 平台补丁 | `patches/02-gd32h77x-platform.patch`，含 QSPI DMA、共享 I²C、DVP、PSRAM 访问、CPU 统计、编译参数和直启镜像 |
| 第三方源码 | `dependencies/opus-1.3.1-upstream.tar.gz`，含构建所需的 Opus v1.3.1 源码和许可证 |
| 参考资料 | `references/`，含 H77E 原理图和 Project36 的 I²C、SC7A20 参考源码 |
| 固件 | `firmware/Watch_RTOS.hex`，适用于本包对应的 H77EI 板 |
| 文件校验 | `SHA256SUMS`，可在解包目录运行 `sha256sum -c SHA256SUMS` |

## 在另一台电脑导入

以下命令适用于 Linux 和 Bash。把 `PORT_PACKAGE`、`TUYAOPEN_REPO` 换成解包目录和已有 TuyaOpen 仓库的绝对路径。Windows 可在 WSL 内按相同步骤构建，烧录时使用主机上的 GD-Link 工具。

### 1. 准备工作目录和平台仓

在现有 TuyaOpen 仓库之外创建工作树来复现基线，便于和目标工程对照。若目标电脑的仓库还没有该提交，先获取对应分支。

```bash
export PORT_PACKAGE=/path/to/H77EI_Desk_Buddy_Port
export TUYAOPEN_REPO=/path/to/TuyaOpen
export PORT_WORKTREE=/path/to/TuyaOpen-h77ei-port

git -C "$TUYAOPEN_REPO" fetch https://github.com/tuya/TuyaOpen.git   refs/heads/zss/desk_buddy
git -C "$TUYAOPEN_REPO" worktree add -b port/h77ei-desk-buddy   "$PORT_WORKTREE" 7c441045fa94ce403dc563d8d4c2780309e879a9

cd "$PORT_WORKTREE"
git submodule update --init
git clone https://github.com/tuya/TuyaOpen-GD32H77x.git platform/GD32H77X
git -C platform/GD32H77X switch --detach f6a1f22be6b5ef983b5b2917e2393820ffd783e4
```

如果 `platform/GD32H77X` 已经是独立 Git 仓，直接核对并切换提交即可。可以通过 `git rev-parse HEAD` 和 `git -C platform/GD32H77X rev-parse HEAD` 核对两个版本。

### 2. 应用补丁，准备 Opus

```bash
git apply --check "$PORT_PACKAGE/patches/01-tuyaopen-h77ei.patch"
git -C platform/GD32H77X apply --check "$PORT_PACKAGE/patches/02-gd32h77x-platform.patch"

git apply "$PORT_PACKAGE/patches/01-tuyaopen-h77ei.patch"
git -C platform/GD32H77X apply "$PORT_PACKAGE/patches/02-gd32h77x-platform.patch"

tar -xzf "$PORT_PACKAGE/dependencies/opus-1.3.1-upstream.tar.gz"   -C src/tuya_ai_service/thirdparty/opus
```

若目标工程版本不同，先在上述工作树编过，再按 `patches/*-files.txt` 的文件清单把改动合到目标分支。共用组件需要以目标工程已有 API 和平台驱动为准，逐项合入板级初始化、显示刷屏、触摸事件、相机帧生命周期、PSRAM 对齐拷贝和启动布局。两份补丁分别在主仓根目录和平台仓根目录应用。

### 3. 构建 H77EI 固件

安装 Git、CMake、Ninja 和 GNU Arm Embedded 工具链。验证环境使用 GCC 10.3.1，`GD32H77X_TOOLCHAIN` 指向包含 `bin/arm-none-eabi-gcc` 的安装根目录。SDK 导出脚本准备 Python 环境，平台准备阶段会解析 pyOCD 和器件包依赖。

```bash
cd "$PORT_WORKTREE"
export GD32H77X_TOOLCHAIN=/path/to/gcc-arm-none-eabi-10.3-2021.10
. ./export.sh
cd apps/tuya.ai/your_desk_buddy
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

验收构建摘要中的板型和芯片应分别为 `GD32H77EI_DESK_BUDDY`、`GD32H77EIW`。编译参数含 `-mno-unaligned-access`。生成文件位于 `dist/your_desk_buddy_1.0.1/`，其中 `Watch_RTOS.hex` 供 GD-Link 烧录。

如需绑定目标产品，在选择板型后通过 `tos.py config set 'CONFIG_TUYA_PRODUCT_ID="实际产品PID"'` 更新产品 ID，再重新编译。设备授权用目标板自己的 UUID 和 AuthKey，可通过 CLI 授权或在目标电脑本地维护 `include/tuya_config_secrets.h`。包内烧录文件按仓库默认授权占位构建。

## 目标工程的主要接入点

| 层级 | 核对内容 |
| --- | --- |
| 应用 | `apps/tuya.ai/your_desk_buddy/src/ui/` 是 Watch UI。应用 CMake 注册页面、字体和 GIF，`desk_buddy_ui.c` 处理编码器、状态栏和页面事件，`desk_buddy_camera.c` 接预览、拍照和识图 |
| H77EI 板级 | `boards/GD32H77X/GD32H77EI_DESK_BUDDY/` 管理板型、Flash 分区、PSRAM 和平台参数，Watch 构建使用 H77EI 目录内的板级实现 |
| 显示与触摸 | ST77916 走 SPI3/QSPI，单线命令、四线像素，360 × 360 RGB565、0°、局部双缓冲。CST816x 走 I²C2，PH4 下降沿唤醒触摸任务 |
| 共享 I²C2 | PH7 / PH8，100 kHz。CST816x `0x15`、SC7A20 `0x19`、PCF8563 `0x51`。SC7A20 使用 PF12 上升沿、10 Hz、±2 g，编码器 PB12 与 PF12 共用 EXTI12，因此编码器采用轮询 |
| 摄像头与识图 | OV5640 默认 CN4。320 × 240 YUV422 采集，两块 248 × 160 RGB565 预览缓冲。快门保存 JPEG，联网后可在相册选择照片发起 AI 识图，相册最多保留 200 张 |
| PSRAM | 8 MiB 八线 DDR、75 MHz，映射窗口 `0x90000000`，分配池从 `0x90400000` 开始。沿用对齐 32 位访问和安全拷贝接口 |
| 联网与音频 | VW553 走 SPI1，CI3422 走 UART3。模块固件和校验文件见 H77EI 板目录下的 `firmware/` |

应用补丁后可查阅 `apps/tuya.ai/your_desk_buddy/docs/H77EI_PERIPHERALS_zh.md` 和 `WATCH_UI_NAVIGATION_zh.md`。若要让外设文档中的原理图链接在目标仓库内也可打开，将包内原理图按原文件名复制到目标仓库的 `platform/document/`。

## 烧录与检查

- GD-Link 通过 SWD 烧录 HEX。直启向量地址为 `0x08000000`，HEX 同时包含 `0x08200000` 的 ECNVM 内容。
- 调试和 CLI 授权走 USART0，经 CH9114F，TX 为 PF4，RX 为 PF5，默认 115200。可查看启动板型、显示初始化、`[CPU]` 和 `[ENCODER]` 日志。
- 上电核对背光、时钟主页、触摸方向、编码器长按和连击。验证 RTC 校时及断网后的时间、SC7A20 动作事件、相机预览、离线拍照、在线识图和相册翻页。
- 本包从两个独立检出的基线应用补丁并构建，镜像布局通过校验。外设表现以目标板实测为准。
