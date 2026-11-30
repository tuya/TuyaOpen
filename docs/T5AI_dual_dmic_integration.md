# T5AI 双麦克风音频前端接入说明

适用对象：使用 TuyaOpen SDK + T5AI 平台、但**板卡和应用均为自有**的客户。

交付内容只有两项：


| 交付物                                         | 说明                                       |
| ---------------------------------------------- | ------------------------------------------ |
| `dual-dmic-platform-T5AI-20261127-final.patch` | 平台层补丁，打到`platform/T5AI`            |
| 本说明中的 SDK Kconfig 配置                    | SDK 侧不出补丁，由客户加到自己板级 Kconfig |

算法以预编译库 `libtal_audio_subsys_t5.a`（随平台补丁提供）形式交付，不提供源码。

---

## 1. 前置条件

- T5AI 平台仓库基线 commit：`5d1ec7d`
- 客户板卡为**双数字麦 + 硬件回采参考**

SDK 顶层 `CMakeLists.txt` 的 `tuyaopen-headers` 需要包含 port 接口目录（补丁不含此项，请手工加）：

```cmake
target_include_directories(tuyaopen-headers INTERFACE
    ${TOP_BINARY_DIR}/include
    ${TOP_SOURCE_DIR}/src/common/include
    ${TOP_SOURCE_DIR}/tuyaopen-core/port/tuyaopen/interface   # 新增
    ${PLATFORM_PUBINC}
)
```

---

## 2. 平台补丁

在 `platform/T5AI` 仓库根目录执行：

```bash
git apply --check dual-dmic-platform-T5AI-20261127-final.patch   # 先检查
git apply dual-dmic-platform-T5AI-20261127-final.patch
```

补丁包含 18 个文件，按作用分组：


| 分组         | 文件                                                                                                     | 作用                                                                                                   |
| ------------ | -------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------ |
| 适配层构建   | `tuyaos/tuyaos_adapter/CMakeLists.txt`                                                                   | 双麦时改用`tkl_vad_subsys_t5.c` / `tkl_kws_subsys_t5.c`，加头文件路径，链接 `libtal_audio_subsys_t5.a` |
| 适配层源码   | `src/driver/tkl_vad_subsys_t5.c`（新增）、`tkl_kws_subsys_t5.c`（新增）、`tkl_audio_subsys_t5.h`（新增） | AEC/NS/HPF/BF/AGC/VAD/KWS 流水线；运行期参数接口                                                       |
| 适配层头文件 | `include/{agc,common,hpf,pipeline,vad}/…`                                                               | 算法模块公开头文件                                                                                     |
| 预编译库     | `include/vad/lib/libtal_audio_subsys_t5.a`                                                               | 算法核心（MDF AEC + NS + BF + HPF + AGC + VAD + KWS）                                                  |
| 音频接入     | `src/driver/tkl_audio.c`                                                                                 | `tkl_ai_init()` 在双麦模式下初始化算法子系统；参考源/软硬件参考选择；错误向上传递                      |
| 底层流       | `onboard_dual_dmic_mic_stream.c`                                                                         | 硬件回采时不再重复输出 mic 数据                                                                        |
| AEC v3       | `aec_v3_algorithm.c` / `CMakeLists.txt`                                                                  | 双麦时跳过内置去直流与 AEC，改由子系统接管；用户回调失败可中止                                         |

补丁后 `AUDIO_MIC_INPUT_DUAL_DMIC=1` 时，音频链路为：

```
双麦 → 每路 HPF → 波束成形 BF → AEC(MDF) → NS → AGC → 输出
                                              ↘ VAD / KWS
```

---

## 3. SDK 侧配置

### 3.1 板级 Kconfig

`AUDIO_SUBSYS_T5_*` 全部定义在 SDK 的 `src/peripherals/audio_codecs/Kconfig`，选中
`AUDIO_MIC_INPUT_DUAL_DMIC` 后自动出现并带默认值，**客户板不需要再复制符号定义**。

客户板只需在自己的 `BOARD_CONFIG` 里打开开关：

```kconfig
config BOARD_CONFIG
    bool
    default y
    select ENABLE_AUDIO_CODECS
    select ENABLE_AUDIO_AEC
    select AUDIO_MIC_INPUT_DUAL_DMIC
```

需要改板级数值时（麦间距、参考延时、串口等），在客户板 Kconfig 里直接覆盖同名
`config` 的 `default` 即可，不必重写整段。

### 3.2 应用配置

默认值即可编译运行，`app_default.config` 里**必须**写的只有一条（否则初始化被拒绝）：

```ini
CONFIG_AUDIO_SUBSYS_T5_PARAMETERS_READY=y
```

按板实测值不同的再覆盖这两项（不写则沿用 30 mm / 316 样点，其他板的延时一定要改）：

```ini
CONFIG_AUDIO_SUBSYS_T5_MIC_SPACING_MM=30
CONFIG_AUDIO_SUBSYS_T5_REF_DELAY_SAMPLES=316
```

其余参数都有可用默认；注意 **AGC 默认关闭**，需要 12 dB 数字增益 + 限幅时再加：

```ini
CONFIG_AUDIO_SUBSYS_T5_AGC_ENABLE=y
CONFIG_AUDIO_SUBSYS_T5_AGC_GAIN_DB=12
```

`PARAMETERS_READY` 默认是 `n`，含义是"本板的麦间距、参考延时已经实测过"。不打开时音频子系统会拒绝初始化，并打印：

```
audio subsystem hardware parameters are unconfigured
```

其余参数用默认值即可，按需在 `app_default.config` 覆盖。

### 3.3 参考信号选择

- 默认 `REFERENCE_HARDWARE=y`：参考取 ADC 右声道（`ref_mode=1`、`chl_num=2`、`AEC_MODE_HARDWARE`）
- 若用软件回采（播放链路取参考），需要额外定义 `AUDIO_SUBSYS_T5_REFERENCE_SOFTWARE=1` 并取消 `REFERENCE_HARDWARE`。当前 Kconfig 只提供了硬件项，软件项需客户自行补充
- 两个都没定义时初始化失败并打印 `audio subsystem reference source is unconfigured`

---

## 4. 板级与硬件对接

参考实现见 SDK 中 `boards/T5AI/T5AI_DUAL_DMIC_TEST/t5ai_dual_dmic_test.c`，客户需按自己板子改写：

1. `__board_register_audio()` 里设置扬声器使能脚：

```c
cfg.spk_pin          = <客户板 SPEAKER_EN 引脚>;
cfg.spk_pin_polarity = TUYA_GPIO_LEVEL_LOW;
```

2. 麦克风几何：`MIC_SPACING_MM` 填两麦实际间距（mm），`BF_AZIMUTH_DEG` 填主瓣朝向（90 = 端射，对着用户）
3. `REF_DELAY_SAMPLES` 必须实测标定，不能沿用我们板子的 316

### REF_DELAY_SAMPLES 标定

- 单位：16 kHz 采样点，1 sample = 62.5 µs
- 方法：采集一段回采 + 麦克风数据，做互相关，找到回声峰值相对参考的样点差；对峰值附近做 ±10 样点扫描，取残留回声最低处
- 我们板子的实测值仅作量级参考（334.5 / 341.2 样点，最终 316），不同结构、腔体、走线差异很大

## 7. 已知限制

- 预编译库面向 T5AI（BK7258），换芯片需重新提供库
- KWS 关键词固定为 `嘿涂鸦`，token 序列写在 `tkl_kws_subsys_t5.c`，换唤醒词需重新出库
- HPF 在适配层执行（每路一路），AECNS 实例内部不再启用 HPF
