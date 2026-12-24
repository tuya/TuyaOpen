# 独立 TKL 文件系统示例

示例通过公开的 `tkl_fs.h` 接口操作文件，使用 `board_register_hardware()` 初始化硬件。目标平台需支持 `DEV_EXT_FLASH`，测试 SD 卡时还需支持 `DEV_SDCARD`。

## 首次运行

从已初始化 TuyaOpen 环境的仓库根目录执行以下命令。按目标板选择 `config/` 下对应的配置文件。

```sh
cd examples/system/os_fs
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

默认只读测试将外置 Flash 挂载到 `/extflash`，列出根目录并卸载。串口输出 `TKL FS result PASS` 表示测试通过。挂载失败时请检查存储设备和文件系统格式，示例不会自动格式化。

## 可选验证

- 无串口时可观察 `fs_test_result`。0 表示尚未完成初始化，1 表示板级初始化失败，2 表示挂载失败，3 表示测试中，4 表示测试失败，5 表示通过，6 表示跨重启测试已写入并卸载，等待验证。
- 启用 `EXAMPLE_FS_SD` 后，在外置 Flash 保持挂载时再挂载 `/sdcard`。需要插入带平台支持的文件系统的 SD 卡。
- 启用 `EXAMPLE_FS_WRITE` 后，默认采用单次启动模式（`EXAMPLE_FS_ROUND_TRIP`），每个参与测试的盘都会尝试新建 `tkl_fs_test` 目录。如果同名目录已存在，测试立即失败，保留已有内容。测试会写入 16448 字节，追加 3 字节，检查定位、读取、重命名和目录遍历，最后删除本次创建的测试目录。
- 仅在已备份且允许写入的测试盘上启用写测试。以下命令同时启用两个选项。恢复默认配置时重新执行首次运行的两条 tos.py 命令。

```sh
tos.py config set EXAMPLE_FS_WRITE=y EXAMPLE_FS_SD=y
tos.py build
```

## 跨重启验证

仅对已备份的测试盘执行。下例在 `examples/system/os_fs` 中运行，只测试外置 Flash。
以下命令使用平台默认烧录方式。若烧录工具保持 MCU 暂停，烧录后需执行系统复位并恢复运行。

1. 写入阶段创建独立目录，写入数据并同步，追加、定位、回读、重命名后保留
   `/extflash/tkl_fs_test/a/b/done.bin`。卸载成功后应看到 `PREPARED`（6）。
   已有同名目录时会失败，不会覆盖原文件。

```sh
tos.py config set EXAMPLE_FS_WRITE=y EXAMPLE_FS_SD=n EXAMPLE_FS_PREPARE=y
tos.py build
tos.py flash
```

2. 确认状态为 6 后，仅切换 MCU 到验证固件并复位，保留外置 Flash 内容。

```sh
tos.py config set EXAMPLE_FS_VERIFY=y
tos.py build
tos.py flash
```

验证阶段不会新建文件。它会检查旧文件名已消失，核对新文件的长度、末尾标记及全部数据，
然后删除测试文件和空目录，确认目录消失并卸载。成功为 `PASS`（5）。清理后再次运行验证
应当失败。若中途失败，请检查残留目录，避免误删无关文件。

3. 恢复只读示例并重新构建。

```sh
tos.py config set EXAMPLE_FS_WRITE=n
tos.py build
tos.py flash
```

文件删除后可能保留旧数据。跨重启验证不覆盖写入过程中突然掉电的情形。
