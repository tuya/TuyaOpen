# AGENTS.md

## Cursor Cloud specific instructions

### Overview

TuyaOpen is a cross-platform IoT SDK (C/C++) for smart hardware. It supports Tuya T-series MCUs, ESP32, Raspberry Pi, and Linux/Ubuntu. On Cursor Cloud, the LINUX target can be compiled and run natively on the host.

### Communication and behavior

- Always respond in Simplified Chinese unless explicitly requested otherwise.
- Prefer concise progress updates while running commands.
- Do not use interactive workflows unless the task explicitly requires them.

### Environment setup

Initialize the SDK environment from repository root using the script for your shell:

- **Linux / macOS / WSL (`bash` / `zsh` / POSIX `sh`)** — must be *sourced* (not executed as `./export.sh`):
  ```bash
  cd /workspace && . ./export.sh
  ```
- **Windows PowerShell 5.1+** — must be *dot-sourced* into the current session:
  ```powershell
  . .\export.ps1
  ```
- **Windows CMD** — run `export.bat` (delegates `uv`/Python/venv setup to `export.ps1` and opens an interactive `cmd` shell with `tos.py` and `deactivate` aliases; in non-interactive automation, prefer PowerShell `. .\export.ps1` or calling `.venv\Scripts\python.exe tos.py` directly).

What the export scripts do:
- Bootstrap `uv` under `.tools/uv/<version>/` and install Python (`3.12.13`) under `.tools/python/<version>/`
- Create or reuse `.venv/` and sync Python dependencies via `uv sync --frozen` (`pyproject.toml` + `uv.lock`)
- Run `tos.py prepare` to install SDK host tools (on Windows, GNU Make goes under `.tools/make/<version>/`; downloads are cached under `.tools/archives/`)
- Export `OPEN_SDK_ROOT`, `OPEN_SDK_UV`, `OPEN_SDK_PYTHON`, and `OPEN_SDK_PIP` on all platforms; on Windows, also export `OPEN_SDK_MAKE_BIN` and `OPEN_SDK_MAKE` after `tos.py prepare` installs GNU Make
- Add the repo root and `.venv` to `PATH` so `tos.py` and `deactivate` are available in the current shell

When to run (and when to skip):
- **Run once** on a fresh clone (when `.venv/` does not exist yet), after `pyproject.toml` or `uv.lock` changes, or in any new interactive shell before running bare `tos.py`.
- **In stateless agent commands** (where each command starts a fresh shell): either source `. ./export.sh` (or `. .\export.ps1`) in the **same command** before `tos.py`, or — when `.venv/` is already initialized — invoke `<repo>/.venv/bin/python <repo>/tos.py ...` (Windows: `.venv\Scripts\python.exe tos.py ...`) directly to skip redundant `uv sync` / `tos.py prepare` checks.
- **Re-sourcing & overrides**: re-sourcing is safe to repair an environment; on Windows you can also run `tos.py prepare` manually to retry host-tool setup. Note `export.ps1` clears `.cache` on each source. Set `TUYAOPEN_EXPORT_VERBOSE=1` for full diagnostics, or `TUYAOPEN_CN_DOWNLOAD=1|0` / `OPEN_COUNTRY_CODE=China|Other` before sourcing to force download mirrors.

### Export progress protocol (IDE)

When `TUYAOPEN_EXPORT_IDE=1` (set by TuyaOpen IDE during non-interactive init), export scripts emit line-based progress on stderr for the IDE UI. Manual `. ./export.sh` / `. .\export.ps1` without this flag keeps the original interactive progress bars and behavior.

| Line pattern | Stage | Example |
|--------------|-------|---------|
| `[TuyaOpen] Stage: <id>` | stage switch | `[TuyaOpen] Stage: sync` |
| `[TuyaOpen] Downloading <artifact>: X / Y MB` | uv download | `[TuyaOpen] Downloading uv-x86_64.tar.gz: 12.3 / 25.6 MB` |
| `[TuyaOpen] Installing Python <ver>: ...: X / Y MB (N%)` | python install | `[TuyaOpen] Installing Python 3.12.13: cpython-...: 12.5 / 25.6 MB (48%)` |
| `[TuyaOpen] Syncing dependencies [###---] N/M (P%) - pkg` | uv sync | `[TuyaOpen] Syncing dependencies [########------] 8/28 (28%) - pydantic` |

