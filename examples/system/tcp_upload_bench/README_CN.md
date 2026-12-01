# TCP Upload Benchmark

独立压测 H779 + VW553 的上行 TCP 通路，不包含 AI、音频、显示或 Tuya 云业务。
同一份固件支持两种验收模式：

1. `upload`：只上传，测纯上行吞吐、发送慢调用和抖动。
2. `full`：主机持续下发音频，同时设备上传，测全双工互相抢占。

构建时通过环境变量提供测试 Wi-Fi：

```bash
TCP_BENCH_WIFI_SSID='your-ssid' \
TCP_BENCH_WIFI_PASSWORD='your-password' \
tos.py build
```

烧录后设备监听 TCP `9000`。主机连接后先发送 20 字节请求头（5 个小端
`u32`）：

```text
request_magic, mode, download_bytes, upload_chunk, upload_gap_ms
```

设备返回 20 字节响应头：

```text
header_magic, upload_bytes, download_bytes, control_bytes, mode
```

随后：

- 设备按 `upload_chunk` 连续上传 1 MiB，再发送一个 29 字节控制帧。
- `full` 模式下，主机用独立线程按 `--down-chunk/--gap-ms` 持续下发。
- 设备日志输出 TX 吞吐、`tal_net_send` 平均/最大耗时、>20/50/100 ms
  慢调用次数、控制帧结果、RX 字节数、校验和及最大接收间隔。

## 纯上行

```bash
cd /home/share/samba/TuyaOpen
python3 examples/system/tcp_upload_bench/tools/fulldup_host.py \
    192.168.2.218 --mode upload
```

模拟 80 ms 一帧、约 32 KiB/s 的 PCM 音频：

```bash
python3 examples/system/tcp_upload_bench/tools/fulldup_host.py \
    192.168.2.218 --mode upload \
    --upload-chunk 2560 --upload-gap-ms 80
```

模拟上行读线程卡顿、但设备仍按 80 ms 节拍产生音频：

```bash
python3 examples/system/tcp_upload_bench/tools/fulldup_host.py \
    192.168.2.218 --mode upload \
    --upload-chunk 2560 --upload-gap-ms 80 --read-stall-ms 300
```

## 全双工

必须使用两个独立线程：一个线程持续读上行，另一个线程按节奏写下行。如果主机先写完整
1 MiB 再开始读，设备的 TCP send buffer 会被对端堵满，看起来像 AT/lwIP 卡死。

```bash
python3 examples/system/tcp_upload_bench/tools/fulldup_host.py \
    192.168.2.218 --mode full
```

默认下行约 8 KiB/s（1024 字节 / 128 ms）。调整节奏：

```bash
# 约 64 KiB/s
python3 examples/system/tcp_upload_bench/tools/fulldup_host.py \
    192.168.2.218 --mode full --down-chunk 1024 --gap-ms 16

# 不限速
python3 examples/system/tcp_upload_bench/tools/fulldup_host.py \
    192.168.2.218 --mode full --gap-ms 0
```

设备侧应看到：

- `BENCH mode=upload-only ... control=ok ... tx_err=0`
- `BENCH mode=full-duplex ... control=ok ... rx_ok=1 ... tx_err=0`
- 不应出现持续的 `TXQ_BUSY`、`SEND BUSY` 或队头不推进。

## VW553 回归

```bash
python3 platform/GD32/gd32_os/MSDK/vw553_at_gateway/tests/test_at_tx_atomic.py
gcc -std=c11 -Wall -Wextra -Werror \
    -I platform/GD32/gd32_os/MSDK/vw553_at_gateway \
    platform/GD32/gd32_os/MSDK/vw553_at_gateway/tests/test_gateway_tx_queue.c \
    platform/GD32/gd32_os/MSDK/vw553_at_gateway/gateway_tx_queue.c \
    -o /tmp/test_gateway_tx_queue
/tmp/test_gateway_tx_queue
```

## 2026-11-29 H77EI 实测基线

硬件路径：

```text
H779 SPI1 CS_ONLY -> VW553 AT Gateway
```

纯上行，2048 字节应用块，无额外 gap：

- 优化前：约 `39.0 KB/s`
- 循环 DMA + 1 tick SPI 帧后等待：约 `57.8 KB/s`
- 1 MiB 校验通过，`mismatches=0`

全速上行同时约 8 KB/s 下行：

- 上行约 `45.4 KB/s`
- 上行校验通过
- 该轮测试末尾出现连接重置，原因是测试固件单连接生命周期与慢速下行时长不匹配，不作为通道稳定性通过结论

测试时不要用 `nc -z HOST 9000` 做探活。该固件接受连接后会阻塞等待 20 字节请求头，空 `nc`
连接会占住单连接服务线程，后续真实测试连接无法处理。

## 2026-11-29 4096 CIPSEND 回归

在 `CIP_MAX_SEND=4096U`、VW553 两帧循环 SPI DMA、H779 `STREAM_TX_CHUNK_SIZE=4096U`
的镜像上，使用绝对 80 ms 音频帧节拍测得：

- 纯上行：约 `31.97 KB/s`，`mismatches=0`
- 纯上行 `call_max=48 ms`，`over50=0`，`over100=0`
- 全双工：上行约 `31.85 KB/s`，下行约 `7.98 KB/s`
- 全双工 `call_max=64 ms`，`over50=19`，`over100=0`
- 全双工 RX 最大间隔：约 `174 ms`
- 无应用 gap 纯上行：约 `67.71 KB/s`，`call_max=49 ms`，`over50=0`

另做 300 ms 主机读停顿 backlog 测试：

- 上行仍通过，约 `31.3 KB/s`，`mismatches=0`
- 设备 `call_max=1006 ms`
- `over50=2`，`over100=2`

这说明设备稳态是 80 ms/2560 字节，但网络读端卡顿后，音频 ring buffer 会
连续补发积压 slice，`tal_net_send` 可能阻塞约 1 秒。后续实时音频路径需要
限制 backlog、快速返回背压或使用独立发送队列，不能简单依赖扩大发送缓冲。

旧版统计曾出现 `call_max=80 ms`、`over50=333`。4096 单次 CIPSEND 和循环 DMA
已把 2560 字节音频帧的稳定节拍做到约 32 KB/s。

注意：此前 80 ms 测试采用“发送耗时后再 sleep 80 ms”，不是音频帧绝对节拍；
本轮已修正为固定 80 ms cadence，不能把旧的 21 KB/s 当作通道上限。

测试时不要用 `nc -z HOST 9000` 做探活。该固件接受连接后会阻塞等待 20 字节请求头，
空 `nc` 连接会占住单连接服务线程，后续真实测试连接无法处理。
## VW553/H779 启动竞态

Desk Buddy 上 VW553 打印 `VW553_AT_READY` 时，WiFi/PHY/BLE 初始化仍可能没有完成。
H779 bench 在首次 `tal_wifi_init` 前等待 3 秒，并对初始化失败做最多 3 次、每次
1.5 秒的有界重试，避免第一个 HELLO/AT probe 丢弃后直接退出。
