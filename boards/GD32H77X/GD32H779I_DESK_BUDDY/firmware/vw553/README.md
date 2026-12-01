# Desk Buddy TY1 / GD32VW553 固件

当前文件：`vw553_desk_buddy_spi_v2.bin`，为 Desk Buddy 提供无线联网能力的
TY1 / GD32VW553 完整固件，包含引导程序和应用。

- 当前构建版本：`v1.0.3g-1fa0376-20261201-spi-tx-fix`
- 构建时间：`2026-12-01 10:28:16`
- 镜像状态：已从 `platform/GD32` 干净提交 `1fa0376` 重建并核对 SHA-256；当前精确文件尚未在新板完成 ROM ISP 烧录。

H779 通过硬件 SPI 上的 AT 接口控制无线模块，实现 Wi-Fi 扫描、连接、AP 配网、
DNS 解析及 TCP/UDP 数据通信；同时提供 BLE 配网支持。
联网业务由 H779 发起，TY1 / GD32VW553 负责无线连接和网络数据收发。

## 镜像与接线

- 类型：含引导程序的完整镜像，烧录基址 `0x08000000`。
- 长度：1,052,308 字节；SHA-256 见同目录 `SHA256SUMS` 和 `manifest.json`。
- 传输：硬件 SPI，Mode 0，256 字节 CS_ONLY v2 帧，CS 低有效，无 READY 引脚。
- 日志：SDK UART2，PA6 TX / PA7 RX，115200 8N1。
- 镜像已开启诊断功能。
- BLE 数据事件 `+BLEDATA` 以 CRLF 结束，不追加命令结束标记 `OK`，避免干扰并行的 `CIPSEND`。

| 信号 | H779 SPI1 | TY1 / VW553 |
| --- | --- | --- |
| SCK | PC3 | PA2 |
| MISO | PC2 | PA5 |
| MOSI | PC1 | PA4 |
| CS | PC0 | PA3 |
| 复位 | PH10 | PU |

H779 采用 DMA/IRQ 后端，配置在
[板级 gd32h77x.config](../../platform_config/gd32h77x.config)。
复位是否共用取决于 R66 实装；当前板级启用 `ENABLE_GD32H77X_AT_SHARED_RESET`，
避免通过 PH10 拉低共用 NRST。

Linux 下可按 CH9114 USB interface 后缀定位通道，但不能把 `/dev/ttyACM*` 写死：

| 用途 | 识别规则 |
| --- | --- |
| H779 控制台 | `/dev/serial/by-id/usb-wch.cn_USB_Quad_Serial_*-if02` |
| VW553 ROM ISP / BOOT / RESET | `/dev/serial/by-id/usb-wch.cn_USB_Quad_Serial_*-if06` |

`if02` / `if06` 表示 CH9114 复合设备内部的串口接口角色，不是板卡永久身份；
by-id 路径中的 USB 序列号在换板、换集线器或换主机后也可能变化。因此必须先枚举
`*-if06` 得到候选，再用 ISP 握手和芯片 ID 确认目标确实是 GD32VW553。只接一台目标板
时，可以要求 glob 结果恰好一条；同时接多台时，还必须按当前 USB 序列号或物理 USB
端口人工指定目标设备，不能自动猜。
2026-11-26 本次烧录时 `if06` 临时枚举为 `/dev/ttyACM4`，该值仅作为现场快照。
本次已通过 `if06` 完成完整镜像烧录、SHA-256 校验和 AT 应用启动确认。

## 构建

从仓库根目录初始化环境后执行：

```bash
cd platform/GD32/gd32_os
VW553_GATEWAY_TRANSPORT=SPI \
VW553_GATEWAY_SPI_CS_ONLY=ON \
VW553_GATEWAY_SPI_DESK_BUDDY_PINS=ON \
VW553_GATEWAY_DIAGNOSTICS=ON \
VW553_GATEWAY_LOG_UART=UART2 \
./cmake_build.sh vw553_at_gateway
```

完整镜像输出为 `scripts/images/image-all.bin`。更新本目录时应同步更新
`manifest.json` 的长度、SHA-256、构建选项和验证结果，以及 `SHA256SUMS`。
`DIAGNOSTICS` 和 `LOG_UART` 必须显式传入，默认值与本镜像不同。

## 烧录

先在本目录执行 `sha256sum -c SHA256SUMS`。通过 TY1/VW553 的 `if06` 下载口烧录，
BOOT 为高时复位进入 ROM ISP，使用完整镜像从 `0x08000000` 写入并校验。
Linux 可使用仓库自带下载接口；以下在仓库根目录运行。by-id 路径只是把“接口角色”
与当前 `ttyACM*` 编号分开，不是永久设备 ID，也不要在文档或脚本中固定某个序列号：

