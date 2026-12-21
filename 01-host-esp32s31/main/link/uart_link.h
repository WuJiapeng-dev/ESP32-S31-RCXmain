/**
 * @file uart_link.h
 * @brief 模块 08 · 3.8 S31 端硬件 UART 链路驱动（GpioLink）—— 头文件
 *
 * 契约：00-shared/include/link_proto.h（帧）+ contract.h（数据）+ event_bus.h（事件）
 *
 * 【本模块引脚落值（§17 Final-2026-12-05）】
 *   UART 外设 : UART1（经 GPIO 矩阵落到 P1 排针）
 *   TX        : GPIO38  → F103 PA10 (USART1_RX)
 *   RX        : GPIO13  ← F103 PA9  (USART1_TX)，IO13 装 10K 上拉到 3.3V
 *   波特率    : 4.5 Mbps 8N1（>20 cm 走线降 3 Mbps）
 *   DMA       : TX/RX 均 DMA（ESP-IDF uart_driver_install + ring buffer）
 *   位 bang 退路（默认关，BOARD_LINK_BITBANG=0）：CLK/DATA/READY 三线，另行编排
 *
 * 【职责】
 *   - 发送：命令帧/状态帧；命令帧 seq+ack 200ms 超时重发×3；
 *   - 接收：2 KB 环形缓冲 + 断帧状态机（魔数同步/len/type/CRC 校验），坏帧丢弃并计数；
 *   - 图像只走 disp/ SPI 行流，UART 不再接收或发送热像/可见光整帧。
 *
 * @note 类名遵循 §10「每模块一个类」：GpioLink。
 */
#ifndef UART_LINK_H
#define UART_LINK_H

#include <cstdint>
#include <cstddef>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "hal/uart_types.h"

#include "contract.h"
#include "link_proto.h"
#include "event_bus.h"

/** UART 只传短帧；priority 保留在队列条目中以兼容既有统计/调试。 */
enum class LinkPriority : uint8_t {
    kStatus = 2,
    kCommand = 3,
};

/** 最大载荷为 8 字节状态帧，队列内联保存，不再逐帧 malloc/free。 */
struct LinkTxItem {
    LinkPriority priority;
    uint8_t type;
    uint16_t payload_len;
    uint8_t payload[sizeof(link_status_payload_t)];
};

/** 链路统计（状态帧/日志上报用） */
struct LinkStats {
    uint32_t tx_frames;
    uint32_t tx_bytes;
    uint32_t rx_frames;
    uint32_t rx_crc_errors;
    uint32_t rx_len_errors;
    uint32_t rx_type_errors;
    uint32_t tx_dropped_thermal;   // 队列满丢最旧热像帧计数
    uint32_t cmd_ack_timeouts;     // 命令帧重传耗尽次数
    uint32_t cmd_resent;           // 命令帧重发次数
    uint32_t ring_overflow;        // 接收流缓冲溢出
    uint32_t last_rx_ms;
};

/**
 * @brief S31 端 UART 链路对象（单例）
 *
 * 生命周期：Initialize() → Start() → ... → Stop() → Deinitialize()
 * 事件：收到 F103 命令帧 → Schedule(EVT_CMD_RX)；ack 超时耗尽 → Schedule(EVT_LINK_FAULT)
 */
class GpioLink {
public:
    static GpioLink &GetInstance();

    GpioLink(const GpioLink &) = delete;
    GpioLink &operator=(const GpioLink &) = delete;

    /** @brief 初始化 UART1 + DMA + 队列（不启动任务） */
    esp_err_t Initialize();

    /** @brief 启动单一收发任务（4096 字节栈） */
    esp_err_t Start();

    /** @brief 停止任务并释放 UART */
    esp_err_t Stop();

    /** @brief 发送状态帧（§11.1 8 B，1 Hz） */
    esp_err_t SendStatus(uint8_t state, float t_max, uint8_t station,
                         uint8_t relay, uint8_t motor_pwr);

    /**
     * @brief 发送命令帧并等待 ack
     * @param cmd  cmd 1–12（§11.1）
     * @param arg  参数
     * @param seq  序号（1–255 循环）
     * @param ack_timeout_ms 0 = 使用默认 200ms×3 重传策略；>0 = 单次等待
     */
    esp_err_t SendCommand(uint8_t cmd, int16_t arg, uint8_t seq,
                          uint32_t ack_timeout_ms = 0);

    /** @brief 接收缓冲水位百分比（§3.8 流控；≥75% 应暂停热像投递） */
    uint8_t RxWatermarkPercent() const;

    /** @brief 取得只读统计 */
    const LinkStats &stats() const { return stats_; }

    /** @brief 最近一次有效帧接收时刻（ms），供 >2 s 无帧判故障 */
    uint32_t LastRxMs() const { return stats_.last_rx_ms; }

    /** @brief 已发送命令的 seq 历史（调试/单测） */
    uint8_t LastSentSeq() const { return last_sent_seq_; }

private:
    GpioLink();
    ~GpioLink() = default;

    static void LinkTask(void *arg);
    void RunIo();
    void ParseRxStream();

    esp_err_t Enqueue(LinkPriority prio, uint8_t type,
                      const uint8_t *payload, uint16_t payload_len);
    void HandleReceivedFrame(uint8_t type, const uint8_t *payload, uint16_t len);
    void WaitAck(uint8_t seq, uint32_t timeout_ms);

    bool initialized_ = false;
    bool running_ = false;
    TaskHandle_t io_task_ = nullptr;
    QueueHandle_t tx_queue_ = nullptr;
    StreamBufferHandle_t rx_stream_ = nullptr;
    SemaphoreHandle_t ack_sem_ = nullptr;

    volatile uint8_t acked_seq_ = 0;
    volatile bool acked_ok_ = false;
    volatile uint8_t last_sent_seq_ = 0;

    LinkStats stats_ = {};

    /* 短帧断帧缓冲（2 KB，PSRAM）：魔数同步 + 半帧残留 */
    uint8_t *rx_frame_buf_ = nullptr;
    size_t rx_frame_len_ = 0;
};

/* 便捷访问 */
inline GpioLink &Link() { return GpioLink::GetInstance(); }

#endif  // UART_LINK_H
