# TUWEI A100 AI 电子徽章

[English](README.md)

## 1. 产品简介

TUWEI A100 是一款基于 TuyaOpen 的 AI 电子徽章。跟随触屏引导联网后，你可以和熊猫语音对话，也可以摇一摇徽章，观看熊猫的动态表情。暂时不用时，可让徽章进入低功耗的深度睡眠状态。

| 硬件 | 规格 |
| --- | --- |
| 处理器 | T5AI |
| 显示屏 | 1.8 英寸 IPS，360 × 360，JD9855，QSPI 接口 |
| 触控芯片 | CST816X |
| 加速度传感器 | SC7A20H |
| 无线连接 | Wi-Fi、低功耗蓝牙（BLE） |
| 电池容量 | 750 mAh |
| 板型标识 | `TUWEI_T5AI_A100` |

## 2. 产品使用

### 首次开机与联网

按一下电源键开机。按照屏幕提示选择语言、检查授权并连接 Wi-Fi。轻触屏幕顶部的 **1、2、3** 可切换步骤，上下滑动可查看二维码和按钮。

看到黄底小熊看书的主页后，就可以使用按键和摇一摇了。如果引导期间按住了按键，请先松开所有按键，再重新按下。

### 和熊猫聊天

在主页短按唤醒键，看到熊猫正在聆听时直接说话。熊猫回答后，等它再次聆听，再说下一句话。

短按电源键可打断回答并返回主页。熊猫等待你说话时，如果连续 30 秒没有开口，徽章会自动返回主页。

### 摇一摇

在主页握稳徽章，来回摇动两次。听到提示音后，熊猫会露出眩晕表情。动画持续 3 秒，再摇一次会重新计时。对话时请先短按电源键返回主页。

### 关机与唤醒

长按电源键 2 秒，屏幕熄灭后松手，徽章进入深度睡眠。再按一下电源键即可唤醒。

### 重新配网

> **注意**　重新配网会解除原有绑定。

仅在需要重新配网时，长按唤醒键 3 秒，再按屏幕提示操作。

## 3. 在 Linux 上编译与烧录

按[快速开始](https://tuyaopen.ai/zh/docs/quick-start/enviroment-setup)安装 Linux 环境依赖。请选择包含 `apps/tuwei.ai/a100_chat_bot` 的 TuyaOpen 版本。

```bash
git clone https://github.com/tuya/TuyaOpen.git
cd TuyaOpen
. ./export.sh
tos.py check
cd apps/tuwei.ai/a100_chat_bot
tos.py config choice -c TUWEI_T5AI_A100.config
tos.py build
```

固件位于 `dist/a100_chat_bot_1.0.1/`。将徽章连接到电脑，把 `/dev/ttyUSB0` 替换为实际串口，在应用目录中执行以下命令。

```bash
tos.py flash -p /dev/ttyUSB0
```

使用语音对话前，请确认设备已获得有效的涂鸦授权，产品已开通 AI 服务。请勿将设备密钥提交到代码仓库。

## 4. 相关文档

- [TuyaOpen 官网](https://tuyaopen.ai/zh/)
- [TuyaOpen 源码仓库](https://github.com/tuya/TuyaOpen)
- [开发者指南](https://tuyaopen.ai/zh/docs/about-tuyaopen)
- [快速开始](https://tuyaopen.ai/zh/docs/quick-start/enviroment-setup)
- [T5AI 硬件资源](https://tuyaopen.ai/zh/docs/hardware-specific/t5-ai-board/overview-t5-ai-board)
