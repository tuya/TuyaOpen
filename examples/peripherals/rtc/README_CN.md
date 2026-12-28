# TAL RTC 示例

示例通过 `tal_rtc_init()` 初始化实时时钟，默认每秒调用一次
`tal_rtc_time_get()` 并打印 UTC 时间。默认只读，保留设备原有时间。

## 配置和编译

在 SDK 根目录初始化环境，进入示例目录后选择支持 RTC 的板级配置。
具体时钟源和外设依赖由平台提供。

```bash
. ./export.sh
cd examples/peripherals/rtc
tos.py config choice -d -l
# 将 BOARD.config 替换为列表中的配置名
tos.py config choice -d -c BOARD.config
tos.py build
```

构建需要 `CONFIG_ENABLE_RTC=y`。如果所选平台提供该选项且默认关闭，
在构建前运行 `tos.py config set ENABLE_RTC=y`。
读取间隔可通过 `tos.py config set EXAMPLE_RTC_READ_INTERVAL_MS=2000`
改为两秒，允许范围为 100 至 60000 毫秒。

## 可选写入测试

**启用后每次启动都会覆盖 RTC 时间。** 以下命令将测试值设为
2026-01-01 00:00:00 UTC。

```bash
tos.py config set EXAMPLE_RTC_WRITE_TEST=y EXAMPLE_RTC_TEST_TIME=1767225600
tos.py build
```

运行新固件后，示例调用 `tal_rtc_time_set()` 写入时间并立即回读。
回读值等于写入值或比写入值多一秒时，日志会显示 `RTC write verified`。
写入失败、读取失败和数值不符会分别打印错误信息。

测试结束后运行 `tos.py config set EXAMPLE_RTC_WRITE_TEST=n`，重新构建并
烧录只读固件。关闭测试不会恢复原来的时间。
