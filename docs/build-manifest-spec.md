# TuyaOS / TuyaOpen 构建产物目录与 `build-manifest.json` 规范（v1）

- **日期**：2026-12-23
- **适用范围**：TuyaOS（`vendor/<PLATFORM>/`）与 TuyaOpen（`platform/<PLATFORM>/`）全芯片平台
- **消费方**：TuyaOS IDE / TuyaOpen IDE、`tyutool` 烧录工具、`tos.py` / `tuyaopen-cli`、CI 质量门禁、AI Agent
- **状态**：规范草案（供 TuyaOS / TuyaOpen 平台侧评审与接入）

---

## 1. 背景与设计原则

当前各芯片平台在编译打包后，除顶层交付固件（`QIO` / `UA` / `UG`）外，`.elf`、`.map`、分区表、内存统计及烧录分片等产物分散在不同深度的私有目录中、命名与格式各不相同，导致 IDE、烧录工具（`tyutool`）、CLI 等下游工具无法可靠获取真实的 Flash 分区、内存占用与调试符号。

本规范建立一套 **TuyaOS 与 TuyaOpen 共用的统一产物契约**：

1. **单一事实源**：所有工具统一读取 `artifacts/build-manifest.json`，不再猜测平台内部目录或硬编码兜底容量/内存。
2. **契约在框架，生产归平台**：框架/工具链仅规定目录位置、文件命名与 JSON Schema；具体芯片的分区解析、内存采集与文件归档由最了解该芯片的**各平台仓**各自实现。
3. **平滑渐进、缺省即不显示**：未接入本规范的平台无需任何改动；当 `artifacts/build-manifest.json` 不存在或其中某个可选字段缺失时，消费方直接隐藏/跳过对应展示或走原有兼容路径，**绝不报错、绝不造假数据**。
4. **两条产品线唯一差异仅为产物根目录**：TuyaOS 与 TuyaOpen 除应用输出根目录 `<OUTPUT_ROOT>` 不同外，其下的子目录结构、命名规则、`build-manifest.json` 格式及字段语义 **100% 保持一致**。

---

## 2. 产物根目录对照（TuyaOS vs TuyaOpen）

| 产品线 | 产物根目录 `<OUTPUT_ROOT>` | 清单文件固定路径 |
|---|---|---|
| **TuyaOS** | `<sdk>/apps/<app>/output/<ver>/`<br>（IDE 工程内即 `software/TuyaOS/apps/<app>/output/<ver>/`；CI 模式下为 `$CI_PACKAGE_PATH`） | `<OUTPUT_ROOT>/artifacts/build-manifest.json` |
| **TuyaOpen** | `<app>/dist/<app>_<ver>/`<br>（构建期由平台写入 `$BIN_OUTPUT_DIR` 即 `.build/bin/`，再由 `cli_build.py` 归档至 `dist/<app>_<ver>/`） | `<OUTPUT_ROOT>/artifacts/build-manifest.json` |

---

## 3. 标准目录布局与文件约定

顶层 `<OUTPUT_ROOT>/` 保持简洁，**仅放最终交付固件**（`QIO` / `UA` / `UG`），100% 兼容既有产线、脚本与用户习惯；所有给工具链消费的清单、调试符号、烧录分片与分析文件统一收拢到新增子目录 **`artifacts/`** 中：

### 3.1 单核 MCU 平台（如 T2 / T3 / ESP32 / GD32 / SIWX917 / JIELI / RTL8720CF）

```text
<OUTPUT_ROOT>/
├── <app>_QIO_<ver>.bin              # [顶层] 整片烧录固件（保持既有命名）
├── <app>_UA_<ver>.bin               # [顶层] 用户应用区固件（有则产出）
├── <app>_UG_<ver>.bin               # [顶层] OTA 升级包（有则产出）
└── artifacts/                       # [新增标准目录]
    ├── build-manifest.json          # [必要*] 单一事实源（平台接入本规范后必须产出）
    ├── <app>_<ver>.elf              # [可选] 规范命名的 ELF 符号文件
    ├── <app>_<ver>.map              # [可选] 规范命名的链接器 MAP 文件
    ├── bootloader.bin               # [可选] 分片烧录镜像（由 flashPlan 索引，如 ESP32）
    ├── partition-table.bin          # [可选] 分区表镜像（如 ESP32）
    └── ...                          # [可选] 平台保留的其他原始辅助文件
```

