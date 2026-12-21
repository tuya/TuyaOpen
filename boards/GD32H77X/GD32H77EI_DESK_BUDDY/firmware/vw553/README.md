# Desk Buddy TY1 / GD32VW553 固件

当前文件：`vw553_desk_buddy_spi_v2.bin`，为 Desk Buddy 提供无线联网能力的
TY1 / GD32VW553 完整固件，包含引导程序和应用。

- 内嵌版本为 `v1.0.3g-04f35186ae4a8741`，应用构建时间为 `2026-12-15 18:41:18`。
- 本地构建的网络优化版对应 GD32 提交 `534392e` 的发送策略。LP 镜像使用相同的内嵌版本号，请用 `SHA256SUMS` 区分。
- 发送端跟踪写入和 ACK 进度，按重传计时器有限等待，并记录 lwIP 内存压力和 MAC 确认情况。

H779 通过硬件 SPI 上的 AT 接口控制无线模块，实现 Wi-Fi 扫描、连接、AP 配网、
DNS 解析及 TCP/UDP 数据通信；同时提供 BLE 配网支持。
联网业务由 H779 发起，TY1 / GD32VW553 负责无线连接和网络数据收发。

## 镜像与接线

- 类型：含引导程序的完整镜像，烧录基址 `0x08000000`。
- 长度：1,056,668 字节；SHA-256 见同目录 `SHA256SUMS` 和 `manifest.json`。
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

H779 采用 DMA/IRQ 后端，配置在板级 `platform_config/gd32h77x.config`。
`PH10/TY1_WIFI_RST` 连接 VW553 NRST，但**没有引出到 CH9114 BOOT 控制口**；
正常自动下载必须走软件复位。复位是否与 H779 共用取决于 R66 实装，PH10 只能
作为明确授权的紧急恢复手段，正常运行时不要主动拉低。

Linux 下可按 CH9114 USB interface 后缀定位通道，但不能把 `/dev/ttyACM*` 写死：

| 角色 | 识别规则 |
| --- | --- |
| CI3422 音频日志 | 输出 ECHO3、唤醒词或音频任务日志 |
| H779 日志/控制台 | 输出 H779 启动日志或响应 H779 命令 |
| VW553 BOOT 控制 | 没有 UART 数据，只有 RTS/DTR 控制 BOOT0 |
| VW553 ROM ISP / UART0 | 57600 8E1 响应 `0x7F -> 0x79/0x1F` |

`ttyACM*` 和 `ifXX` 都会随设备、Hub 和重新枚举变化，不能写死，也不能把某个
`ifXX` 当成永久身份。每次连接必须枚举 CH9114 的四路接口，再按能力发现 VW553
BOOT 控制口和数据口。2026-11-29 现场快照是 CI3422=`if00`、H779=`if02`、
VW553 BOOT 控制=`if04`、VW553 数据=`if06`，仅作记录。

VW553 自动下载不能依赖从 BOOT 控制口引出的 RESET：正常流程必须在 BOOT0 拉高后，
通过 H779 SPI `AT+RST` 或 VW553 应用 `reboot` 做软件复位，然后在数据口完成 ROM
握手。H779 `PH10/TY1_WIFI_RST` 只能用于明确授权的紧急恢复，不是正常自动流程。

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

先在本目录执行 `sha256sum -c SHA256SUMS`。正常自动更新时，先动态发现只有
RTS/DTR 的 VW553 BOOT 控制口并把 BOOT0 拉高，再通过 H779 SPI `AT+RST` 或
VW553 应用 `reboot` 做软件复位；随后在动态发现的 VW553 UART0 数据口以
`57600 8E1` 完成 ROM 握手。只有收到 `0x79/0x1F` 后才能擦除。
Linux 可使用仓库自带下载接口。下面是手工/紧急恢复示例；执行前需要外部保持
BOOT0 高电平并产生一次硬件复位。脚本会枚举全部 CH9114 接口，以
`57600 8E1 / 0x7F` 动态识别 ROM ISP 数据口，不固定 `ifXX` 或 `ttyACM*`：

