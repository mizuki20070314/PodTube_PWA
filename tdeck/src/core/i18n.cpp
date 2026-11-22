#include "core/i18n.h"
#include "core/settings.h"
#include <vector>
#include <string>

namespace {
i18n::Lang g_lang = i18n::LANG_JA;

const char* JA[i18n::K_COUNT] = {
#define X(k, ja, en) ja,
#include "strings.inc"
#undef X
};
const char* EN[i18n::K_COUNT] = {
#define X(k, ja, en) en,
#include "strings.inc"
#undef X
};

struct DynKey { std::string name; std::string ja; std::string en; };
std::vector<DynKey> g_dyn;
}

namespace i18n {
void init() {
  std::string hl = settings::hl();
  g_lang = (hl == "en") ? LANG_EN : LANG_JA;
}
void setLang(Lang l) { g_lang = l; }
Lang lang() { return g_lang; }
const char* tr(Key k) {
  if (k < 0 || k >= K_COUNT) return "";
  return (g_lang == LANG_JA) ? JA[k] : EN[k];
}
int registerKey(const char* name, const char* ja, const char* en) {
  g_dyn.push_back({name?name:"", ja?ja:"", en?en:""});
  return 1000 + (int)g_dyn.size() - 1;
}
const char* tr(int id) {
  if (id >= 1000) {
    int i = id - 1000;
    if (i >= 0 && i < (int)g_dyn.size()) {
      return (g_lang == LANG_JA) ? g_dyn[i].ja.c_str() : g_dyn[i].en.c_str();
    }
  }
  return "";
}
const char* tr(const char* name) {
  if (!name) return "";
  for (auto& d : g_dyn) if (d.name == name) return (g_lang==LANG_JA)?d.ja.c_str():d.en.c_str();
  return name;
}
} // namespace i18n