### 3.2 多核 SMP 平台（如 T5 / T5AI / T9，含 CP + AP 双核）

```text
<OUTPUT_ROOT>/
├── <app>_QIO_<ver>.bin
├── <app>_UA_<ver>.bin
├── <app>_UG_<ver>.bin
└── artifacts/
    ├── build-manifest.json          # [必要*] 显式区分 cp / ap 的符号、分区与内存
    ├── <app>_cp_<ver>.elf           # [可选] CP 核 ELF（不再深埋在 debug/<chip>/app.elf）
    ├── <app>_cp_<ver>.map           # [可选] CP 核 MAP
    ├── <app>_ap_<ver>.elf           # [可选] AP 核 ELF（不再深埋在 debug/<chip>_ap/app.elf）
    ├── <app>_ap_<ver>.map           # [可选] AP 核 MAP
    └── ...                          # [可选] auto_partitions.csv / ram_regions.csv / size_map 等
```

### 3.3 Linux 平台

```text
<OUTPUT_ROOT>/
├── <app>_QIO_<ver>.bin              # 保持兼容（如有）
└── artifacts/
    ├── build-manifest.json          # targetType: "linux"，省略 flash / flashPlan
    └── <app>_<ver>.elf              # 可执行文件 / 符号文件
```

### 3.4 目录与路径铁律

1. **路径基准**：`build-manifest.json` 中所有 `path` / `elf` / `map` 字段，**统一为相对于 `<OUTPUT_ROOT>` 的 POSIX 相对路径**（一律使用 `/` 分隔，**禁止绝对路径，禁止 `..`**）：
   - 顶层固件：`"T5_OTA_switch_demo_QIO_2.0.11.bin"`
   - 子目录符号：`"artifacts/T5_OTA_switch_demo_cp_2.0.11.elf"`
   - 子目录分片：`"artifacts/bootloader.bin"`
2. **与旧 `debug/` 目录的兼容**：TuyaOS T5 等平台目前已有 `<OUTPUT_ROOT>/debug/`。过渡期可保留 `debug/` 以兼容历史脚本，但**建议不要在 `debug/` 与 `artifacts/` 同时重复拷贝几十 MB 的 `.elf`/`.map`**（后续逐步把工具依赖全部切到 `artifacts/`）。
3. **原子写入**：生成 `build-manifest.json` 时先写 `build-manifest.json.tmp` 再原子替换（`os.replace` / `mv`），防止并发读取到半截文件。

---

## 4. `build-manifest.json` 完整契约（Schema v1）

### 4.1 全局数据类型约定

| 类型 | 规范 |
|---|---|
| 容量 / 大小（`*Bytes`） | **非负整数**，单位一律为 **Byte**（禁止 `"1.5 MB"` 或 `"256K"` 字符串） |
| 地址 / 偏移（`offset` / `origin`） | **非负整数**，单位一律为 **Byte**（便于算术校验 `offset + sizeBytes <= totalBytes`；UI/CLI 展示时再按需格式化为 `0x...`） |
| 哈希（`sha256`） | 64 位小写十六进制字符串 |
| 时间戳（`generatedAt`） | ISO-8601 UTC 格式，如 `"2026-12-23T10:00:00Z"` |
| 向前兼容 | 消费者遇到未识别字段**必须忽略**；仅在发生破坏性变更时递增 `schemaVersion` |

---

### 4.2 顶层字段

