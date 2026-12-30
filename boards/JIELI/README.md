# JieLi boards

## Add a board on an existing chip

Use `AC79_DevKitBoard` for WL82 or `AC792N_Develop_Board` for WL83.
From an application directory such as `apps/tuya_cloud/switch_demo`, run:

```sh
tos.py new board --template JIELI/AC79_DevKitBoard --name My_WL82
tos.py config choice -d -c My_WL82.config
tos.py build
```

The interactive `tos.py new board` flow offers the same templates. Use a
unique name starting with a letter and containing only ASCII letters, digits
and underscores. The new board inherits the source board's peripherals.
Review the pin assignments and device registrations before flashing.

List the board files to copy in `board.template`, one filename per line.
The CLI also copies `Kconfig.choice` and the platform preset. New boards
only appear in the template menu if they have their own `board.template`.

For a manual port, copy the closest board without `board.template`.

1. In `Kconfig.choice`, declare `config BOARD_CHOICE_<UPPERCASE_BOARD>` with
   a `bool` prompt. Guard both `Kconfig` and `Kconfig.spi` with the matching
   board condition. Set `BOARD_CHOICE` to the exact directory name and `CHIP_CHOICE` to
   `wl82` or `wl83`. Keep the matching chip flag. Review memory, UART, buses,
   camera, panel and audio settings against the schematic. Use named choices
   for peripheral options shared with another board on the same chip.
2. Keep the directory-derived CMake target, the adapter subdirectory and the
   public `board_com_api.h`. Register attached devices in `board_com_api.c`.
   Include extension headers and sources only when the board or app uses them.
3. Add `config/<BOARD>.config` inside the new directory. For a board called
   `My_WL82`, the minimal preset contains the following two lines.

   ```ini
   CONFIG_BOARD_CHOICE_JIELI=y
   CONFIG_BOARD_CHOICE_MY_WL82=y
   ```

4. From the application directory, run the following commands after SDK setup.

   ```sh
   tos.py config choice -d -l
   tos.py config choice -d -c My_WL82.config
   tos.py config get BOARD_CHOICE
   tos.py config get CHIP_CHOICE
   tos.py build
   ```

   `-d` searches board presets even if the app has its own configuration
   directory. Existing presets in `boards/JIELI/config/` remain valid.
   For duplicate names pass the full path to the desired `.config` file.

Test a pin change and an optional feature with the actual board library,
`.build/include/tuya_kconfig.h`, staged `tuya.mk` and final ELF. Switch back to
the original board and check them again. The common Kconfig loads one level
of child `Kconfig` files. Keep non-board files outside that pattern.

## Board facts

They are ordinary Kconfig symbols, so the platform reads them from the
evaluated config the same way it reads every other setting and `tos.py config
menu` shows them. A board added here needs no platform change.

| Symbol | Meaning |
| :--- | :--- |
| `JIELI_BOARD_USB_ROLE` | `host` or `device`. The platform maps this to the vendor's `TCFG_HUSB_DEVICE` / `TCFG_FUSB_DEVICE`. |
| `JIELI_BOARD_FLASH_MIB` / `JIELI_BOARD_SDRAM_MIB` | On-chip flash and external SDRAM, in MiB. |
| `JIELI_BOARD_EXTERNAL_DDR` | Whether the board populates the external DDR. The vendor SDK disables it with `CONFIG_NO_SDRAM_ENABLE` unless this says otherwise. |
| `TUYA_UART_CLI_PORT` | TAL CLI and ChatBot QR output. Set `CONFIG_TUYA_UART_CLI_PORT` in the active preset. The generic default is 0. AC791 uses UART1 (PB3/PB7) and AC792N uses UART2 (PB4/PB5). Shared ports use the log pins at 115200 8N1. |
| `JIELI_BOARD_LOG_UART_PORT` | SDK log controller (WL82 0–2, WL83 0–4). Applications can change the controller, pins and `JIELI_UART_LOG_BAUDRATE`. Remove stale `CONFIG_JIELI_UART_LOG_PORT` entries from older presets. |
| `JIELI_BOARD_LOG_UART_TX_PIN` / `JIELI_BOARD_LOG_UART_RX_PIN` | Use SDK names such as `IO_PORTB_04`. Set RX for CLI sharing at 115200 8N1. TKL and SDK UART numbers match on both chips. For WL83, move old `JIELI_BOARD_UART1_*` pins to `JIELI_BOARD_UART2_*` before renaming `JIELI_BOARD_SDK_UART1_*` to `JIELI_BOARD_UART1_*`. |
| `JIELI_BOARD_SERVICE_UART_TX_PIN` / `JIELI_BOARD_SERVICE_UART_RX_PIN` | Independent AC791 CLI on UART0, using SDK pin names. Set both pins explicitly when K1 (PB1) or speaker mute (PB2) is enabled. UART1 uses `JIELI_BOARD_UART1_*`. Independent UART2 requires `ENABLE_JIELI_UART2` on PH2/PH3. |
| `JIELI_BOARD_CLI_TX_PIN` / `JIELI_BOARD_CLI_RX_PIN` | Independent AC792N CLI on UART0, UART3 or UART4, using GPIO numbers. UART1 and UART2 use `JIELI_BOARD_UART1_*` and `JIELI_BOARD_UART2_*`. |
| `JIELI_BOARD_HAS_DISPLAY` | Whether the board has a panel. When set, `JIELI_BOARD_DISPLAY_{PANEL,RESET_PIN,BACKLIGHT_PIN}` apply. |

