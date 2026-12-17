# 实现状态、架构与验收边界

> 更新：2026-12-17。依据当前 `README.md`、`WIRING.md`、`docs/evidence/`、`docs/一期交付总览.md` 与最近提交（至 `1715ca0`，2026-12-08）整理。本次只改 Markdown 文档，**未移动文件、未改源码/脚本/固件**。

## 1. 项目定位

电路板过热保护器（双 MCU）：**ESP32-S31** 负责热像采集/测温/异常判定/语音/断电保护/识别/主状态机，**STM32F103** 负责显示、运动、按键与执行；两侧通过硬件 UART1（S31 IO38/IO13 ↔ F103 PA9/PA10，4.5 Mbps 8N1 + DMA）交换二进制契约帧，状态机与阈值契约在 `00-shared/include/contract.h`。另有检验网站、Arduino 骨架与二期占位目录。

## 2. 硬件组成

| 部件 | 型号/关键引脚 |
|---|---|
| 主机 | ESP32-S31 CB V1.1（ESP32-S31-WROOM-3-N16R16V，16MB Flash） |
| 从机 | STM32F103C8T6 / CBT6（仓库命名 CBT6，链接脚本 128KB Flash / 20KB SRAM） |
| 热像模块 | MAG160（USB 私有 Bulk 协议，160×120） |
| 麦克风 | 板载 ES8389（I2C0 SDA=IO0/SCL=IO1，I2S BCLK=IO3/LRC=IO4/DOUT=IO6，PA_CTRL=IO7） |
| 摄像头 | 板载 DVP 18pin 座（OV2640，SCCB 与 ES8389 共用 I2C0；D0-D7=IO46-IO53，PCLK=IO54，VSYNC=IO56，DE=IO57，RESET=IO60；PWDN/XCLK 未接） |
| TF 卡 | SDMMC：CLK=IO24、CMD=IO25、D0=IO20、D1=IO21、D2=IO22、D3=IO23 |
| 链路/执行 | S31 UART1 TX=IO38 / RX=IO13；F103 PA10/PA9；继电器 IN=PB5（低吸合）、负载开关 EN=PB6（高=通）、到站传感器 PB7；S31 总负载/深睡监督 IO12 |
| 显示/运动 | STM32 驱动 2.8" ILI9341 SPI 屏、按键、蜂鸣器、电机/编码器（默认 `ENABLE_MOTION_DRIVE=0`） |

> 引脚以 `01-host-esp32s31/main/boards/cb_v1_1/board_pins.h`、`02-slave-stm32f103/User/board_pins.h` 与 `WIRING.md` 为准。

## 3. 功能三态

### 已实现（有编译、单测、自动化或实测证据）

| 项 | 证据 |
|---|---|
| 双端共享契约与主机单元测试 | `00-shared/test/` 10 个测试文件；README 记录 734 项断言通过；`docs/evidence/*/host-tests.log` |
| 双端逻辑一致性检查 | `tools/logic_check.py`；README 记录 35/35 一致 |
| ESP32 整机固件编译并真机启动 | `release/BUILD.md`；提交记录“8 模块初始化 OK”；`docs/evidence/app/` 日志（热像、麦克风、FFC 等） |
| MAG160 热像采集与热点判定链路 | `app_thermal.c` + `app_hotspot`（判据在 `judge/judge.c`）；`docs/evidence/02/longrun-10min-pass.log`、`thermal-stats.log`、`thermal-diag.log` |
| 板载 ES8389 麦克风采集（最新提交实测） | 提交 `1715ca0`：`i2c_master_bus_add_device` 修复后 rms 92~2095，录音链路打通 |
| STM32F103 固件编译 | README 记录 ARMCC 5.06 / ARMGCC 路径均 0 error；`docs/evidence/07/f103-build.log` |
| 检验网站编解码与演示模式自测 | `03-web-verify/src/selftest.js`、`selftest.log`；README 记录 67 项 + 9 项通过 |
| 板载外设引脚修正（摄像头改回板载 DVP、TF 卡 D0-D3 纠正、I2C0 共用） | 提交 `1715ca0`（2026-12-08，已实机验证麦克风与 I2C 扫描） |
| 摄像头 DVP/SCCB 驱动与诊断 | `cam_sccb.c` 硬件 I2C + 位bang 回退、`sccb_scan_bus()`；`docs/evidence/16/dvp-matrix.log`、`cam-p1.log` |

