# GD32H77EI Desk Buddy

板型 `GD32H77EI_DESK_BUDDY`，主控 `GD32H77EIW`，是
`GD32H779I_DESK_BUDDY` 的主控升级版本。

## 当前状态

- 已按 `H77E_TY1 SCH 20261123 PSRAM.pdf` 和
  `GD32H77E GPIO分配表 20261123.xlsx` 完成板级适配。
- DVP 的 PCLK 改为 PE3，D5 改为 PB6；板级启动时会覆盖平台默认 DVP 路由。
- PSRAM 使用 `APS6408L-3OBM-BA`，已接入八线 OSPI0 / OSPIM Port0、
  DQS、IO0~IO7、PB1 硬件复位和 `APS6408L-3OBM` profile。
- PA15 实物飞线连接 CI3422 PC1 `CI_WAKEUP`，不再按原理图/IO 表中的
  `CI_RST` 使用；板级保持当前 779 Desk Buddy 的 SPK flow 语义。
- `GD32H77EIW` 使用直接启动布局：完整中断向量表位于 `0x08000000`，
  `VTOR` 也指向 `0x08000000`；H779 仍保留原来的 `0x08010000` 应用向量布局。
- `GD32H77EIW` 使用板级 CNVM+ECNVM 覆盖布局，`switch_demo` 已构建通过，
  构建报告中的 `vector_address` 为 `0x08000000`。
- PSRAM mapped 读写和 AT payload 池已实板验证；BLE 配网、Wi-Fi、MQTT/AI TLS、
  语音上下行已通过。
- VW553 必须使用匹配的 CS_ONLY v2 固件。构建时不能只传 transport，应使用
  `firmware/vw553/README.md` 中的完整参数，并保持日志 UART 为 UART2。

## 目录

| 路径 | 用途 |
| --- | --- |
| `Kconfig` | 板型身份、芯片型号和板级能力 |
| `CMakeLists.txt` | 板级组件构建入口 |
| `board_com_api.c/.h` | 板级外设注册 |
| `platform_config/gd32h77x.config` | 引脚、电源、PSRAM 和下载配置 |
| `platform_config/partitions.csv` | CNVM+ECNVM 板级分区覆盖 |
| `docs/PIN_BRINGUP.md` | 新板引脚核对表 |
| `docs/PSRAM_PORTING.md` | APS6408L 八线 PSRAM 适配说明 |
| `docs/psram/bsp_driver-main.zip` | PSRAM 参考驱动包 |

## 烧录与 option bytes

产线默认使用 DFU：

```text
CONFIG_ENABLE_GD32H77X_FLASH_BACKEND_DFU=y
```

DFU/SWD 烧录前会按布局擦除 ECNVM repair source
`0x08700000..0x08720000` 并回读确认全 `0xFF`。H77 ROM 的 DfuSe leave
不能可靠复位 MCU，产线必须提供外部 RESET 或受控断电上电。复位后平台启动
代码负责迁移 `OBREPCTL_MDF=0xFE10FF3A`，再自动 system reset 启动应用。
应用不包含 option-byte 逻辑。

UART ROM ISP 当前不能擦除 ECNVM repair source；需要该步骤时必须使用 DFU
或 SWD。完整规则见
`platform/GD32H77X/docs/cnvm-repair-layout-policy.md`。

## 选择与构建

板级默认配置：

```bash
tos.py config choice -d -c GD32H77EI_DESK_BUDDY.config
```

Desk Buddy 应用配置：

```bash
cd apps/tuya.ai/your_desk_buddy
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

注意：GPIO 和外部器件接线仍以 `PIN_BRINGUP.md` 为准；PSRAM/AT 链路已通过实板验证。