None of these has a prompt: they are facts about the board, not choices for
whoever builds it. Every board declares the same names, so the platform reads
one set whichever is selected; Kconfig resolves the value from the node that
the board choice makes visible.

Keep the panel device name and numeric GPIO defaults in board Kconfig.
Select the native LCD driver in the board media header. UART pins retain
their vendor names. Match `BOARD_CHOICE` to the directory, including case.

## Audio

AC79 keeps PB2 muted at boot with `JIELI_AUDIO_PA_KEEP_MUTED_AT_BOOT=1`.
The DAC handles playback transitions through `JIELI_AUDIO_DAC_PA_AUTO_MUTE`.
AC792N releases PE15 after 300 ms and captures MIC2 only.

Set `ENABLE_AUDIO` to `default y` in the board Kconfig for audio hardware.
Both builds require the board's `audio_config.h` for microphone, DAC and amplifier
routing. `ENABLE_TAL_AUDIO` adds AEC, VAD and KWS processing. It defaults to
on for AC79 and off for AC792N. Set it explicitly when migrating a preset that
previously used `ENABLE_AUDIO` to override algorithm selection. Keep
`ENABLE_MEDIA` enabled on WL83 even on boards without audio hardware.

## SPI

`ENABLE_SPI` exposes the pin settings in each board's guarded `Kconfig.spi`.
WL82 selects complete pin groups and WL83 assigns individual pins.

## Preset migration

| Previous setting | Current setting |
| --- | --- |
| `JIELI_BOARD_AUDIO` | `ENABLE_AUDIO` |
| `ENABLE_AUDIO` (TAL algorithms) | `ENABLE_TAL_AUDIO` |
| `JIELI_BOARD_UART1_ENABLE` or `ENABLE_JIELI_UART1` | `ENABLE_JIELI_UART2` (WL82 PH2/PH3) |
| `JIELI_BOARD_IIC3_ENABLE` | `ENABLE_JIELI_IIC3` |
| `JIELI_BOARD_PWM{n}_ENABLE` (4–7) | `ENABLE_JIELI_PWM{n}_PIN` |

## Flash layout and offline package verification

The two 8 MiB presets reserve the following half-open address ranges.
Changing the base or sizes can invalidate deployed data and OTA compatibility.

| Region | Start | End |
| --- | --- | --- |
| Application and vendor VM | `0x000000` | `0x700000` |
| TuyaOpen KV, UF, RCD, USER0 | `0x700000` | `0x7D1000` |
| Vendor BTIF | `0x7D1000` | `0x7D2000` |
| Vendor USER | `0x7D2000` | `0x7D3000` |

WL82 may expand VM into the gap after the image.

### WL83 recovery and OTA

WL83 dual-bank builds default to 40 KiB for USB HID recovery. For an existing
32 KiB device, set `CONFIG_JIELI_WL83_HID_UPGRADE=n` in its preset before
building. Kconfig derives `JIELI_VM_KIB`. The vendor SDK stays unchanged.

For an 8 MiB device with TuyaOpen data starting at 0x700000:

| VM | VM start | CODE_BOUNDARY_LINE | Maximum JL stream | Cloud UG |
| --- | --- | --- | --- | --- |
| 32 KiB | 0x6F8000 | 0x38C000 | 0x36C000 | Original JL container |
| 40 KiB (default) | 0x6F6000 | 0x38B000 | 0x36B000 | TJL1 header plus JL container |

The vendor engine also checks available space. Keep upgrade cohorts separate,
including legacy firmware with no layout checks. Never change profiles by OTA.
For wired migration, back up data and provisioning records, use a complete
matching factory image and partition map, verify both banks and restore
compatible data. A QIO download alone cannot establish successful migration.

Use a freshly generated `*_UG_*` image or the offline checker's `tuya_UG.bin`
for cloud upgrades. On HID devices the first 32 bytes encode `TJL1`, flash
MiB and VM KiB (two little-endian 16-bit fields), followed by the TuyaOpen
base and five region sizes in bytes (six little-endian 32-bit fields).
TKL checks and strips this header before the first vendor write. It provides
no authentication. Keep firmware verification enabled. Leave vendor
`db_update_files_data.bin`, FW and UFW untouched. Legacy 32 KiB UG carries
no partition identity. Match the original base, sizes and bank mode when
selecting eligible devices.

### Shared peripherals

* WL83 PWM6 and PWM7 share TIMER4 and TIMER5 with Timer1 and Timer2.
  Set `ENABLE_JIELI_PWM6_PIN` and `JIELI_BOARD_PWM6_PIN` or their PWM7
  counterparts. Choose free pins for your wiring. Call `tkl_pwm_deinit`
  to hand the timer back. Stopping PWM leaves the channel attached.
  Timer ownership lasts from start until stop or one-shot expiry.
  Timer1/2 callbacks run in interrupt context. Defer blocking work to a task.