| 字段 | 必要/可选 | 类型 | 含义 | 主要消费方 |
|---|---|---|---|---|
| `schemaVersion` | **必要** | `integer` | 契约主版本号，当前固定为 `1` | 全部 |
| `generatedAt` | **必要** | `string` | 清单生成的 ISO-8601 UTC 时间 | 全部 |
| `project` | **必要** | `object` | 本次构建的应用身份与目标平台信息（用于防陈旧校验） | 全部 |
| `artifacts` | **必要** | `array` | 交付固件及核心产物列表（至少包含 1 项） | IDE / CLI / OTA |
| `symbols` | 可选 | `array` | 调试与符号文件索引（`.elf` / `.map`），支持单核与多核 | IDE / 调试器 / 崩溃栈解析 |
| `flashPlan` | 可选 | `object` | 烧录方案（整片或分片烧录镜像及偏移地址） | `tyutool` / `tos.py flash` |
| `flash` | 可选 | `object` | 物理 Flash 总容量、分区表布局与各分区已用字节 | IDE / CLI / CI |
| `memory` | 可选 | `object` | 运行时内存（SRAM / IRAM / DRAM / TCM / PSRAM）占用 | IDE / CLI / CI |
| `modules` | 可选 | `object` | 按库/组件维度的体积分解（建议 Top 20） | IDE / AI Agent / CI |
| `warnings` | 可选 | `string[]` | 生成清单过程中的非致命告警列表 | 日志 / CLI / IDE |

---

### 4.3 `project`（必要）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `name` | **必要** | `string` | 应用名称（TuyaOS 为 `APP_NAME` / `APP_BIN_NAME`；TuyaOpen 为 `CONFIG_PROJECT_NAME`） |
| `version` | **必要** | `string` | 固件版本（如 `"2.0.11"` / `"1.0.0"`） |
| `platform` | **必要** | `string` | 平台名（如 `"T5"` / `"T5AI"` / `"T2"` / `"T3"` / `"ESP32"` / `"RTL8720CF"` / `"LINUX"`） |
| `chip` | **必要** | `string` | 具体芯片型号（如 `"bk7258"` / `"bk7231n"` / `"esp32c3"` / `"bk7236"`） |
| `targetType` | **必要** | `string` | 目标运行形态，枚举：`"mcu"` \| `"linux"` |
| `productLine` | 可选 | `string` | 产品线标识，枚举：`"tuyaos"` \| `"tuyaopen"` |
| `board` | 可选 | `string` | 开发板型号（如 `"TUYA_T5AI_CORE"`） |
| `framework` | 可选 | `string` | 框架名（如 `"base"` / `"arduino"`） |
| `arch` | 可选 | `string` | 主 CPU 架构（如 `"arm-cortex-m33"` / `"arm-cortex-m4"` / `"riscv32"` / `"xtensa"` / `"x86_64"`） |
| `sdkVersion` | 可选 | `string` | SDK 版本号（如 TuyaOS `"3.12.16"`） |
| `sdkCommit` | 可选 | `string` | SDK 主仓 Git 短 SHA |
| `platformCommit` | 可选 | `string` | 平台/vendor 子仓 Git 短 SHA |

---

### 4.4 `artifacts[]`（必要，至少 1 项）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `role` | **必要** | `string` | 产物角色枚举：`"QIO"`（整片烧录）\| `"UA"`（用户应用区）\| `"UG"`（OTA 升级包）\| `"ELF"`（Linux 可执行）\| `"BINPKG"`（特殊烧录包）\| `"OTHER"` |
| `path` | **必要** | `string` | 相对于 `<OUTPUT_ROOT>` 的 POSIX 路径（如 `"T5_OTA_switch_demo_QIO_2.0.11.bin"`） |
| `sizeBytes` | **必要** | `integer` | 文件实际字节数 |
| `sha256` | 可选 | `string` | 文件 SHA-256（强烈建议为 `QIO` / `UA` / `UG` 提供） |
| `targetPartition` | 可选 | `string` | 关联的 `flash.partitions[].name`（如 `UA` 指向 `"ota_0"` 或 `"app"`；跨多分区或整片镜像时省略） |
| `capacityBytes` | 可选 | `integer` | 该产物计算占比 `%` 时应使用的分母字节数（如 `QIO` 为整片 Flash，`UA` 为应用区有效上限；未知时省略，UI 将只显示大小不显示 `%`） |

---