### 部分实现（缺哪一步）

| 项 | 现状 | 缺口 |
|---|---|---|
| OV2640 摄像头抓图/识别 | 驱动、引脚、SCCB 诊断已就绪；最新实测 I2C 总线只扫到 ES8389(0x10)，0x30/0x3C/0x21 无应答 | **模组未插入**，未验证抓帧与元素识别 |
| TF 卡存储 | 引脚已按官方例程修正（CLK24/CMD25/D0-D3 20-23）；曾因 A0/A1 地址位错误挂载失败 | 未插卡测试挂载/文件读写 |
| NVS 配置持久化 | 契约定义了 `cfg/map/cal/lock/logseq` 命名空间与键 | 代码中 NVS 存储层仍未接入（阈值/锁定/命令词/ WiFi 配置掉电丢失） |
| 元件地图 TF 存储 | `element_map.c` 解析实现存在 | 识别 HAL 未绑定与 TF 读写未接通，当前降级为静态区域查表 `app_calib.c` |
| 语音识别/播报接入 | 语音判分/合成代码与 `audio_sim_inject` 存在 | 真实 ASR/TTS/多网络音频源未接入，当前为占位信号；`audio_sim_inject` 无调用者 |
| 执行端（继电器/屏幕/按键/电机/保护）在 F103 上 | 代码编译通过，有单测与逻辑一致性检查 | **未完成 F103 实机接线与联调**；`ENABLE_MOTION_DRIVE` 默认关闭 |
| Arduino 骨架 | 逻辑验证 23 项过 | 未用 arduino-cli 实际编译 |
| 4.5 Mbps 串口长线可靠性 | 双向心跳/坏帧计数已实现 | 长线误码、F103 500ms watchdog 自主断电未做硬件验证 |

### 计划中 / 待验证

- MAG160 帧内温度 130℃ 异常的物理原因排查与可信温度标定。
- OV2640 PID 确认与抓帧、DVP 采集、元素识别联调。
- `04-phase2-iot/`（二期物联网）目前只有空占位目录。
- 双端状态机整机联调、F103 自主断电 watchdog、继电器实际动作验收。

## 4. 软件架构与目录映射（0 移动）

| 分类 | 现有路径 |
|---|---|
| firmware | `01-host-esp32s31/`（ESP-IDF 主机）、`02-slave-stm32f103/`（Keil 从机）、`06-arduino-skeleton/` |
| components / shared | `00-shared/`（契约、事件总线、链路协议、单测、串口工具）、`managed_components/`（esp_codec_dev、cmake_utilities、usb） |
| web | `03-web-verify/`（检验网站与 mock 设备） |
| tests | `00-shared/test/`、`09-build/`（selftest/smoke/longrun/app-full 等自测工程） |
| scripts / 构建 | `09-build/*.ps1`、`tools/`、根目录 `*.bat`、`一键脚本/` |
| docs | `docs/`（evidence、word、提示词、使用说明书、一期交付总览）、`README.md`、`WIRING.md`、`接线表-最终版.md`、`项目总起大纲.md`、`docs/STATUS.md`、`docs/SECURITY_AND_PORTABILITY.md` |
| build_logs / evidence | `docs/evidence/`、`release/BUILD.md` |
| archive / 二期占位 | `04-phase2-iot/` |

主机软件模块（`01-host-esp32s31/main/`）：`main.cpp` 装配 8 模块；`link/` UART 链路、`thermal/` MAG160 测温、`judge/` 判定、`protect/` 断电保护、`audio/` 音频、`recog/` 识别与摄像头、`app/` 主状态机、`tools/calib/` 标定工具。

