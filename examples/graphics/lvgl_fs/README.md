# LVGL 9 文件系统 GIF 播放示例

示例通过 TKL 文件系统读取外置 Flash 中的 GIF。目标板需要支持 `DEV_EXT_FLASH`、
显示屏、PSRAM 和 LVGL 9 的 GIF 解码功能。示例只读访问文件，挂载失败时不会格式化。

## 准备素材

把本目录下 `assets/animations/` 中的两个示例文件放入外置卷根目录下的 `animations/`。
也可以直接使用已有的同名目录，文件名和大小无需与示例一致。
可先用 [os_fs](../../system/os_fs/README.md) 验证挂载和目录访问。

若使用 GD32H77X，可参考[平台烧录说明](../../../platform/GD32H77X/docs/external-flash.md)。
打包时输入目录选本示例的 `assets/`，以保留 `animations/` 这一层。
**烧录整卷镜像会覆盖原有数据。已有可用素材时跳过此步骤。**

## 构建与运行

在已初始化的 TuyaOpen 环境中，从仓库根目录执行。以下命令以随附的板型配置为例。

```sh
cd examples/graphics/lvgl_fs
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
tos.py flash
```

启动时挂载 `/extflash`，扫描 `/extflash/animations/` 的第一层，按目录返回顺序每 5 秒
切换一次。屏幕居中显示原尺寸动画。只有一份素材时重复播放该文件。

- 扩展名 `.gif` 不区分大小写。当前解码器要求 GIF89a 和全局调色板。
- 最多接收 32 个通过文件头检查的文件。含 `F:/extflash/animations/` 的完整路径最多 159 字节。
- 所有动画共享一块按最大需求分配的 ARGB8888 画布，每行按 32 字节对齐。
  单个画布上限为 1 MiB，行跨度必须能用 16 位表示。解码和 RGB565 局部刷新还需要额外内存。
- 跳过无效文件头、零尺寸、超限文件和子目录。解码失败的文件在本次运行中跳过。
  无可播放文件时停止并记录错误。更换素材后重启以重新扫描。
- `lv_port_tkl_stream_register` 注册只读盘符 F。首个超过 16 KiB 的文件可用两个 16 KiB
  缓存块预读，其余文件或缓存分配失败时使用同步读取。播放期间请勿修改文件。

## 统计与主机检查

每段结束时日志打印文件路径、平均解码帧率、帧数、播放时长、预读等待时长、剩余堆和
PSRAM 字节数及错误数。帧率按完整播放窗口计算，非循环动画结束后的停留时间也计入。
预读等待时间不包含同步读取。时钟使用 LVGL 毫秒计数，短于时钟分辨率的操作可能记为零。

在本示例目录运行以下命令，需要 POSIX shell 和 C 编译器。

```sh
sh tests/check_catalog.sh
sh tests/check_frames.sh assets/animations/*.gif
```

目录测试覆盖缺失目录、文件过滤、大小写、尺寸、路径长度和数量限制。
逐帧测试分别开启和关闭 LZW 缓存，对比 RGB565 局部刷新和完整合成结果，并检查截断文件。
主机逐帧测试的画布上限为 256×200。
