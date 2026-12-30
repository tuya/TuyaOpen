# TUWEI A100 AI Badge

[简体中文](README_zh.md)

## 1. Overview

The TUWEI A100 is an AI-powered electronic badge built on TuyaOpen. Follow the touchscreen guide to get online, then talk to the panda or shake the badge to see an animated expression. Deep sleep saves power between uses.

| Hardware | Specification |
| --- | --- |
| Processor | T5AI |
| Display | 1.8-inch IPS, 360 × 360, JD9855 over QSPI |
| Touch controller | CST816X |
| Accelerometer | SC7A20H |
| Connectivity | Wi-Fi, Bluetooth Low Energy (BLE) |
| Battery | 750 mAh |
| Board ID | `TUWEI_T5AI_A100` |

## 2. Using the badge

### First startup and network setup

Press the power button once. Follow the prompts to select a language, check device authorization and connect to Wi-Fi. Tap **1**, **2** or **3** at the top to switch steps. Swipe vertically to reveal QR codes and buttons.

The buttons and shake gesture become available when you see the bear reading on a yellow background. Release any buttons held during setup before pressing them again.

### Chat with the panda

On the home screen, briefly press the wake button. Speak when the panda is listening. After each reply, wait for the panda to listen again before continuing.

Briefly press the power button to interrupt a reply and return home. If you stay silent for 30 seconds while the panda is waiting for you to speak, the badge returns home automatically.

### Shake the badge

On the home screen, hold the badge securely and shake it back and forth twice. A tone plays and the panda looks dizzy for 3 seconds. Shake again to restart the timer. During a chat, briefly press the power button to return home first.

### Power off and wake up

Hold the power button for 2 seconds. Release it when the screen turns off to enter deep sleep. Press the power button once to wake the badge.

### Set up Wi-Fi again

> **Warning** — Setting up Wi-Fi again unbinds the badge from its current account.

Only when you need to reconnect, hold the wake button for 3 seconds and follow the prompts.

## 3. Build and flash on Linux

Follow the [Quick Start](https://tuyaopen.ai/docs/quick-start/enviroment-setup) to install the Linux prerequisites. Use a revision of TuyaOpen that includes `apps/tuwei.ai/a100_chat_bot`.

```bash
git clone https://github.com/tuya/TuyaOpen.git
cd TuyaOpen
. ./export.sh
tos.py check
cd apps/tuwei.ai/a100_chat_bot
tos.py config choice -c TUWEI_T5AI_A100.config
tos.py build
```

The firmware is in `dist/a100_chat_bot_1.0.1/`. Connect the badge to your computer and replace `/dev/ttyUSB0` with the actual serial port. Run the following command from the application directory.

```bash
tos.py flash -p /dev/ttyUSB0
```

Before starting a voice chat, make sure the device has valid Tuya authorization and the AI service is enabled for the product. Keep device credentials out of version control.

## 4. Related documentation

- [TuyaOpen website](https://tuyaopen.ai/)
- [TuyaOpen repository](https://github.com/tuya/TuyaOpen)
- [Developer Guide](https://tuyaopen.ai/docs/about-tuyaopen)
- [Quick Start](https://tuyaopen.ai/docs/quick-start/enviroment-setup)
- [T5AI hardware resources](https://tuyaopen.ai/docs/hardware-specific/t5-ai-board/overview-t5-ai-board)
