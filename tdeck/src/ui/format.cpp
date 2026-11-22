#include "ui/format.h"

#include <cstdio>

namespace ui { namespace fmt {

std::string khz(int hz) {
    if (hz < 0) hz = 0;
    const int whole = hz / 1000;
    const int frac = hz % 1000;
    char buf[32];
    if (frac == 0) {
        snprintf(buf, sizeof(buf), "%d kHz", whole);
        return buf;
    }
    char digits[4];
    snprintf(digits, sizeof(digits), "%03d", frac);
    int n = 3;
    while (n > 0 && digits[n - 1] == '0') --n;
    digits[n] = '\0';
    snprintf(buf, sizeof(buf), "%d.%s kHz", whole, digits);
    return buf;
}

std::string percent(int v, int max) {
    if (max <= 0) return "0%";
    if (v < 0) v = 0;
    if (v > max) v = max;
    // Round half up: v * 100 / max, computed in integers.
    const int p = (v * 100 + max / 2) / max;
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", p);
    return buf;
}

std::string fps(int f) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%d fps", f);
    return buf;
}

int roundPercent5(int pct) {
    // Nearest multiple of 5 (no ties: pct is an integer, the midpoints are not).
    int p = ((pct + 2) / 5) * 5;
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    return p;
}

std::string batteryText(int pct) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", roundPercent5(pct));
    return buf;
}

}} // namespace ui::fmt
