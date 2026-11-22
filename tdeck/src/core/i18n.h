#pragma once
#include <Arduino.h>
#include <string>

namespace i18n {
enum Lang { LANG_JA, LANG_EN };

// Key enum generated from core/strings.inc (X-macro).
enum Key {
#define X(k, ja, en) k,
#include "strings.inc"
#undef X
  K_COUNT
};

void init();
void setLang(Lang l);
Lang lang();
const char* tr(Key k);
// Runtime extensibility for other modules.
int registerKey(const char* name, const char* ja, const char* en);
const char* tr(int id);
const char* tr(const char* name);
} // namespace i18n