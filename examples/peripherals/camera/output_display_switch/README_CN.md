# GD32H779I Desk Buddy 双摄预览切换示例

目标板：`GD32H779I_DESK_BUDDY` / `GD32H77EI_DESK_BUDDY`

功能：

- 不使用 PSRAM，PSRAM 硬件初始化和映射分配器均关闭
- 使用内部 SRAM，按显示条带转换 YUV422，不分配整屏 framebuffer
- 默认打开 `camera`（CN3）
- 每次按下板载 `PA0` 按键，在 `camera` 和 `camera2`（CN4）之间切换
- 切换前先停掉当前摄像头并清屏，再打开另一路，避免共享 DVP 总线上两个 sensor 同时输出

关键文件：

- `src/example_output_display_switch.c`：显示、摄像头切换和按键事件处理
- `config/GD32H779I_DESK_BUDDY.config`：示例配置
- `platform_config/GD32H779I_DESK_BUDDY.config`：只对本工程关闭 `ENABLE_GD32H77X_PSRAM`

构建 779：

```bash
source ../../../../export.sh
tos.py clean -f
tos.py config choice -c GD32H779I_DESK_BUDDY.config
tos.py build
```

构建 77E：

```bash
source ../../../../export.sh
tos.py clean -f
tos.py config choice -c GD32H77EI_DESK_BUDDY.config
tos.py build
```

预期日志：

```text
camera camera opened: 320x240 @ 15 fps
camera switch button ready: button1
camera camera first complete frame: 320x240 ...
switching camera: camera -> camera2
camera camera2 opened: 320x240 @ 15 fps
```

输出固件：

```text
dist/output_display_switch_1.0.0/output_display_switch_QIO_1.0.0.bin
```