### 4.5 `symbols[]`（可选）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `core` | **必要** | `string` | 核心标识：单核统一用 `"main"`，多核用 `"cp"` / `"ap"`（与 `flash.partitions[].core`、`memory.regions[].core` 保持一致） |
| `elf` | 可选 | `string` | ELF 文件相对路径（如 `"artifacts/demo_cp_2.0.11.elf"`） |
| `map` | 可选 | `string` | 链接器 MAP 文件相对路径（如 `"artifacts/demo_cp_2.0.11.map"`） |
| `arch` | 可选 | `string` | 该核 CPU 架构（异构多核时可覆盖 `project.arch`） |
| `toolchainPrefix` | 可选 | `string` | 工具链前缀（如 `"arm-none-eabi-"` / `"riscv32-esp-elf-"`），供调试与崩溃栈解析使用 |

> 约束：`symbols[]` 中每一项至少应包含 `elf` 或 `map` 字段之一。

---

### 4.6 `flashPlan`（可选，供 `tyutool` / 烧录命令消费）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `device` | **必要** | `string` | `tyutool` 识别的设备/芯片标识（如 `"T5AI"` / `"T2"` / `"T3"` / `"ESP32C3"`） |
| `defaultMode` | **必要** | `string` | 默认烧录模式名，必须存在于 `modes` 键集合中（常见值：`"qio"`、`"segments"`） |
| `modes` | **必要** | `object` | 烧录模式映射表：`Record<modeName, FlashSegment[]>`，至少含 1 种模式 |
| `defaultBaudrate` | 可选 | `integer` | 推荐烧录波特率（如 `921600` / `2000000`） |
| `flashMode` | 可选 | `string` | Flash 接口模式（如 `"qio"` / `"dio"`） |
| `flashFreq` | 可选 | `string` | Flash 时钟频率（如 `"80m"` / `"40m"`） |

**`FlashSegment` 结构**：

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `path` | **必要** | `string` | 镜像相对路径（如 `"demo_QIO_2.0.11.bin"` 或 `"artifacts/bootloader.bin"`） |
| `offset` | **必要** | `integer` | 烧录起始偏移地址（Byte，如 `0` / `32768` / `65536`） |
| `sizeBytes` | **必要** | `integer` | 镜像实际字节数 |
| `sha256` | 可选 | `string` | 镜像 SHA-256 |
| `name` | 可选 | `string` | 烧录段语义名（如 `"all"` / `"bootloader"` / `"partition_table"` / `"app"`） |

---

### 4.7 `flash`（可选，Flash 分区布局与各区占用）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `totalBytes` | **必要** | `integer` | 物理 Flash 总容量（Byte，如 2 MB 为 `2097152`，8 MB 为 `8388608`） |
| `partitions` | **必要** | `array` | 按 `offset` 升序排列的物理分区表。**约束**：不允许区间重叠（同地址别名须由平台提前去重），且所有分区满足 `offset + sizeBytes <= totalBytes` |
| `source` | 可选 | `string` | 数据来源说明（如 `"auto_partitions.csv+app_memory.txt"` / `"partition-table.bin"` / `"tkl_flash_table"`） |

**`flash.partitions[]` 每项结构**：

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `name` | **必要** | `string` | 分区名称（如 `"primary_cp_app"` / `"ota_0"` / `"kv"`） |
| `offset` | **必要** | `integer` | 物理起始偏移（Byte） |
| `sizeBytes` | **必要** | `integer` | 分区占用的**物理 Flash 空间**（Byte，决定分区条中该区段宽度） |
| `type` | **必要** | `string` | 规范分区类型枚举：`"boot"` \| `"app"` \| `"ota"` \| `"data"` \| `"fs"` \| `"nvs"` \| `"rf"` \| `"reserved"` \| `"other"` |
| `usableBytes` | 可选 | `integer` | 该分区允许写入的**有效载荷上限**（Byte）。如 Beken T5/T9 的 `code` 分区受 `34/32` CRC 校验开销影响，`1088 KB` 物理分区实际可用 `1024 KB`。**省略时默认等于 `sizeBytes`**；告警与占用率统一按 `usedBytes / usableBytes` 计算 |
| `usedBytes` | 可选 | `integer \| null` | 编译期确定的实际已用字节数；OTA/KV/RF 等运行时数据区或无法确认时**省略或填 `null`**（UI 仅画物理容量，不显示占用 `%`） |
| `core` | 可选 | `string` | 归属核心（多核平台如 `"cp"` / `"ap"`） |