```bash
.venv/bin/python - <<'PY'
import glob
import logging
import sys
from pathlib import Path

sys.path.insert(0, str(Path('platform/GD32/tools').resolve()))
from gd32_isp_flash import flash_firmware

logging.basicConfig(level=logging.INFO)
ports = glob.glob('/dev/serial/by-id/usb-wch.cn_USB_Quad_Serial_*-if06')
if len(ports) != 1:
    raise SystemExit(
        'expected exactly one CH9114 if06 port; select the intended board by '
        'USB serial or physical port, found: %r' % ports)
result = flash_firmware(
    device='GD32VW553',
    port=ports[0],
    baud=1000000,
    start='0x08000000',
    binfile='boards/GD32H77X/GD32H779I_DESK_BUDDY/firmware/vw553/vw553_desk_buddy_spi_v2.bin',
    logger=logging.getLogger('vw553'),
)
print(result)
raise SystemExit(0 if result.get('success') else 1)
PY
```

写入后释放 BOOT，检查应用启动日志。下载器会分别报告校验和启动结果；
应分别确认芯片端哈希校验和应用启动；正常运行时 BOOT 保持低电平。
不要将 `MSDK.bin` 应用单体当作完整镜像写到上述基址。
H779 的 QIO 镜像通过 GD32H77X 平台的 `tos.py flash` 流程烧录。

设备授权写入 H779 KV，在 H779 控制台直接执行 `auth <UUID> <KEY> 0`，
用 `auth-read 0` 核对，执行 `sys_reboot` 后再次确认。授权不写入 553 固件。

## 最新验证状态（2026-12-01）

- 源码提交：`1fa0376c544b986fcaad96827becc3d31562fb55`。
- 当前镜像 SHA-256：`da4734ef3529ae720707ac06309598d4989d2ca5460d6d662c6d4e1f59354a32`。
- 包含 VW553 SPI RX DMA 无效帧重对齐，以及 lwIP TCP TX 单 pbuf 修复。
- 同源码实板镜像 `ef5369fcb4deee8f2624ab6c6bef96713b8e374b222359eaa57dab78c3cf09cd`
  已验证：H77 单核重启后 SPI 重连 435 ms，ASR 返回 224 ms，NLG 984 ms，TTS 1799 ms；
  未再出现 `remaining length != 0` 丢包。
- 新板目前未成功进入 ROM ISP，因此当前精确构建文件没有在新板执行擦除或烧录。

## 历史验证记录（2026-11-27）

- 完整镜像已由 GD32VW55x V1.0.3g 工程重新构建。
- 固件版本：`v1.0.3g-20261127-at-tx-failure`。
- 完整镜像 SHA-256：`97caeaccb62282113c157fafd870d12d845698d1be6ab91c9ad58d217cec8016`。
- 已更新板级镜像、长度、SHA-256 和 manifest；包含 CIPSEND `TX_ERROR` 快速失败与主机侧失效连接回收修复。
- 已通过 CH9114 `if06` 完成实板完整镜像烧录，芯片 ID 为 `374B4D50`。
- 芯片端 SHA-256 校验通过，AT 应用启动已确认。
- 联网、BLE、CIPSEND 并发和长稳回归仍需继续验证，不沿用旧镜像的完整验证结论。

## 历史验证记录（2026-11-20）

- 553 完整镜像写入成功，芯片端 SHA-256 校验通过；H779 沿用已有聊天固件与 KV。
- H779 硬件 SPI/DMA 与模块握手成功，自动连接已保存的 Wi-Fi。
- 涂鸦云 MQTT TLS 连接成功，收到 `MQTT_CONNECTED` 及三个 SUBACK。
- 设备元数据 HTTPS 请求完成；AI 服务 TLS、会话建立和串口文本往返成功。
- 本轮助手采集期间未出现 `payload result mismatch` 或 AT 通道 poisoned。
- 用户随后实测确认：本次蓝牙配网没有报错。该次手机复测未由助手采集串口日志。
- 主机回归使用 553 的实际 BLE 输出函数、响应宏与 H779 实际解析器，覆盖二进制
  负载 0/52/129/512 字节、任意字节分片、提示符前后交错，ASan/UBSan 检查通过。
- 尚未完成长期稳定性和反复配网压力验收；AI 回复结束时另有一条空文本日志，
  与本次 AT 响应边界修复分开记录。

本机记录位于 `.cache/gino-validation/desk-ble-urc-fix-20261120/`。
本目录不保存设备 KEY 或运行时 KV 备份。
