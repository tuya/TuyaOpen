# Board-as-client TCP Benchmark

该测试让板卡主动连接 Windows 电脑上的 TCP server，模拟正式设备主动连云的过程：

```text
H77 -> VW553 -> Wi-Fi -> Windows TCP server
```

Windows 必须连接与板卡相同的 AP。测试固件会依次执行三组请求：

1. `steady-upload`：1 MiB 上行，2560 字节/80 ms；
2. `max-upload`：1 MiB 上行，4096 字节/无额外 gap；
3. `full-duplex`：1 MiB 上行 + 256 KiB 下行并发。

每帧发送预算为 22 秒，短写和 `EAGAIN` 重试共用剩余时间。超时后该组失败并关闭连接，
不重发已提交的帧。同步 AT 调用返回后才能检查耗时，因此日志可能略超过 22 秒。
握手与最终确认的单次接收超时为 5 秒，双向下行连续 5 秒无数据即失败。
建连重试窗口为 10 秒，已开始的连接调用仍受平台自身超时控制。
这些时间只适用于本示例，不限制整组 1 MiB 的传输时长。

## Windows server

```powershell
Set-ExecutionPolicy -Scope Process Bypass
.\examples\system\tcp_client_bench\tools\tcp_bench_server.ps1 `
  -ListenAddress 192.168.88.247 -Port 9000
```

如 Windows 防火墙拦截，需要放行 TCP 9000：

```powershell
New-NetFirewallRule -DisplayName "TuyaOpen TCP Bench 9000" `
  -Direction Inbound -Protocol TCP -LocalPort 9000 -Action Allow
```

## 构建板端 client 固件

```powershell
$env:TCP_CLIENT_BENCH_SERVER_IP="192.168.88.247"
$env:TCP_CLIENT_BENCH_WIFI_SSID="Pico"
$env:TCP_CLIENT_BENCH_WIFI_PASSWORD="<password>"
cd examples\system\tcp_client_bench
tos.py build
tos.py flash
```

板端日志应依次出现：

```text
CLIENT_BENCH mode=steady-upload ... tx_rate=... rx_ok=1 tx_err=0
CLIENT_BENCH mode=max-upload ... tx_rate=... tx_err=0
CLIENT_BENCH mode=full-duplex ... tx=... rx=... tx_err=0
CLIENT_BENCH_RESULT steady=PASS max=PASS full=PASS
```

Windows 端会输出每组的上行、下行速率和逐字节错误数。
