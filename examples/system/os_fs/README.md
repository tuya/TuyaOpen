# 独立 TKL 文件系统示例

示例使用公开的 `tkl_fs.h` 接口，独立于 DeskBuddy 应用和 LVGL。当前提供 GD32H77EI_DESK_BUDDY 配置。其他 GD32H77X 板子可在板级 `platform_config/gd32h77x.config` 中[配置 SPI NOR 和平台 LittleFS](../../../platform/GD32H77X/docs/spi-nor.md)。

## 首次运行

从已初始化 TuyaOpen 环境的仓库根目录执行以下命令。

```sh
cd examples/system/os_fs
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

默认使用 `/extflash` 挂载外置 Flash，列出根目录并卸载。串口先检查平台日志中的 `SPI NOR JEDEC`，再检查 `TKL FS result PASS`。如果检测到芯片但挂载失败，先检查介质内容和 LittleFS 几何参数。空白盘、旧 WUI1 资源包和不兼容的镜像都可能导致挂载失败。示例不会自动格式化或覆盖原资源。

## 可选验证

- 启用 `EXAMPLE_FS_GD32_NOR_PROBE` 后，若外置 Flash 挂载失败，独立的 GD32 诊断代码会按 4 KiB 顺序读取整颗 SPI NOR，不执行擦写。通过 SWD 可以观察 `nor_probe` 的 JEDEC ID、容量、已检查字节数、起始 16 字节和最后一个非空块的结束偏移。仅当 `result == 0` 且 `checked == capacity` 且容量非零时才算扫描成功。扫描结束时 `last_used_end == 0` 表示所有字节均为 0xFF。空白区域不能据此认定为可用分区。
- 无串口时可观察 `fs_test_result`。0 表示尚未完成初始化，1 表示板级初始化失败，2 表示挂载失败，3 表示测试中，4 表示测试失败，5 表示通过，6 表示跨重启测试已写入并卸载，等待验证。只读扫描成功不会覆盖挂载失败结果。
- 启用 `EXAMPLE_FS_SD` 后，在外置 Flash 保持挂载时再挂载 `/sdcard`。需要插入带有效 FAT 文件系统的 SD 卡。
- 启用 `EXAMPLE_FS_WRITE` 后，默认采用单次启动模式（`EXAMPLE_FS_ROUND_TRIP`），每个参与测试的盘都会尝试新建 `tkl_fs_test` 目录。如果同名目录已存在，测试立即失败，保留已有内容。测试会写入 16448 字节，追加 3 字节，检查定位、读取、重命名和目录遍历，最后删除本次创建的测试目录。
- 仅在已备份且允许写入的测试盘上启用写测试。以下命令同时启用两个选项。恢复默认配置时重新执行首次运行的两条 tos.py 命令。

```sh
tos.py config set EXAMPLE_FS_WRITE=y EXAMPLE_FS_SD=y
tos.py build
```

## 跨重启验证

仅对已备份的测试盘执行。下例在 `examples/system/os_fs` 中运行，只测试外置 Flash。
设置 `probe` 为探针的 Unique ID。若烧录工具保持 MCU 暂停，烧录后需执行系统复位并恢复运行。

1. 写入阶段创建独立目录，写入数据并同步，追加、定位、回读、重命名后保留
   `/extflash/tkl_fs_test/a/b/done.bin`。卸载成功后应看到 `PREPARED`（6）。
   已有同名目录时会失败，不会覆盖原文件。

```sh
tos.py config set EXAMPLE_FS_WRITE=y EXAMPLE_FS_SD=n EXAMPLE_FS_PREPARE=y
tos.py build
tos.py flash -p "$probe"
```

2. 确认状态为 6 后，仅切换 MCU 到验证固件并复位，保留外置 Flash 内容。

```sh
tos.py config set EXAMPLE_FS_VERIFY=y
tos.py build
tos.py flash -p "$probe"
```

验证阶段不会新建文件。它会检查旧文件名已消失，核对新文件的长度、末尾标记及全部数据，
然后删除测试文件和空目录，确认目录消失并卸载。成功为 `PASS`（5）。清理后再次运行验证
应当失败。若中途失败，请检查残留目录，避免误删无关文件。

3. 恢复只读示例并重新构建。使用 SWD 镜像工具前，板上固件和本地 ELF 都需切回只读版。

```sh
tos.py config set EXAMPLE_FS_WRITE=n
tos.py build
tos.py flash -p "$probe"
```

LittleFS 删除文件后可能保留日志和已释放块的旧内容。若后续要按镜像增量更新，
需要重新备份当前介质并核对镜像基线。系统复位验证不覆盖写入中突然掉电的情形。

## 验证边界

主机模拟测试覆盖挂载失败保护、跨盘操作、并发文件读写、文件描述符和卸载重挂。板上异常掉电、吞吐量及内部 KV 数据隔离需要单独验证。完成独立文件系统验证后，再单独运行 LVGL 文件加载测试。