---

### 4.8 `memory`（可选，SRAM / IRAM / DRAM / TCM / PSRAM 占用）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `regions` | **必要** | `array` | 内存区域明细列表（支持单核、多核及 IRAM/DRAM/TCM/PSRAM 细分） |
| `summary` | 可选 | `object` | 供顶部摘要条直接展示的聚合值：`{ sram?: { usedBytes, totalBytes }, psram?: { usedBytes, totalBytes } }` |
| `source` | 可选 | `string` | 数据来源说明（如 `"linker_memory_usage"` / `"idf_size"` / `"elf_sections"`） |

**`memory.regions[]` 每项结构**：

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `name` | **必要** | `string` | 区域名称（如 `"CP RAM"` / `"AP RAM"` / `"DRAM"` / `"IRAM"` / `"PSRAM"`） |
| `kind` | **必要** | `string` | 规范内存类型枚举：`"sram"` \| `"dram"` \| `"iram"` \| `"tcm"` \| `"psram"` \| `"other"` |
| `usedBytes` | **必要** | `integer` | 静态已用字节数（链接器 `--print-memory-usage` 或 `.data + .bss`） |
| `totalBytes` | 可选 | `integer \| null` | 该区域总容量（Byte）；未知上限时省略或为 `null`（UI 仅展示已用字节，不画进度条 `%`） |
| `core` | 可选 | `string` | 归属核心（如 `"cp"` / `"ap"` / `"main"`） |
| `origin` | 可选 | `integer` | 区域起始地址（Byte） |

---

### 4.9 `modules`（可选，库/组件体积 Top-N）

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `items` | **必要** | `array` | 按占用降序排列的模块列表（**建议输出 Top 20**，将单份清单体积控制在数 KB 内） |
| `source` | 可选 | `string` | 数据来源（如 `"size_map_total.csv"` / `"idf_size"`） |

**`modules.items[]` 每项结构**：

| 字段 | 必要/可选 | 类型 | 含义 |
|---|---|---|---|
| `name` | **必要** | `string` | 库或组件名（如 `"libsvc_ai.a"` / `"libdriver.a"`） |
| `flashBytes` | **必要** | `integer` | Flash 占用（通常为 `.text + .rodata + .data`） |
| `ramBytes` | **必要** | `integer` | RAM 占用（通常为 `.data + .bss`） |
| `core` | 可选 | `string` | 归属核心（多核平台填写） |
| `textBytes` / `rodataBytes` / `dataBytes` / `bssBytes` | 可选 | `integer` | 细分 ELF 段字节数 |

---

## 5. 完整 JSON 示例

### 示例 A：TuyaOS T5（BK7258 双核 SMP，8 MB Flash + 640 KB SRAM + 16 MB PSRAM）

存放路径：`apps/T5_OTA_switch_demo/output/2.0.11/artifacts/build-manifest.json`

