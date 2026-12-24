# LVGL 9 外置 Flash GIF 示例

目标板为 GD32H77EI_DESK_BUDDY。使用 20261223 清边版资源转换出的 LittleFS 镜像。
先用 [os_fs 示例](../../system/os_fs/README.md) 确认挂载。播放示例只读外置 Flash，挂载失败时不格式化。

在 SDK 环境中进入本目录，选择板型并构建示例。

```sh
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

若外置 Flash 已有匹配的资源，跳过打包和片外烧录。否则先备份设备上的数据，
按[平台烧录说明](../../../platform/GD32H77X/docs/external-flash.md)准备工具。
以下命令假定本地已有 Desk Buddy 的 `assets/animations` 和 `assets/images`。
已有匹配的镜像时可跳过打包。**片外烧录会覆盖整个外置卷。**

```sh
app=../../../apps/tuya.ai/your_desk_buddy
python ../../../platform/GD32H77X/gd32h77x_os/tools/firmware/pack_assets.py \
    --input "$app/assets" --output "$app/firmware/your_desk_buddy_assets.bin"
tos.py flash --external "$app/firmware/your_desk_buddy_assets.bin" -p swd
```

最后烧录 MCU 固件。连接多个探针时，可将两条烧录命令中的 `swd` 换成目标探针的完整 ID。

```sh
tos.py flash -p swd
```

## 播放流程

板级初始化后调用 `tkl_fs_mount` 挂载 /extflash，先检查 24 个文件的路径和大小。
这一步不校验文件内容，完整镜像校验由写入工具负责。随后初始化显示并调用
`lv_port_tkl_stream_register` 注册只读盘符 F。LVGL 去掉盘符后把路径交给 TKL。
更换资源版本时，需同步更新示例中 assets 的大小和尺寸。最后一项 null_photo.bin 仅检查文件。

23 个 GIF 复用一个 169344 字节的 PSRAM 画布，行跨度按 32 字节对齐。
所有 GIF 按原尺寸居中显示，保留素材最外圈像素。清边版 224×189 GIF 已在素材中处理最外一圈。
切换时先销毁旧控件、等待读取结束，再按新尺寸创建控件。优先播放 home_0、charging、
home_1、home_2、home_3，每个预热 1 秒，再采集 12 秒。其余 GIF 每个播放 11.5 秒，
两个不循环的开机动画各留 3.5 秒。随后快速轮播四轮，每段 1.2 秒，再从头重复。
充电图标仅为演示，与 USB 状态无关。

## 读取和刷新

首个超过 16 KiB 的只读文件使用两个 16 KiB 缓存块。预读任务栈为 6144 字节。
后台任务只操作 TKL 文件，LVGL 线程管理逻辑位置和缓存标签。小文件、其他同时打开的文件
以及缓存分配失败时走同步读取。播放期间不要修改文件。
若需同步读取对照，改用 `lv_port_tkl_fs_register(&drive, 'F', 32768)`。

启用 GIF 解码缓存后按子块顺序读 LZW 数据。使用外置画布时可在加载文件前通过
`lv_gif_set_partial_refresh` 开启局部刷新，适用于原尺寸显示，透明背景按黑色处理。
RGB565 输出与前帧比较，按四条水平区域合并变化范围。通过上一帧的处置方式处理背景恢复。
其他 GIF 控件默认维持整帧刷新。

## 主机测试与 SWD 采样

在本目录执行。主机校验支持宽度不超过 256、高度不超过 200 的 GIF。
分别启用和关闭 LZW 缓存，按变化区域模拟更新，逐像素与完整画面对照并检查截断文件。

```sh
sh tests/check_frames.sh ../../../apps/tuya.ai/your_desk_buddy/assets/animations/*.gif
```

读取统计需要 pyOCD 和 PATH 中的 arm-none-eabi-nm，使用与设备固件一致的源码和 ELF。
烧录后如需复位启动，第一次读取时加 `--reset`，该参数会清空历史。后续采样省略。

```sh
probe='填入完整探针 ID'
../../../.venv/bin/python tests/read_stats.py --probe "$probe" --reset
../../../.venv/bin/python tests/read_stats.py --probe "$probe" > /tmp/lvgl_fs.csv
```

playback.state 为 7 表示播放中，1 到 6 依次表示板级初始化、挂载、显示、盘符注册、
画布和 GIF 错误，8 表示资源清单不符。checked 为通过检查的文件数。history 保留最近
128 个完成窗口。sequence 从 0 起，前 23 行为首轮，接下来 92 行为快速切换。

- fps 按成功解码帧数与窗口时长计算。renders 记录 LVGL 渲染次数，两者都不能直接测出屏幕物理帧率。
- decode_ms 为每帧解码和读取总耗时，含上一帧处置。io_wait_ms 是整个窗口等待预读的时间，
  后台读取与解码可重叠，不能用它代替总线传输时间。reads 是预读请求数。
- convert_ms 包括色彩转换和变化区域计算。flush_ms 合计每帧提交及等待时间。KiB 按刷新区域和 RGB565 估算。
- heap 和 psram 在销毁控件后采样，单位为字节。errors 为累计解码及预读错误。total_frames 包含预热帧。
