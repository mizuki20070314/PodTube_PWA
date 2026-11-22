#pragma once
#include <Arduino.h>
#include <stddef.h>

namespace sdcard {
bool mount();
void unmount();
bool mounted();
// Free space in bytes (0 if not mounted).
uint64_t freeBytes();
uint64_t totalBytes();
// Locking is handled internally using display bus lock.
}