```json
{
  "schemaVersion": 1,
  "generatedAt": "2026-12-23T10:00:00Z",
  "project": {
    "name": "T5_OTA_switch_demo",
    "version": "2.0.11",
    "platform": "T5",
    "chip": "bk7258",
    "targetType": "mcu",
    "productLine": "tuyaos",
    "arch": "arm-cortex-m33"
  },
  "artifacts": [
    {
      "role": "QIO",
      "path": "T5_OTA_switch_demo_QIO_2.0.11.bin",
      "sizeBytes": 5152768,
      "sha256": "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
      "capacityBytes": 8388608
    },
    {
      "role": "UA",
      "path": "T5_OTA_switch_demo_UA_2.0.11.bin",
      "sizeBytes": 1792628,
      "sha256": "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
      "capacityBytes": 4718592
    },
    {
      "role": "UG",
      "path": "T5_OTA_switch_demo_UG_2.0.11.bin",
      "sizeBytes": 1204512,
      "sha256": "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
      "targetPartition": "ota",
      "capacityBytes": 3010560
    }
  ],
  "symbols": [
    {
      "core": "cp",
      "arch": "arm-cortex-m33",
      "elf": "artifacts/T5_OTA_switch_demo_cp_2.0.11.elf",
      "map": "artifacts/T5_OTA_switch_demo_cp_2.0.11.map",
      "toolchainPrefix": "arm-none-eabi-"
    },
    {
      "core": "ap",
      "arch": "arm-cortex-m33",
      "elf": "artifacts/T5_OTA_switch_demo_ap_2.0.11.elf",
      "map": "artifacts/T5_OTA_switch_demo_ap_2.0.11.map",
      "toolchainPrefix": "arm-none-eabi-"
    }
  ],
  "flashPlan": {
    "device": "T5",
    "defaultMode": "qio",
    "defaultBaudrate": 2000000,
    "modes": {
      "qio": [
        {
          "name": "all",
          "path": "T5_OTA_switch_demo_QIO_2.0.11.bin",
          "offset": 0,
          "sizeBytes": 5152768
        }
      ]
    }
  },
  "flash": {
    "totalBytes": 8388608,
    "source": "auto_partitions.csv+app_memory.txt",
    "partitions": [
      { "name": "primary_bootloader", "offset": 0,       "sizeBytes": 69632,   "usableBytes": 65536,   "usedBytes": null,   "type": "boot" },
      { "name": "primary_tuyaboot",   "offset": 69632,   "sizeBytes": 69632,   "usableBytes": 65536,   "usedBytes": null,   "type": "boot" },
      { "name": "primary_cp_app",     "offset": 139264,  "sizeBytes": 1114112, "usableBytes": 1048576, "usedBytes": 965236, "type": "app", "core": "cp" },
      { "name": "primary_ap_app",     "offset": 1253376, "sizeBytes": 3899392, "usableBytes": 3670016, "usedBytes": 856064, "type": "app", "core": "ap" },
      { "name": "ota",                "offset": 5152768, "sizeBytes": 3010560, "type": "ota" },
      { "name": "ota_mgr",            "offset": 8163328, "sizeBytes": 8192,    "type": "data" },
      { "name": "usr_config",         "offset": 8171520, "sizeBytes": 8192,    "type": "data" },
      { "name": "tuya_data",          "offset": 8179712, "sizeBytes": 200704,  "type": "nvs" },
      { "name": "sys_rf",             "offset": 8380416, "sizeBytes": 4096,    "type": "rf" },
      { "name": "sys_net",            "offset": 8384512, "sizeBytes": 4096,    "type": "rf" }
    ]
  },
  "memory": {
    "source": "linker_memory_usage",
    "summary": {
      "sram":  { "usedBytes": 195400, "totalBytes": 587520 },
      "psram": { "usedBytes": 0,      "totalBytes": 16777216 }
    },
    "regions": [
      { "name": "CP RAM",      "kind": "sram",  "core": "cp", "usedBytes": 123772, "totalBytes": 245504 },
      { "name": "CP IRAM",     "kind": "iram",  "core": "cp", "usedBytes": 4872,   "totalBytes": 245504 },
      { "name": "CP ITCM",     "kind": "tcm",   "core": "cp", "usedBytes": 16040,  "totalBytes": 16352 },
      { "name": "CP DTCM",     "kind": "tcm",   "core": "cp", "usedBytes": 13792,  "totalBytes": 16352 },
      { "name": "AP RAM",      "kind": "sram",  "core": "ap", "usedBytes": 65084,  "totalBytes": 342016 },
      { "name": "AP SPINLOCK", "kind": "sram",  "core": "ap", "usedBytes": 46112,  "totalBytes": 65536 },
      { "name": "PSRAM",       "kind": "psram",               "usedBytes": 0,      "totalBytes": 16777216 }
    ]
  },
  "modules": {
    "source": "size_map_total.csv",
    "items": [
      { "name": "libdriver.a",        "core": "ap", "flashBytes": 85415, "ramBytes": 6920, "textBytes": 84795, "dataBytes": 620, "bssBytes": 6300 },
      { "name": "liblwip_intf_v2_1.a","core": "ap", "flashBytes": 82239, "ramBytes": 4971, "textBytes": 81751, "dataBytes": 488, "bssBytes": 4483 }
    ]
  }
}
```