* On AC79, selecting either camera or enabling UART2 reserves PH2/PH3.
  For PWM0 choose a free `JIELI_BOARD_PWM0_PIN` or disable both consumers
  before using PH2. PWM1 defaults to PC6.
* Pair each successful ADC init with deinit. The shared ADKEY sampler
  retains queue entries. Manual watchdog feeding starts at successful init.
  Deinit returns supervision to the SDK's four-second watchdog.

## Camera and display wiring

For an active camera or MIPI-DSI panel, keep `jieli_media.h` beside the board's `Kconfig`. Copy the header from a board on the same chip. Keep the file self-contained. The native build copies it into the staged adapter include directory and tracks its content. A board without these devices can omit it. The board code still registers the devices.

- On WL82 set `JIELI_CAMERA_XCLK` and `JIELI_CAMERA_RESET` to distinct flat GPIO numbers. Check `JIELI_DVP_DATA` in sensor bit order, clock, sync, group and `JIELI_BOARD_CAMERA_HV_SYNC_SWAP`. For SPI, verify the SPI2 group as well. The AC79 board fixes IIC0 to PH0/PH1 when either camera is selected and IIC1 to PH0/PH1 for GC0310. Change those defaults in a new board's Kconfig. Check dimensions and FPS after switching modules. PWM must avoid the selected camera control pins and enabled UART2 pins.
- On WL83 set `JIELI_DSI_CLK`, `JIELI_DSI_D0` and `JIELI_DSI_D1` to distinct physical lane indices from 0 to 4. Verify routing against the chip and panel specifications. The CSI and DVP branches select the IIC bus, XCLK, PWDN and reset. The CSI connector uses PE11 for PWDN. Logs and CLI use J26 on PB4/PB5 (TUYA_UART_NUM_2). A DVP0 build needs 640 × 480 capture macros even with the display enabled.

Rebuild after editing and compare the staged header with the board copy. Test panel initialization, image orientation, camera frames and UART reception on the actual board. Compilation alone cannot verify physical wiring.

### Selecting camera and bus routes

On AC79 select `JIELI_BOARD_CAMERA_GC0310`, `JIELI_BOARD_CAMERA_GC2145` or `JIELI_BOARD_CAMERA_NONE`. The board selects one backend, `JIELI_BOARD_CAMERA_SPI` or `JIELI_BOARD_CAMERA_DVP`, when a camera is present. Leave `ENABLE_SPI=y` for the other buses. For general-purpose SPI2, set `CONFIG_JIELI_BOARD_CAMERA_NONE=y` and `CONFIG_ENABLE_SPI=y` in the preset.

| AC79 selection | Device ownership | Application bus access |
| --- | --- | --- |
| GC0310 | The camera owns the only `spi2` node. It runs as a slave. | Use SPI0/1. The TDD controls the sensor through IIC1. TKL rejects IIC0 on the same pads. |
| GC2145 | DVP uses the group C data pins and group A control pins. No `spi2` node. | Use SPI0/1. The sensor uses IIC0. Default IIC1 on PA7/PA8 conflicts with DVP. Select a free static pair before opening. |
| None | TKL registers SPI2 when SPI is enabled. | Group A is the default unless UART2 needs PH2/PH3. Then use C. |

`JIELI_BOARD_SPI2_RESERVED` hides the board's SPI2 group choice. A reserved bus returns `OPRT_NOT_SUPPORTED` on init or remap. If an SDK close fails, retry `tkl_spi_deinit` before reuse. Pinmux checks do not detect external devices wired to the same pad. For shared control buses verify the schematic and driver ownership.

On WL83 use `JIELI_BOARD_DISPLAY_RESET_PIN` and `JIELI_BOARD_DISPLAY_BACKLIGHT_PIN` in the board Kconfig. These are distinct flat GPIO numbers, 16 and 17 on AC792N. Both TDD registration and the staged SDK header consume these values. Replace legacy string settings `JIELI_BOARD_DISPLAY_RESET_IO` and `JIELI_BOARD_DISPLAY_BACKLIGHT_IO` when migrating a board. Keep the LCD selector under `JIELI_NATIVE_LCD` in `jieli_media.h` aligned with `JIELI_BOARD_DISPLAY_PANEL` and the actual TDD. A new driver or new timing profile still requires validation.

### Offline package checks

On Windows, use the platform's `tests/verify_offline_package.py` after the
native link. Pass the staged tools directory, a new output directory and the
absolute path to the pi32 `llvm-objcopy.exe`. The tools directory is under
`.build/jieli-staging/build/cpu/wl82/tools` or
`.build/jieli-staging/build/sdk/cpu/wl83/tools`. The check compares extracted
ELF sections against `app.bin`, invokes the SDK in `-package-only` mode and
records the reported ranges and hashes in `layout.json`. Review the
`unsupported` list and `package.log`. The default objcopy output is a raw
image even when the name contains QIO. Offline creation of FW and UFW files
does not validate a physical download or upgrade.
