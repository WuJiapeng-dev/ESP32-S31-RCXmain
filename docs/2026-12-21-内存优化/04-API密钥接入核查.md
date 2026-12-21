# 四、API 密钥接入核查

> 生成日期：2026-12-21
> 核查方式：源码调用链追踪 + 网页界面核查

## 4.1 结论

API 密钥功能**完全没碰**，原有接入方式继续可用。

## 4.2 调用链

```
网页发送 JSON
  {"cmd":"apikey","key":"sk-...","voice":"stella"}
        ↓
ws_server.c 解析 cmd = apikey
        ↓
app_config_set_voice(key, voice)
        ↓
写入 NVS（掉电保存）
        ↓
重启后生效
```

设备返回：`api key saved, reboot to apply`。

## 4.3 NVS 掉电保存覆盖范围

已确认 `app_config` 覆盖以下配置项，断电不丢失：

| 配置项 | 说明 |
|---|---|
| `ssid` / `pass` | WiFi 路由器名称与密码 |
| `api_key` | 云端大模型密钥 |
| `tts_voice` | 语音音色 |
| 阈值 | 过热报警 / 断电阈值，开机载入 `judge_set_config` |
| `locked` | 脱扣锁定状态 |

## 4.4 网页操作方式

网页**没有专门的 API 密钥输入框**，需要通过「命令台」页签的**原始 JSON 发送框**输入：

```json
{"cmd":"apikey","key":"sk-你的密钥","voice":"stella"}
```

发送成功后设备返回 `api key saved, reboot to apply`，重启设备即可生效。

## 4.5 本章要点

1. API 密钥链路（`ws_server` → `app_config_set_voice` → NVS）未做任何改动。
2. 密钥连同 WiFi、阈值、锁定状态一起存 NVS，掉电保存。
3. 网页无专用输入框，走「命令台」原始 JSON 框发送。