### 示例 B：单核平台（最小精简形态，如 T2-U 2 MB Flash）

未采集 `modules` 或无 PSRAM 时直接省略对应字段即可：

```json
{
  "schemaVersion": 1,
  "generatedAt": "2026-12-23T10:00:00Z",
  "project": {
    "name": "tuyaos_demo_quickstart",
    "version": "1.0.0",
    "platform": "T2",
    "chip": "bk7231n",
    "targetType": "mcu",
    "productLine": "tuyaos",
    "arch": "arm968e-s"
  },
  "artifacts": [
    { "role": "QIO", "path": "tuyaos_demo_quickstart_QIO_1.0.0.bin", "sizeBytes": 2097152, "capacityBytes": 2097152 },
    { "role": "UA",  "path": "tuyaos_demo_quickstart_UA_1.0.0.bin",  "sizeBytes": 1245184, "targetPartition": "app", "capacityBytes": 1945600 },
    { "role": "UG",  "path": "tuyaos_demo_quickstart_UG_1.0.0.bin",  "sizeBytes": 684032 }
  ],
  "symbols": [
    { "core": "main", "elf": "artifacts/tuyaos_demo_quickstart_1.0.0.elf", "map": "artifacts/tuyaos_demo_quickstart_1.0.0.map" }
  ],
  "flashPlan": {
    "device": "T2",
    "defaultMode": "qio",
    "modes": {
      "qio": [
        { "name": "all", "path": "tuyaos_demo_quickstart_QIO_1.0.0.bin", "offset": 0, "sizeBytes": 2097152 }
      ]
    }
  },
  "flash": {
    "totalBytes": 2097152,
    "source": "build_flash_table",
    "partitions": [
      { "name": "boot",     "offset": 0,       "sizeBytes": 32768,   "type": "boot" },
      { "name": "app",      "offset": 32768,   "sizeBytes": 1945600, "usedBytes": 1245184, "type": "app", "core": "main" },
      { "name": "ota",      "offset": 1978368, "sizeBytes": 8192,    "type": "ota" },
      { "name": "uf",       "offset": 1986560, "sizeBytes": 61440,   "type": "fs" },
      { "name": "kv_key",   "offset": 2048000, "sizeBytes": 4096,    "type": "nvs" },
      { "name": "kv_data",  "offset": 2052096, "sizeBytes": 36864,   "type": "nvs" },
      { "name": "reserved", "offset": 2088960, "sizeBytes": 8192,    "type": "reserved" }
    ]
  },
  "memory": {
    "source": "elf_sections",
    "summary": {
      "sram": { "usedBytes": 118400, "totalBytes": 262144 }
    },
    "regions": [
      { "name": "SRAM", "kind": "sram", "core": "main", "usedBytes": 118400, "totalBytes": 262144 }
    ]
  }
}
```

---

## 6. 平台侧接入指南（以 T5 / T5AI 为例）

**接入位置建议（保持与二进制打包解耦）**：
- **TuyaOpen 平台**：放到平台外层适配脚本 `platform/<PLATFORM>/build_example.py` 中（在 `make` / 打包完成之后调用独立脚本 `platform/<PLATFORM>/tools/build_manifest.py`），直接消费 `build_param.json`，**不污染上游 `<chip>_os/` 目录**。
- **TuyaOS 平台**：放到 `vendor/<PLATFORM>/.../build.sh` 中 `make` 成功之后（紧挨着现有的 `tuya_analyze_elf_memory.py` 内存分析步骤独立调用），与只负责二进制打包的 `tuya_package.py` 解耦。

接入步骤只需 4 步：

