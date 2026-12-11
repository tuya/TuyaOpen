# HTTP Throughput Bench

基于 TuyaOpen `http_client_request()` 的 HTTP 上下行压测示例。工程不保存
Wi-Fi 凭据，SSID 和密码只在运行时通过 CLI 传入。

本示例不包含任何板级配置。构建前使用 TuyaOpen 的 `tos.py config choice`
选择目标平台和开发板，然后执行：

```text
tos.py build
```

## 命令

```text
wifi_scan
wifi_join <ssid> <password>
http_bench [rounds] [upload_kb] [download_kb]
```

默认参数：

```text
rounds=5
upload_kb=64
download_kb=64
```

示例：

```text
wifi_join MyAP MyPassword
http_bench 5 64 64
```

## 测试口径

- 上传：`POST httpbin.org/response-headers?X-Bench=1`
- 下载：`GET httpbin.org/bytes/<n>`
- 每个请求通过 TuyaOpen HTTP 客户端重新建立 TCP 连接。
- 输出 KiB/s、Mbps、成功率、累计耗时和剩余堆内存。
- 该结果是 HTTP 应用层端到端有效载荷速率，包含 DNS、TCP 建连、请求和
  响应时间，不等同于 Wi-Fi 空口极限速率。

Wi-Fi 连接和扫描通过 TuyaOpen `netmgr`/`tal_wifi` 通用接口完成，不包含
任何具体模组或开发板的 AT/SPI 控制逻辑。
