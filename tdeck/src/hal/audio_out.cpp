#include "audio_out.h"
#include "board.h"
#include <driver/i2s_std.h>
#include <Arduino.h>
#include <math.h>

namespace {
i2s_chan_handle_t tx_chan = nullptr;
uint32_t g_rate = 22050;
uint8_t g_vol = 60;
bool g_running = false;
size_t g_total_written = 0;

constexpr int DMA_DESC_NUM = 4;
constexpr int DMA_FRAME_NUM = 256; // frames per descriptor
} // namespace

namespace audio_out {

bool begin(uint32_t rate) {
    stop();
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = DMA_DESC_NUM;
    chan_cfg.dma_frame_num = DMA_FRAME_NUM;
    if (i2s_new_channel(&chan_cfg, &tx_chan, nullptr) != ESP_OK) return false;

    i2s_std_config_t std_cfg = {};
    std_cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    std_cfg.slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    std_cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    std_cfg.gpio_cfg.bclk = (gpio_num_t)board::I2S_BCK;
    std_cfg.gpio_cfg.ws = (gpio_num_t)board::I2S_WS;
    std_cfg.gpio_cfg.dout = (gpio_num_t)board::I2S_DOUT;
    std_cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
    std_cfg.gpio_cfg.invert_flags.mclk_inv = false;
    std_cfg.gpio_cfg.invert_flags.bclk_inv = false;
    std_cfg.gpio_cfg.invert_flags.ws_inv = false;

    if (i2s_channel_init_std_mode(tx_chan, &std_cfg) != ESP_OK) {
        i2s_del_channel(tx_chan); tx_chan = nullptr; return false;
    }
    if (i2s_channel_enable(tx_chan) != ESP_OK) {
        i2s_del_channel(tx_chan); tx_chan = nullptr; return false;
    }
    g_rate = rate;
    g_running = true;
    g_total_written = 0;
    return true;
}

void stop() {
    if (g_running && tx_chan) {
        i2s_channel_disable(tx_chan);
        i2s_del_channel(tx_chan);
        tx_chan = nullptr;
        g_running = false;
    }
}

size_t write(int16_t* samples, size_t n) {
    if (!g_running || !samples || n == 0) return 0;
    float gain = g_vol / 100.0f;
    // scale in place, in chunks
    size_t i = 0;
    while (i < n) {
        size_t chunk = (n - i > 512) ? 512 : (n - i);
        for (size_t k = 0; k < chunk; k++) {
            int32_t v = (int32_t)(samples[i + k] * gain);
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            samples[i + k] = (int16_t)v;
        }
        i += chunk;
    }
    // write to I2S
    size_t written = 0;
    size_t bytes = n * sizeof(int16_t);
    size_t off = 0;
    while (off < bytes) {
        size_t chunk = (bytes - off > 1024) ? 1024 : (bytes - off);
        size_t w = 0;
        esp_err_t r = i2s_channel_write(tx_chan, (const void*)((uint8_t*)samples + off), chunk, &w, 1000);
        if (r != ESP_OK) break;
        written += w / sizeof(int16_t);
        off += w;
        if (w == 0) break;
    }
    g_total_written += written;
    return written;
}

void setVolume(uint8_t v) {
    if (v > 100) v = 100;
    g_vol = v;
}
uint8_t volume() { return g_vol; }

void beep(uint32_t freq_hz, uint32_t duration_ms) {
    if (!g_running) {
        if (!begin(g_rate)) return;
    }
    size_t n = (size_t)g_rate * duration_ms / 1000;
    if (n == 0) n = 1;
    int16_t* buf = (int16_t*)ps_malloc(n * sizeof(int16_t));
    if (!buf) buf = (int16_t*)malloc(n * sizeof(int16_t));
    if (!buf) return;
    for (size_t i = 0; i < n; ++i) {
        float phase = 2.0f * 3.14159265f * freq_hz * i / g_rate;
        buf[i] = (int16_t)(sinf(phase) * 8000.0f);
    }
    uint8_t saved = g_vol;
    g_vol = 60;
    write(buf, n);
    g_vol = saved;
    free(buf);
}

size_t dmaDepthSamples() {
    return (size_t)DMA_DESC_NUM * (size_t)DMA_FRAME_NUM;
}

size_t queuedLatencySamples() {
    return dmaDepthSamples();
}

bool isRunning() { return g_running; }

} // namespace audio_out