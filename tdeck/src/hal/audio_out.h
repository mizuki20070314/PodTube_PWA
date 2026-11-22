#pragma once
#include <Arduino.h>
#include <cstddef>

namespace audio_out {
// Configure I2S (pins from board.h) at the given sample rate, mono 16-bit.
bool begin(uint32_t rate);
void stop();
// Blocking write of n 16-bit PCM samples (mono), with software volume applied
// in place (samples are scaled in place).
size_t write(int16_t* samples, size_t n);
void setVolume(uint8_t vol0_100);
uint8_t volume();
// Test tone.
void beep(uint32_t freq_hz, uint32_t duration_ms);
// Constant DMA depth in samples (steady-state output latency).
size_t dmaDepthSamples();
// Estimate of queued-but-not-yet-played samples (= DMA depth, since the
// channel is kept fed with silence while paused/underrun).
size_t queuedLatencySamples();
bool isRunning();
}