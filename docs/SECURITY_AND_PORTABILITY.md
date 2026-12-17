# 安全、隐私与可移植性说明

> 更新：2026-12-17。范围：默认分支当前文件；未做历史提交逐字节扫描。

## 1. 密钥与凭据

- `00-shared/include/contract.h` 的 WiFi SSID/密码、API Key 等只定义 NVS 键名，**没有硬编码值**。
- 抽查 Markdown 文档未发现真实 API Key、WiFi 密码或令牌。
- 不要将真实 WiFi 密码/Key 写入“项目总起大纲.md”、提示词、日志或 Issue。

## 2. 本地绝对路径（已在 Markdown 中占位化）

本次已将 `*.md` 中的 `<用户目录>/...`、`<ESP-IDF 根目录>/...`、`<ESP-IDF 安装目录>/...`、`<Keil 安装目录>/...`、`<用户目录>/...`、`<ESP-IDF 根目录>/...` 替换为 `<用户目录>`、`<工程根目录>`、`<ESP-IDF 根目录>`、`<ESP-IDF 工具目录>`、`<Keil 安装目录>` 等占位符；未改脚本与工程文件。

### 仍含本地绝对路径、功能性依赖本机的文件（保留原样，未改）

| 文件 | 用途 |
|---|---|
| `01-host-esp32s31/.vscode/settings.json`、`c_cpp_properties.json`、`tasks.json` | VS Code 本机配置（`idf.port=COM8`、IDF 路径） |
| `02-slave-stm32f103/thermal_guard_f103.uvprojx` | Keil 工程，IncludePath 硬编码桌面工程路径 |
| `09-build/build_module.ps1`、`build_f103.ps1`、`flash_and_log.ps1`、`flash_smoke08.ps1` | 本机构建/烧录脚本（默认 ASCII 暂存目录、Keil/IDF 路径） |
| `00-shared/tools/serial/*.bat`、`一键脚本/*.bat`、`tools/*.py`、根目录 `*.bat` | 双击入口/生成脚本，含本机路径或 COM 口 |
| `09-build/make_guide_docx.py`、`verify_docx.py` 等 | 生成 Word 的本机脚本 |

**可移植性影响**：其他人克隆后需要把上述路径改成自己的环境，或使用系统环境变量；Keil 工程需要手动修 IncludePath。因这些改动可能影响你本机现有构建流程，且缺少 Keil/IDF 环境验证，本次未改代码/脚本；建议后续单独做“可移植性清理”并验证。

## 3. 隐私

- 文档中的设备 MAC/局域网 IP 如出现，建议打码；`COM8` 等串口名无隐私风险。
- `docs/evidence/` 下日志是调试证据，保留原样；若日志含本机路径，公开前可按需脱敏（本次未改 evidence 原文）。

## 4. 仓库/权限与流程

- 所有改动只在文档分支 `organize/docs`，不改 `main`/`master`；历史与分支未删除、未重写。
- 建议后续在 GitHub 仓库设置中开启 Secret Scanning；当前未发现需立即轮换的密钥。

## 5. 许可证

- 仓库当前未声明 LICENSE；第三方 `esp_codec_dev`（Apache-2.0）、`usb`（Apache-2.0）、`cmake_utilities` 保留各自许可。若统一补 MIT 需所有者确认后再提交。
