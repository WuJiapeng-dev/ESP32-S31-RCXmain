/**
 * @file display.h
 * @brief 屏显状态类型定义（仅类型，不再含 ILI9341 驱动）
 *
 * 【2026-12-21 精简】原 80×60 UART 热像 + ×4 放大写屏路径（display.c）已从构建中
 * 移除：屏幕改由 spidisplay/spi_display.c 走 SPI 行流，160×120 原生 1:1 显示。
 * 本头只保留 app 层仍在使用的 display_mode_t / display_source_t / display_status_t，
 * 供 main.c 与 app.h 记录模式、继电器、温度与提示文字。
 *
 * 颜色宏与绘图 API 已随 display.c 一并停用，如需恢复旧屏显请从 Git 历史取回。
 *
 * 【纯 C，Keil AC5 兼容】
 */
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 画面来源（当前屏幕固定为 SPI 热像；可见光仅识别期间在 S31 侧使用） */
typedef enum {
    DISP_SRC_THERMAL = 0,   /* 160×120 热像（SPI 行流） */
    DISP_SRC_VISIBLE = 1,   /* 摄像头预览（识别期间，S31 侧） */
} display_source_t;

/* 屏显模式（§3.7 文字策略） */
typedef enum {
    DISP_MODE_IDLE = 0,     /* 待机：同步语音文字 */
    DISP_MODE_MONITOR = 1,  /* 监测：干净的热像界面 */
    DISP_MODE_ALARM = 2,    /* 报警：元件名 + 原因 */
    DISP_MODE_CUTOFF = 3,   /* 锁定：锁定原因 */
    DISP_MODE_DEGRADED = 4, /* 兜底：常驻降级警告 */
    DISP_MODE_RECOG = 5,    /* 识别：摄像头画面 + 元件框 + 名称 */
} display_mode_t;

/* 显示状态（由 app 层填入；实际绘制由 spi_display_set_status() 完成） */
typedef struct {
    display_mode_t mode;
    display_source_t source;
    uint8_t  link_state;      /* link_state_t */
    uint8_t  station;
    uint8_t  relay;           /* 0=断 1=合 */
    uint8_t  motor_pwr;       /* 0=断 1=通 */
    uint8_t  locked;          /* 锁定态 */
    uint8_t  ffc_ok;
    uint8_t  dock_ok;         /* 软到站确认 */
    float    t_max;           /* 最高温 ℃ */
    uint16_t hot_x;           /* 热点（热像 160×120 坐标） */
    uint16_t hot_y;
    char     line1[40];       /* 待机同步语音文字 / 元件名 */
    char     line2[40];       /* 锁定原因 / 提示 */
} display_status_t;

#ifdef __cplusplus
}
#endif

#endif /* DISPLAY_H */