## 5. 环境、构建、烧录

- ESP32：ESP-IDF v6.1（`esp32s31` preview；`idf.py --preview set-target esp32s31`，之后 `idf.py build`）；工程在纯 ASCII 路径；`idf.py` 依赖 `managed_components/`（已随仓库提交）。
- STM32：Keil MDK5（ARMCC 5.06）打开 `02-slave-stm32f103/thermal_guard_f103.uvprojx`，或 `09-build/build_f103.ps1`（依赖本机 Keil/SPL 路径，文档已改为占位符）；也可用 ARM GCC 工具链按 README。
- 烧录：`一键脚本/01-编译全部固件.bat`、`04-烧录ESP32主程序.bat`、`05-烧录STM32显示板.bat`、`07-看ESP32运行日志.bat`；或 `09-build/flash_and_log.ps1`。默认 COM 口以自己设备为准。
- 测试：`跑主机单测.bat`、`09-build/run_host_tests.ps1`、`tools/logic_check.py`、`03-web-verify/src/selftest.js`。

## 6. 配置与注意

- 阈值/防护常量：`00-shared/include/contract.h`（报警 70℃/3s、断电 90℃ 连续 2 帧、链路超时 2s、急停 ≤200ms 等）。
- NVS 命名空间与键：`cfg`（thr_warn/thr_cut/wifi_ssid/wifi_pass/api_url/api_key/cmdwords）、`map`、`cal`、`lock`、`logseq`；**当前 NVS 层未接入代码，写入后不会掉电保存**。
- 继电器/负载：PB5 低吸合、PB6 高=通，上电默认断开；恢复按键/复位后 ≥70℃ 拒闭；语音高危命令（闭合继电器/关机）需二次确认。
- 语音命令词 13 条定义在 `contract.h`，默认文本见 `kVoiceCmdDefaultText`。

## 7. 已知问题（含文档与代码不一致处）

1. **README 滞后于最新提交**：README 验证表仍写“摄像头 P1 迁移”，而 `1715ca0` 已推翻 P1 方案、改回板载 DVP 座并修正 TF 卡/麦克风引脚；请以 `board_pins.h`、`WIRING.md` 和该提交为准（README 已加提示链接到本文）。
2. README 开头“STM32 施工地 `<桌面目录>/MAG160`”与“自验证通过后可直接 git push（用户长期授权 2026-12-03）”为历史表述：路径已占位化，推送规则已改为“每次确认后再推送”。
3. README 文档表中的 `docs/用说明书.md` 为笔误，实际是 `docs/使用说明书.md`。
4. `02-slave-stm32f103/thermal_guard_f103.uvprojx` 的 IncludePath 硬编码了本机绝对路径（见 `docs/SECURITY_AND_PORTABILITY.md`），克隆到别处需在 Keil 中改 IncludePath。
5. `master` 分支落后于 `main`（未处理，保持原样）；`docs/evidence/app/app-full-20261205-195855.log` 为 0 字节。
6. 仓库未声明 LICENSE。
7. 排错记录（原文）：配置阶段 git describe 挂起用 `IDF_SKIP_CHECK_SUBMODULES=1`/`-DPYTHON_DEPS_CHECKED=1`；中文 Windows 下 `.bat` 需纯 ASCII；函数内 `static const` 大数组会打爆 AC5 栈（自动变量）。以《项目总起大纲》§17 与 `交接说明` 为准（本仓库对应内容在 `docs/` 与提交记录中）。

## 8. 本次验证

- 仅改 Markdown 文档，未改代码/脚本/工程文件，无需重新编译。
- 已扫描并占位化 Markdown 中的本机绝对路径与用户名；脚本/工程/IDE 配置中的本地路径保留原样并在安全文档中登记。
- 主机单测/固件编译/硬件联调未在本次重新执行；硬件验收未执行。

## 9. 移动对照表与回滚

- 移动对照表：无（所有编号目录、契约与脚本保持原路径）。
- 回滚：`git revert <提交号>`；不改写历史、不改 `master` 与 `gh-pages`。