1. **定位输出目录**：TuyaOS 为 `apps/<app>/output/<ver>/`（CI 时为 `$CI_PACKAGE_PATH`），TuyaOpen 为 `$BIN_OUTPUT_DIR`，在其中创建 `artifacts/` 子目录。
2. **归档规范符号文件**：将 CP / AP 的 `app.elf`、`app.map` 按 `<app>_cp_<ver>.{elf,map}`、`<app>_ap_<ver>.{elf,map}` 放入 `artifacts/`（单核平台为 `<app>_<ver>.{elf,map}`）。若 `debug/` 下已拷贝过一份，直接 `move` 到 `artifacts/` 即可，避免 ~48 MB 重复占用。
3. **提取并写出 `artifacts/build-manifest.json`**（采用 `build-manifest.json.tmp` → `os.replace` 原子写入）：
   - Flash 分区：解析 `auto_partitions.csv` 计算累积 `offset`、`sizeBytes` 及 `code` 分区 `34/32` 对应的 `usableBytes`；
   - CP / AP 已用 Flash 与 RAM：解析 `app_memory.txt` + `app.map` `Memory Configuration` + `ram_regions.csv`（注意 BK7258 上 `RAM` 已包含 `.iram`、`SWAP` 双核共享，汇总 `summary.sram` 时勿重复计入）；
   - 模块 Top 20：读取 `size_map_total.csv` 按 `flash` 降序取前 20 条（剔除本机工具链绝对路径前缀）。
4. **容错底线**：清单生成逻辑用 `try/except` 保护；异常时仅打印 warning，**绝不使编译/构建脚本返回非零退出码**。

### 分级接入建议（降低平台改造成本）

| 级别 | 产出内容 | 下游立即解锁的能力 |
|---|---|---|
| **Level 1（MVP）** | `project` + `artifacts` + `flash` + `symbols` | IDE 准确展示固件占比、Flash 分区布局与真实已用、调试符号索引 |
| **Level 2（推荐）** | 增加 `memory` + `flashPlan` | IDE 准确展示单/多核 SRAM & PSRAM；`tyutool` 免参数自动烧录 |
| **Level 3（完整）** | 增加 `modules`（Top 20） | IDE / AI Agent 定位固件或内存体积增长源头 |

---

## 7. 消费方降级铁律与接入自检表

### 消费方统一规则（IDE / tyutool / CLI）
1. `<OUTPUT_ROOT>/artifacts/build-manifest.json` **不存在** → 视为平台未接入，不显示分区/内存/符号模块，烧录走原有兼容逻辑。
2. 清单中任意**可选顶层块**（`flash` / `memory` / `symbols` / `flashPlan` / `modules`）缺失或为 `null` → 隐藏对应功能区，不报错、不补假值。
3. 某分区的 `usedBytes` 为 `null` 或省略 → 仅按 `sizeBytes` 渲染分区宽度，不计算也不展示 `%`。
4. 若 `project.name` 或 `project.version` 与当前构建目标不一致 → 判定为陈旧清单（stale），拒绝采信并打印告警。

### 平台接入自检清单（验收 Checklist）
- [ ] 文件位于 `<OUTPUT_ROOT>/artifacts/build-manifest.json`，UTF-8 编码、合法 JSON
- [ ] `schemaVersion === 1`，所有必填字段齐全且类型正确（字节数与地址均为整数）
- [ ] 清单内所有 `path` / `elf` / `map` 均为相对于 `<OUTPUT_ROOT>` 的 POSIX 路径，不含 `..` 和绝对路径，且对应文件真实存在
- [ ] `flash.partitions` 按 `offset` 升序、无重叠、`offset + sizeBytes <= flash.totalBytes`
- [ ] 存在编码/校验开销的分区（如 Beken 34/32 CRC）正确填写了 `usableBytes`
- [ ] 未知的 `usedBytes` / `totalBytes` 保持省略或 `null`，无硬编码假数据
- [ ] 重新构建新版本或切换 App 时，不会把旧版本的 `build-manifest.json` / `.elf` / `.map` 混入新输出目录
- [ ] 清单生成异常不会阻断固件正常编译与产出
