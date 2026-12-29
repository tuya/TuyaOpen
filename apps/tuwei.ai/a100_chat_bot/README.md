# A100 对话示例

适用于 TUWEI T5AI A100（板名 `TUWEI_T5AI_A100`）、360×360 JD9855 QSPI、SC7A20H。使用官方示例产品 ID，实际联网前需按涂鸦平台要求配置有效设备授权及 AI 服务。请勿提交设备密钥。

从 SDK 根目录在 Linux 环境执行，确保子模块和 T5AI 平台与仓库锁定的提交一致。脚本需使用 LF 换行。

```bash
. ./export.sh
tos.py check
cd apps/tuwei.ai/a100_chat_bot
tos.py config choice -c TUWEI_T5AI_A100.config
tos.py build
```

产物位于 `dist/a100_chat_bot_1.0.1/`。

每次开机先运行 TuyaOpen 触屏引导。首次使用按全屏引导选择语言、检查授权、联网。点击顶部的 1、2、3 可切换步骤，上下滑动正文查看教程二维码和按钮。已保存语言时沿用官方逻辑进入对应步骤。授权有效、网络已连接、设备已激活、云已上线且配网流程完成后自动进入主页。此前两颗实体键的长按和短按均无效，摇动也不响应。配网期间按住的按键需全部松开后再按。

进入主页后短暂断网保留主页。解除绑定或重新配网后重新锁定。下表仅适用于已进入主页的设备。

| 输入 | 预期行为 |
| --- | --- |
| GPIO47 短按 | 进入熊猫对话页，联网就绪后聆听 |
| 等待说话满 30 秒 | 自动结束对话，返回黄底小熊主页。录音、上传、思考和播报期间暂停计时，回到等待状态重新计时 |
| GPIO46 短按 | 结束当前对话并返回主页 |
| GPIO46 长按 2 秒 | 关背光，释放后进入深睡，再按电源键唤醒 |
| GPIO47 长按 3 秒 | 已激活时调用官方设备重置，解除绑定后重新配网。未激活时清理网络配置并重启 |
| 主页摇动 | 两个来回后显示眩晕动画并播放原提示音，3 秒后恢复。重复摇动重新计时 |

配网成功后显示 A100 原版黄底小熊看书主页。主页使用 _no_pic_icon_144x87，只有 GPIO47 短按进入熊猫对话。摇动动画使用抱小熊的无眼熊猫底图，由 LVGL 绘制螺旋眼、波浪嘴和星星，无需下载。对话页屏蔽摇动。请在实机上复核传感器阈值、声音、页面和深睡唤醒。

实机验证时，先在主页连续摇动两次，再进入对话并退出，确认回到主页后可以再次触发动画和提示音。

## English

The A100 configuration targets the TUWEI T5AI A100 board with a 360 × 360 JD9855 QSPI
display and an SC7A20H accelerometer. Follow the Linux build commands above.
The configuration uses the example product ID. Provision device credentials
and enable the AI service before testing. Keep credentials out of Git.

Complete the on-screen setup and wait for cloud activation. Release any keys
held during setup before trying the controls.

| Input | Behavior |
| --- | --- |
| Tap GPIO47 | Start a conversation from the home screen. |
| Tap GPIO46 | End the conversation and return home. |
| Hold GPIO46 for 2 seconds | Turn off the backlight and enter deep sleep on release. Press the power key to wake. |
| Hold GPIO47 for 3 seconds | Reset the device and restart pairing. This removes an existing binding. |
| Shake on the home screen | Play a sound and show a three-second animation. Shake again to restart it. |

The device returns home after 30 seconds of waiting for speech. Recording,
uploading, thinking and playback do not count toward this timeout.

Verify setup, button handling,
sleep and wake, conversation timing, display alignment and shake sensitivity
on the device.

## 迁移边界与复测

- 本应用只面向 TUWEI T5AI A100。官方示例仍在 `apps/tuya.ai/your_chat_bot`，两个目标分别构建。不要混刷同名版本固件。
- `src/a100_runtime.c` 通过 `ai_mode_register`、`ai_user_event_notify_register` 和 `tuya_ai_agent_init` 接入模式与云端回调。未调用会注册默认按键的 `ai_chat_init`。退出后按会话状态拦截 TTS 和 ASR/NLG。媒体数据回调没有逐包会话编号，需在弱网下测试快速退出又发起下一轮时是否串音。
- `src/a100_capture.c` 使用 TDL 采集和 TKL VAD，限定 16 kHz 单声道 16 位 PCM。麦克风回调只写单生产者队列，满时丢弃新帧。模式线程保留 320 ms 预录音并按 80 ms 分片发送。请实测首字、长句、网络阻塞、播报中断及静音后的恢复。
- `src/ui/a100_ui.c` 使用原生 Guided WeChat 引导，每 500 ms 读取状态，完成后加载独立 LVGL 屏幕。SDK 没有对外提供引导页边距设置，未移植旧版私有的圆屏边距调整。请在清空配网信息的测试机上核对三个步骤、二维码和边缘按钮。未获授权不要执行解绑。