IDE parser: `tuyaopen_ide/src/extension.ts` → `parseSdkEnvStageLine`.

Export tests: `bash tests/export/run_all.sh`

### Build workflow

Standard flow:
1. `tos.py check` to verify required tools and submodules
2. `cd examples/<category>/<project>`
3. `tos.py build`
4. Use binaries from `<project>/dist/` (LINUX target produces native ELF)

Build and repository rules:
- `tos.py check` may update submodules and hooks; it is not a read-only query and does not validate application Kconfig correctness. Do not reset local edits or switch `platform/<NAME>/` commits without confirming why they differ.
- Application `CMakeLists.txt` files often use `aux_source_directory` (non-recursive); register new source subdirectories explicitly.
- On build failure, diagnose the actual source, Kconfig, or link error rather than repeatedly running full clean. A successful build does not prove wiring, audio, display, or runtime behavior on hardware.

### Architecture and code layer rules

Respect dependency direction across layers:
- `platform/<NAME>/` — vendor chip SDK and `tkl_*` adaptation layer (may call vendor SDK).
- `tuyaopen-core/` — core IoT/AI protocol submodule (keep main-repo changes outside the submodule unless explicitly updating it).
- `src/` — SDK components (`system/`, `components/`, `peripherals/`, `third_party/`), aggregated into `libtuyaopen.a` (`COMPONENTS_ALL_LIB = "tuyaopen"`). May call `tkl_*` / `tal_*` / `tuyaopen-core`, never vendor SDK APIs directly.
- `boards/<PLATFORM>/common/` — shared platform drivers (may call `tkl_*` and vendor SDK).
- `boards/<PLATFORM>/<BOARD>/` — board registration only; `board_register_hardware()` is declared in `board_com_api.h`.
- `apps/` and `examples/` — application code (`tuyaapp`); never call vendor SDK APIs directly.

Peripheral drivers follow `TDD (driver registration) -> TDL (device management) -> App`. Do not write platform-level bus macros (`CONFIG_ENABLE_SPI`, `CONFIG_ENABLE_I2C`, `CONFIG_ENABLE_GPIO`) into application `app_default.config`; those are selected by platform/board Kconfig.

### Environment handed to platform hooks

Platforms (`platform/<NAME>/`) are separate repositories that receive only
argv and the environment. `tos.py build` and `tos.py clean` guarantee the
following before invoking `platform_prepare.*`, `build_setup.*` or
`build_example.*`:

| Variable / property | Guarantee |
|---|---|
| the interpreter | Hooks named `*.py` are run with the SDK's own interpreter (an absolute path), never a bare `python` resolved through PATH. CMake receives it as `-DTOS_PYTHON`. |
| `PATH` | Starts with the SDK venv's `Scripts`/`bin` directory, so a hook calling a bare `python3`, `cmake` or `ninja` gets the SDK's. On Windows the bundled GNU Make directory is added too, when available. |
| `OPEN_COUNTRY_CODE` | `China` or `Other`. A hook choosing a download mirror should read this and treat any non-empty value as authoritative -- an empty value means unset, not "overseas". Do not re-detect the region, and never over the network. |

### Non-interactive configuration guidance

- `tos.py config menu` is an interactive TTY flow. Avoid it in non-interactive cloud runs; use `tos.py config set` instead.
- Read and write individual symbols without a TTY (the `CONFIG_` prefix is optional everywhere):

```bash
tos.py config get CONFIG_ENABLE_MBEDTLS_SSL_MAX_CONTENT_LEN   # print one value
tos.py config get -a CONFIG_ENABLE_WIFI                       # type, prompt, deps
tos.py config list -p MBEDTLS                                 # filtered dump
tos.py config list -j                                         # JSON, for scripts
tos.py config set CONFIG_ENABLE_LIBLVGL=y CONFIG_XX=8192      # dependency-aware
tos.py config set -u CONFIG_ENABLE_LIBLVGL                    # revert to default
tos.py config diff T5AI                                       # vs a saved config
tos.py config save -n my_board -f                             # no prompt
```

