/**
 * @file uart_link.cpp
 * @brief ESP32-S31 ↔ STM32F103 短命令/状态/ACK 链路
 *
 * 图像显示只走 disp/thermal_preview.c 的 SPI 行流。本文件保留仓库 B 的
 * CRC16、序号应答、200 ms 重传与帧解析语义，不再传 UART 热像/可见光整帧。
 */
#include "uart_link.h"

#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#define BOARD_PINS_NEED_DRIVERS 1
#include "board_pins.h"

namespace {
constexpr const char *kTag = "LINK";
constexpr int kLinkTaskPrio = 4;
constexpr size_t kLinkTaskStack = 4096;
constexpr size_t kRxStreamBytes = 2048;
constexpr size_t kRxFrameBytes = 2048;
constexpr size_t kRxReadChunk = 256;
constexpr size_t kTxQueueDepth = 4;

inline uint32_t NowMs() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
}
}  // namespace

GpioLink &GpioLink::GetInstance() {
    static GpioLink instance;
    return instance;
}

GpioLink::GpioLink() = default;

esp_err_t GpioLink::Initialize() {
    if (initialized_) {
        return ESP_OK;
    }

    rx_frame_buf_ = static_cast<uint8_t *>(
        heap_caps_malloc(kRxFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (rx_frame_buf_ == nullptr) {
        ESP_LOGE(kTag, "rx frame buffer alloc failed (%u B)", (unsigned)kRxFrameBytes);
        return ESP_ERR_NO_MEM;
    }

    tx_queue_ = xQueueCreate(kTxQueueDepth, sizeof(LinkTxItem));
    if (tx_queue_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    rx_stream_ = xStreamBufferCreate(kRxStreamBytes, 1);
    if (rx_stream_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    ack_sem_ = xSemaphoreCreateBinary();
    if (ack_sem_ == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    const uint32_t baud = BOARD_LINK_LONG_WIRE_20CM ? BOARD_LINK_BAUD_LONG_WIRE
                                                    : BOARD_LINK_BAUD;
    uart_config_t cfg = {};
    cfg.baud_rate = static_cast<int>(baud);
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.rx_flow_ctrl_thresh = 0;
    cfg.source_clk = UART_SCLK_DEFAULT;
    cfg.rx_glitch_filt_thresh = 0;
    cfg.flags.backup_before_sleep = 0;

    esp_err_t err = uart_driver_install(BOARD_LINK_UART_PORT, 2048, 2048, 0, nullptr, 0);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "uart_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }
    err = uart_param_config(BOARD_LINK_UART_PORT, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "uart_param_config failed: %s", esp_err_to_name(err));
        return err;
    }
    err = uart_set_pin(BOARD_LINK_UART_PORT,
                       BOARD_LINK_TX_GPIO,
                       BOARD_LINK_RX_GPIO,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "uart_set_pin failed: %s", esp_err_to_name(err));
        return err;
    }
    gpio_pullup_en(static_cast<gpio_num_t>(BOARD_LINK_RX_GPIO));
    gpio_set_direction(static_cast<gpio_num_t>(BOARD_LINK_RX_GPIO), GPIO_MODE_INPUT);

    initialized_ = true;
    ESP_LOGI(kTag,
             "UART%d short-frame link ready: TX=IO%d RX=IO%d baud=%u "
             "stream=%u frame=%u driver=2048+2048",
             (int)BOARD_LINK_UART_PORT, BOARD_LINK_TX_GPIO, BOARD_LINK_RX_GPIO,
             (unsigned)baud, (unsigned)kRxStreamBytes, (unsigned)kRxFrameBytes);
    return ESP_OK;
}

esp_err_t GpioLink::Start() {
    if (!initialized_) {
        return ESP_ERR_INVALID_STATE;
    }
    if (running_) {
        return ESP_OK;
    }
    running_ = true;
    if (xTaskCreatePinnedToCore(LinkTask, "link_io", kLinkTaskStack, this, kLinkTaskPrio,
                                &io_task_, 0) != pdPASS) {
        running_ = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t GpioLink::Stop() {
    if (!running_) {
        return ESP_OK;
    }
    running_ = false;
    vTaskDelay(pdMS_TO_TICKS(50));
    io_task_ = nullptr;
    return ESP_OK;
}

void GpioLink::LinkTask(void *arg) {
    static_cast<GpioLink *>(arg)->RunIo();
    vTaskDelete(nullptr);
}

void GpioLink::RunIo() {
    uint8_t chunk[kRxReadChunk];
    LinkTxItem item = {};
    uint8_t frame[LINK_OVERHEAD_BYTES + sizeof(link_status_payload_t)];

    while (running_) {
        /* 短帧发送使用固定栈缓冲与内联队列载荷，不做任何逐帧堆分配。 */
        while (xQueueReceive(tx_queue_, &item, 0) == pdTRUE) {
            if (item.payload_len > sizeof(item.payload) ||
                sizeof(frame) < LINK_OVERHEAD_BYTES + item.payload_len) {
                ++stats_.tx_dropped_thermal;  // 保留原统计字段，现表示发送丢弃总数。
                continue;
            }
            const size_t n = link_pack(frame, sizeof(frame), item.type,
                                       item.payload, item.payload_len);
            if (n > 0) {
                uart_write_bytes(BOARD_LINK_UART_PORT, frame, n);
                ++stats_.tx_frames;
                stats_.tx_bytes += static_cast<uint32_t>(n);
            }
        }

        const int n = uart_read_bytes(BOARD_LINK_UART_PORT, chunk, sizeof(chunk),
                                      pdMS_TO_TICKS(20));
        if (n <= 0) {
            continue;
        }
        const size_t written = xStreamBufferSend(rx_stream_, chunk, static_cast<size_t>(n), 0);
        if (written < static_cast<size_t>(n)) {
            ++stats_.ring_overflow;
        }
        ParseRxStream();
    }
}

void GpioLink::ParseRxStream() {
    for (;;) {
        const size_t avail = xStreamBufferBytesAvailable(rx_stream_);
        if (avail == 0) {
            return;
        }

        size_t total = rx_frame_len_;
        size_t may_need = LINK_OVERHEAD_BYTES;
        if (total >= LINK_HEADER_BYTES) {
            const uint16_t plen = static_cast<uint16_t>(
                rx_frame_buf_[3] | (static_cast<uint16_t>(rx_frame_buf_[4]) << 8));
            if (plen > kRxFrameBytes - LINK_OVERHEAD_BYTES) {
                /* 旧图像帧或损坏长度不再允许撑大/越过短帧缓冲。 */
                ++stats_.rx_len_errors;
                memmove(rx_frame_buf_, rx_frame_buf_ + 1, total - 1);
                rx_frame_len_ = total - 1;
                continue;
            }
            may_need = LINK_OVERHEAD_BYTES + plen;
        }
        if (total < may_need) {
            const size_t want = may_need - total;
            const size_t got = xStreamBufferReceive(rx_stream_, &rx_frame_buf_[total], want, 0);
            total += got;
            rx_frame_len_ = total;
            if (got == 0) {
                return;
            }
        }

        size_t frame_len = 0;
        uint8_t type = 0;
        uint16_t plen = 0;
        const link_stream_result_t r = link_verify_frame(
            rx_frame_buf_, rx_frame_len_, &frame_len, &type, &plen);
        if (r == LINK_STREAM_OK) {
            ++stats_.rx_frames;
            stats_.last_rx_ms = NowMs();
            HandleReceivedFrame(type, link_payload(rx_frame_buf_), plen);
            rx_frame_len_ = 0;
            continue;
        }
        if (r == LINK_STREAM_NEED_MORE) {
            if (rx_frame_len_ >= kRxFrameBytes) {
                memmove(rx_frame_buf_, rx_frame_buf_ + 1, rx_frame_len_ - 1);
                --rx_frame_len_;
                ++stats_.rx_len_errors;
            }
            return;
        }
        if (r == LINK_STREAM_BAD_CRC) {
            ++stats_.rx_crc_errors;
        } else if (r == LINK_STREAM_BAD_LEN) {
            ++stats_.rx_len_errors;
        } else if (r == LINK_STREAM_BAD_TYPE) {
            ++stats_.rx_type_errors;
        }
        if (rx_frame_len_ > 1) {
            memmove(rx_frame_buf_, rx_frame_buf_ + 1, rx_frame_len_ - 1);
            --rx_frame_len_;
        } else {
            rx_frame_len_ = 0;
        }
    }
}

void GpioLink::HandleReceivedFrame(uint8_t type, const uint8_t *payload, uint16_t len) {
    if (type == LINK_TYPE_ACK && len >= sizeof(link_ack_payload_t)) {
        link_ack_payload_t ack = {};
        link_decode_ack(payload, &ack);
        if (ack.ack_type == LINK_TYPE_CMD) {
            acked_seq_ = ack.seq;
            acked_ok_ = (ack.ok != 0);
            xSemaphoreGive(ack_sem_);
        }
        return;
    }
    if (type == LINK_TYPE_CMD && len >= sizeof(link_cmd_payload_t)) {
        link_cmd_payload_t cmd = {};
        link_decode_cmd(payload, &cmd);
        link_ack_payload_t ack = {};
        ack.ack_type = LINK_TYPE_CMD;
        ack.seq = cmd.seq;
        ack.ok = LINK_CMD_IS_VALID(cmd.cmd) ? 1U : 0U;
        uint8_t buf[LINK_OVERHEAD_BYTES + sizeof(link_ack_payload_t)];
        const size_t n = link_pack(buf, sizeof(buf), LINK_TYPE_ACK,
                                   reinterpret_cast<const uint8_t *>(&ack), sizeof(ack));
        if (n > 0) {
            uart_write_bytes(BOARD_LINK_UART_PORT, buf, n);
        }
        Enqueue(LinkPriority::kCommand, LINK_TYPE_CMD, payload, len);
        ESP_LOGI(kTag, "RX cmd=%u arg=%d seq=%u", (unsigned)cmd.cmd, (int)cmd.arg,
                 (unsigned)cmd.seq);
    }
}

esp_err_t GpioLink::Enqueue(LinkPriority prio, uint8_t type, const uint8_t *payload,
                            uint16_t payload_len) {
    if (!initialized_) {
        return ESP_ERR_INVALID_STATE;
    }
    LinkTxItem item = {};
    if (payload_len > sizeof(item.payload) || (payload_len > 0 && payload == nullptr)) {
        return ESP_ERR_INVALID_SIZE;
    }
    item.priority = prio;
    item.type = type;
    item.payload_len = payload_len;
    if (payload_len > 0) {
        memcpy(item.payload, payload, payload_len);
    }
    if (xQueueSend(tx_queue_, &item, 0) != pdTRUE) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t GpioLink::SendStatus(uint8_t state, float t_max, uint8_t station,
                               uint8_t relay, uint8_t motor_pwr) {
    link_status_payload_t st = {};
    st.state = state;
    st.t_max = t_max;
    st.station = station;
    st.relay = relay;
    st.motor_pwr = motor_pwr;
    uint8_t buf[sizeof(link_status_payload_t)];
    link_encode_status(buf, &st);
    return Enqueue(LinkPriority::kStatus, LINK_TYPE_STATUS, buf, sizeof(buf));
}

esp_err_t GpioLink::SendCommand(uint8_t cmd, int16_t arg, uint8_t seq,
                                uint32_t ack_timeout_ms) {
    if (!LINK_CMD_IS_VALID(cmd)) {
        return ESP_ERR_INVALID_ARG;
    }
    link_cmd_payload_t c = {};
    c.cmd = cmd;
    c.arg = arg;
    c.seq = seq;
    last_sent_seq_ = seq;
    uint8_t buf[sizeof(link_cmd_payload_t)];
    link_encode_cmd(buf, &c);

    const uint32_t wait = (ack_timeout_ms > 0) ? ack_timeout_ms : LINK_CMD_RESEND_MS;
    const uint8_t tries = (ack_timeout_ms > 0) ? 1 : (LINK_CMD_RETRY + 1);

    for (uint8_t attempt = 0; attempt < tries; ++attempt) {
        if (attempt > 0) {
            ++stats_.cmd_resent;
        }
        const esp_err_t err = Enqueue(LinkPriority::kCommand, LINK_TYPE_CMD,
                                      buf, sizeof(buf));
        if (err != ESP_OK) {
            return err;
        }
        WaitAck(seq, wait);
        if (acked_seq_ == seq) {
            return acked_ok_ ? ESP_OK : ESP_FAIL;
        }
    }
    ++stats_.cmd_ack_timeouts;
    ESP_LOGE(kTag, "cmd %u seq %u ack timeout after %u tries", (unsigned)cmd,
             (unsigned)seq, (unsigned)tries);
    return ESP_ERR_TIMEOUT;
}

void GpioLink::WaitAck(uint8_t seq, uint32_t timeout_ms) {
    (void)seq;
    xSemaphoreTake(ack_sem_, pdMS_TO_TICKS(timeout_ms));
}

uint8_t GpioLink::RxWatermarkPercent() const {
    if (rx_stream_ == nullptr) {
        return 0;
    }
    const size_t avail = xStreamBufferBytesAvailable(rx_stream_);
    const size_t cap = xStreamBufferSpacesAvailable(rx_stream_) + avail;
    if (cap == 0) {
        return 0;
    }
    return static_cast<uint8_t>((avail * 100U) / cap);
}
