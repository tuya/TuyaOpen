# Your Desk Buddy

面向 `GD32H77EI_DESK_BUDDY`（主控 `GD32H77EIW`）的桌面陪伴设备应用。应用基于
TuyaOpen AI Chat 组件，使用 360 × 360 Watch UI，提供语音对话、配网、云校时、
OTA、AI 识图、相册、2048、设置、RTC、SC7A20 动作识别和状态栏。

本项目由 `H77EI_Desk_Buddy_Port_20261202.zip` 的适配基线整理而来；原
`your_desk_buddy` 外设自测代码已移除。板端只保留实际使用的 Watch UI，不再引入
桌面模拟器和 `display2` 资源。

## 目录

| 路径 | 用途 |
| --- | --- |
| `src/tuya_main.c` | 应用入口、Tuya IoT、网络和云端事件 |
| `src/desk_buddy_chat.c` | Desk Buddy 聊天入口、音频和事件分发 |
| `src/desk_buddy_mode.c` | Desk Buddy 自定义 HOLD 模式状态机 |
| `src/desk_buddy_ui.c` | UI、编码器、电源和业务状态桥接 |
| `src/desk_buddy_camera.c` | OV5640 预览、拍照和 AI 识图 |
| `src/desk_buddy_motion.c` | SC7A20 动作识别 |
| `src/ui/` | Watch UI 页面、组件、字体和动画资源 |
| `assets/animations/` | 外置资源卷中的 GIF，文件名区分大小写 |
| `assets/images/` | 外置资源卷中的静态图片 |
| `firmware/your_desk_buddy_assets.bin` | 独立交付的 32 MiB LittleFS 镜像 |
| `config/GD32H77EI_DESK_BUDDY.config` | 应用板型配置 |
| `docs/` | H77EI 外设与 Watch UI 导航说明 |

## 编译

从仓库根目录初始化环境后执行：

```bash
. ./export.sh
cd apps/tuya.ai/your_desk_buddy
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

构建摘要中的板型和芯片应为 `GD32H77EI_DESK_BUDDY` 和 `GD32H77EIW`。
产物位于 `dist/your_desk_buddy_<版本>/`。

设备授权通过 CLI 写入，或在本地创建不入库的
`include/tuya_config_secrets.h`。产品 PID 使用 `CONFIG_TUYA_PRODUCT_ID` 配置。

## 外置资源

在本应用目录执行。修改素材后，用平台工具重新打包并校验整个目录。
提交素材时一并更新镜像。只改业务代码时无需重打包。

```sh
python ../../../platform/GD32H77X/gd32h77x_os/tools/firmware/pack_assets.py \
    --input assets --output firmware/your_desk_buddy_assets.bin
```

已预烧相同镜像的板子可以跳过片外烧录。普通 `tos.py flash` 只更新主控固件。
需要更换资源时，先备份外置卷并保持板子 USB 供电，再通过 SWD 执行以下命令。
**该操作会用镜像覆盖整个外置卷，包括设备上独有的文件。**

```sh
tos.py flash --external firmware/your_desk_buddy_assets.bin
```

参数与校验流程见[平台烧录说明](../../../platform/GD32H77X/docs/external-flash.md)。

## 当前整理范围

本次先建立可继续维护的板端应用基线，保留适配包中的功能。后续再按约定继续统一
代码分层、命名、事件流、错误处理和 UI 视觉与交互效果。