- `tos.py config choice -c NAME.config` / `-l` are already non-interactive and remain the right way to switch to a whole saved config.
- Prefer `config set` over hand-editing `app_default.config`. Hand-editing bypasses kconfiglib, so `choice` symbols are not made mutually exclusive, derived symbols (`CONFIG_PLATFORM_CHOICE`, `CONFIG_CHIP_CHOICE`) are not updated, and `.build/cache/using.cmake` plus `.build/include/tuya_kconfig.h` stay stale on a warm build tree (`tools/kconfiglib/CMakeLists.txt` only generates them when absent). `config set` handles all of that.
- `config set` exits non-zero and writes nothing when any assignment fails, so a batch is all-or-nothing.
- To avoid prompt blocks from platform commit checks, create:

```bash
mkdir -p .cache && touch .cache/.dont_prompt_update_platform
```

### Lint, coding style, and secrets

- Single file or directory checks (`--files` and `--dir` require `--debug`):
  - `python tools/check_format.py --debug --files <file>`
  - `python tools/check_format.py --debug --dir <dir>`
- PR-style checks:
  - `python tools/check_format.py --base <branch>`
- `tools/check_format.py` enforces three rules on C/C++ files: `.clang-format` compliance, **no Chinese characters anywhere in source/comments/strings**, and Doxygen file headers (`@file`, `@brief`, `@copyright`).
- Use standard C keywords (`static`, `void`, `const`, `uint32_t`) instead of legacy uppercase macros (`STATIC`, `VOID`, `CONST`); SDK typedefs (`OPERATE_RET`, `TDL_*`) remain uppercase.
- Never commit or display real credentials (`UUID`, `AuthKey`, `TUYA_OPENSDK_UUID`, `TUYA_OPENSDK_AUTHKEY`, production `TUYA_PRODUCT_ID`, Wi-Fi credentials, private keys, or certificates); use placeholders in source and configs.

### Device CLI debugging and crash decoding

- Serial device CLI requires both: calling `tal_cli_init()` (or `tal_cli_init_with_uart(n)` if UART0 is shared) in application startup **and** enabling `CONFIG_ENABLE_SERIAL_CLI_CMD=y` for `sys_*` / `fs_*` / `kv_*` groups. Command tables passed to `tal_cli_cmd_register()` must be `static` or global (the pointer is retained), and `tal_cli` UART baud is fixed at `115200`.
- When decoding panic addresses with `addr2line`, check `platform/<PLATFORM>/toolchain_file.cmake` (or `platform/<PLATFORM>/tools/*/toolchain_*.cmake`) for the exact toolchain prefix instead of guessing from the chip name (ESP32 splits into Xtensa `xtensa-esp32*-elf-` for `esp32`/`esp32s3` and RISC-V `riscv32-esp-elf-` for `esp32c3`/`esp32c6`/`esp32p4`). On dual-core T5AI, `app@cpu0` maps to `bk7258/app.elf` and `app@cpu1` maps to `bk7258_ap/app.elf`.

### System dependencies

Expected packages (see `Dockerfile`):
`build-essential`, `libsystemd-dev`, `locales`, `libc6-i386`, `libusb-1.0-0`, `libusb-1.0-0-dev`, `python3`, `python3-pip`, `python3-venv`, `clang-format`

### Validation expectations

- For source changes, run the smallest relevant build or check for the touched area.
- For formatting-only updates, run `tools/check_format.py` against changed files.
- For docs-only updates, verify file content, command correctness, and path validity.
- For `tools/cli_command/` changes, run the Python unit tests from the repo root (`-t .` is required so the `tools.cli_command.*` imports resolve):

```bash
python -m unittest discover -s tools/cli_command/tests -t . -p "test_*.py"
```

- The `tos.py config` end-to-end tests load the real Kconfig tree and are opt-in (no compilation involved):

```bash
TUYAOPEN_E2E=1 python -m unittest tools.cli_command.tests.test_config_e2e
```

- Submodules (`tuyaopen-core`, `src/system/lib_kv/littlefs`, `src/third_party/opus/libopus`) are initialized by `tos.py check` with mirror rewrites from `tools/mirrors.json`.
- For `src/third_party/opus/` changes (such as `port/` optimizations or `libopus` upgrades), run the host bit-exact NSQ regression check from the repo root:

```bash
python src/third_party/opus/tests/verify_nsq.py
```

### Artifacts and output locations

- Build intermediates: `<project>/.build/`
- Final outputs: `<project>/dist/`
- Platform SDK cache: `platform/LINUX/`

