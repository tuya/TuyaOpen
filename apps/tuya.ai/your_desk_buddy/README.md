# Your Desk Buddy

面向 `GD32H77EI_DESK_BUDDY`（主控 `GD32H77EIW`）的桌面陪伴设备应用。应用基于
TuyaOpen AI Chat 组件，使用 360 × 360 Watch UI，提供语音对话、配网、云校时、
OTA、AI 识图、相册、2048、设置、RTC、SC7A20 动作识别和状态栏。

本项目由 `H77EI_Desk_Buddy_Port_20261202.zip` 的适配基线整理而来；原
`your_desk_buddy` 外设自测代码已移除。板端只保留实际使用的 Watch UI，不再引入
桌面模拟器和 `display2` 资源。

## 照片存储

应用挂载一次 `/extflash`，照片保存在 `/extflash/album/`，与动画和图片素材共用一个文件系统。
启动时从该目录恢复相册。默认最多保留 200 张，保存新照片后清理超出上限的旧照片。
照片只写片外 Flash，写入失败时界面提示保存失败。PSRAM 可用于图像处理和显示。
整片重刷资源镜像会覆盖相册，刷写前请备份照片。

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

## 离线工装产测

默认关闭。仅在隔离的工装网络使用。通过应用 Kconfig 配置以下选项。

| 配置 | 默认值 | 用途 |
| --- | --- | --- |
| `ENABLE_DESK_BUDDY_FACTORY_TEST` | n | 启用串口查询、产测入口和 UDP 服务，关闭时不编译产测源文件 |
| `DESK_BUDDY_FACTORY_SSID` | 空 | 工装热点名称，1 至 32 字节 |
| `DESK_BUDDY_FACTORY_PASSWORD` | 空 | 工装热点密码，8 至 63 字节 |

开启产测后，串口 CLI 初始化成功即可使用以下只读命令。无需配置热点或进入 UDP 产测会话。

| 命令 | 输出 |
| --- | --- |
| `factory info` 或 `factory` | 与 UDP 产测相同的固件信息。当前 `flashSize` 为 `0`，表示容量未知。 |
| `factory mac` | Wi-Fi STA 的 MAC 地址，如 `{"mac":"001122aabbcc"}`。读取失败返回 `{"ret":false}`。 |

在应用目录中使用本地环境变量提供参数。先在受控的构建环境中设置 `FIXTURE_SSID` 和 `FIXTURE_PASSWORD`。配置工具会回显参数，命令参数也可能被本机其他进程看到。避免记录命令及输出。

```sh
tos.py config set --no-save ENABLE_DESK_BUDDY_FACTORY_TEST=y \
    "DESK_BUDDY_FACTORY_SSID=${FIXTURE_SSID:?}" \
    "DESK_BUDDY_FACTORY_PASSWORD=${FIXTURE_PASSWORD:?}" >/dev/null 2>&1 && tos.py build
```

`--no-save` 保持 `app_default.config` 不变。生成的配置、头文件及产测固件包含工装凭据，须限制访问。产测配置生效期间避免使用菜单保存或导出配置。产测结束后，在同一目录恢复默认值，重新构建普通固件。

```sh
tos.py config set --no-save -u DESK_BUDDY_FACTORY_SSID -u DESK_BUDDY_FACTORY_PASSWORD \
    -u ENABLE_DESK_BUDDY_FACTORY_TEST >/dev/null 2>&1 && tos.py build
```

启动时仅在 KV 可用、设备未激活、无配网记录及无产测完成标记时尝试工装连接。缺少有效配置或未发现匹配热点时继续正常启动。工装凭据只来自构建配置。设备通过 UDP 5565 广播发现信息，在 5560 接收指令。首次进入后限定同一来源地址和端口。协议没有独立身份认证。等待工装 60 秒或会话无有效请求 180 秒后退出。收到已进入会话的工装退出指令后写入 `watch_mf_done`，由工装决定何时确认完成。

支持固件信息、MAC、RSSI、LCD 纯色、双灯、旋钮、按键、充电引脚、电压、电量及麦克风检测。默认 MP3 播放配置仅统计录音字节数和峰值，16 kHz 单声道 16 位 PCM 播放配置可回放录音。发现报文不广播设备 UUID，`flashSize` 为 0 表示未查询到容量。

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

新版参考工程与当前应用的差异、板测范围和后续验收条件见[功能迁移清单](docs/MIGRATION_GAP_zh.md)。