```bash
.venv/bin/python - <<'PY'
import glob
import logging
import sys
from pathlib import Path

import serial

sys.path.insert(0, str(Path('platform/GD32/tools').resolve()))
from gd32_isp_flash import flash_firmware

logging.basicConfig(level=logging.INFO)
ports = glob.glob('/dev/serial/by-id/usb-wch.cn_USB_Quad_Serial_*-if*')

def is_rom_isp(port):
    link = None
    try:
        link = serial.Serial(port=None, baudrate=57600, bytesize=8,
                             parity=serial.PARITY_EVEN, stopbits=1,
                             timeout=0.05, dsrdtr=False, rtscts=False)
        link.dtr = False
        link.rts = False
        link.port = port
        link.open()
        for _ in range(8):
            link.write(b'\x7f')
            link.flush()
            reply = link.read(1)
            if reply and reply[0] in (0x79, 0x1f):
                return True
    except serial.SerialException:
        return False
    finally:
        if link is not None:
            link.close()
    return False

isp_ports = [port for port in ports if is_rom_isp(port)]
if len(isp_ports) != 1:
    raise SystemExit(f'expected one ROM ISP data port, found: {isp_ports!r}')
result = flash_firmware(
    device='GD32VW553',
    port=isp_ports[0],
    baud=1000000,
    start='0x08000000',
    binfile='boards/GD32H77X/GD32H77EI_DESK_BUDDY/firmware/vw553/vw553_desk_buddy_spi_v2.bin',
    logger=logging.getLogger('vw553'),
)
print(result)
raise SystemExit(0 if result.get('success') else 1)
PY
```

下载器会分别报告校验和启动结果；应确认芯片端哈希校验和应用启动。
正常运行时 BOOT0 保持低电平。
不要将 `MSDK.bin` 应用单体当作完整镜像写到上述基址。
H779 的 QIO 镜像通过 GD32H77X 平台的 `tos.py flash` 流程烧录。

设备授权写入 H779 KV，在 H779 控制台直接执行 `auth <UUID> <KEY> 0`，
用 `auth-read 0` 核对，执行 `sys_reboot` 后再次确认。授权不写入 553 固件。

## 历史验证记录（2026-12-01）

- 源码提交：`1fa0376c544b986fcaad96827becc3d31562fb55`。
- 当时镜像 SHA-256：`da4734ef3529ae720707ac06309598d4989d2ca5460d6d662c6d4e1f59354a32`。
- 包含 VW553 SPI RX DMA 无效帧重对齐，以及 lwIP TCP TX 单 pbuf 修复。
- 同源码实板镜像 `ef5369fcb4deee8f2624ab6c6bef96713b8e374b222359eaa57dab78c3cf09cd`
  已验证：H77 单核重启后 SPI 重连 435 ms，ASR 返回 224 ms，NLG 984 ms，TTS 1799 ms；
  未再出现 `remaining length != 0` 丢包。
- 当时未在新板上验证该构建文件。

## 历史验证记录（2026-11-29）

- 完整镜像已由 GD32VW55x V1.0.3g 工程重新构建。
- 固件版本：`v1.0.3g-04f35186ae4a8741 + tx-pacing-20261129 + max-send-4096`。
- 已更新板级镜像、长度、SHA-256 和 manifest。
- 已通过 ROM ISP 完成完整镜像烧录：芯片 ID `374B4D50`，镜像 1,053,332 字节，
  1 Mbps 下载 16.0 秒，芯片端 SHA-256 校验通过。
- VW553 应用启动日志已确认 `VW553_AT_READY`、WiFi calibration、PHY 和 BLE
  adapter complete。
- H779 与 VW553 SPI AT 协商已恢复，压测进入 listening 阶段。
- 固定 80 ms cadence、2560 字节帧：纯上行 31.97 KB/s，`call_max=48 ms`，
  `over50=0`；全双工上行 31.85 KB/s、下行 7.98 KB/s，`call_max=64 ms`，
  `over50=19`，`over100=0`。
- 无 gap 纯上行约 67.71 KB/s。
- VW553 的 `VW553_AT_READY` 早于 PHY/BLE 完成；H779 bench 首次连接前等待
  3 秒并做有界重试，避免首个 HELLO/AT 探测丢帧后退出。
- 正常自动下载仍需实现“BOOT 控制口 + 软件复位”链路；禁止把 PH10 当成常态方案。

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
