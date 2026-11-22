#pragma once
#include <Arduino.h>

// Log level: 0=off, 1=error, 2=warn, 3=info (default), 4=debug.
// Define PODTUBE_LOG_LEVEL in platformio.ini build_flags to silence or
// expand the output. INFO is the default so boot/UI milestones are visible.
#ifndef PODTUBE_LOG_LEVEL
#define PODTUBE_LOG_LEVEL 3
#endif

#if PODTUBE_LOG_LEVEL >= 3
#define LOGI(...) do { Serial.printf("[I] " __VA_ARGS__); Serial.println(); } while(0)
#else
#define LOGI(...) do {} while(0)
#endif

#if PODTUBE_LOG_LEVEL >= 2
#define LOGW(...) do { Serial.printf("[W] " __VA_ARGS__); Serial.println(); } while(0)
#else
#define LOGW(...) do {} while(0)
#endif

#if PODTUBE_LOG_LEVEL >= 1
#define LOGE(...) do { Serial.printf("[E] " __VA_ARGS__); Serial.println(); } while(0)
#else
#define LOGE(...) do {} while(0)
#endif

#if PODTUBE_LOG_LEVEL >= 4
#define LOGD(...) do { Serial.printf("[D] " __VA_ARGS__); Serial.println(); } while(0)
#else
#define LOGD(...) do {} while(0)
#endif
