#include "player/adpcm.h"

namespace pt {
namespace adpcm {

static const int indexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const int stepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

size_t decode(const uint8_t* in, size_t nbytes, State& st, int16_t* out) {
    int predictor = st.predictor;
    int index = st.index;
    if (index < 0) index = 0;
    if (index > 88) index = 88;
    size_t n = 0;
    for (size_t i = 0; i < nbytes; i++) {
        uint8_t byte = in[i];
        for (int half = 0; half < 2; half++) {
            int code = (half == 0) ? (byte >> 4) : (byte & 0x0F);
            int step = stepTable[index];
            int diff = 0;
            if (code & 4) diff += step;
            if (code & 2) diff += step >> 1;
            if (code & 1) diff += step >> 2;
            diff += step >> 3;
            if (code & 8) predictor -= diff;
            else predictor += diff;
            if (predictor > 32767) predictor = 32767;
            if (predictor < -32768) predictor = -32768;
            index += indexTable[code];
            if (index < 0) index = 0;
            if (index > 88) index = 88;
            out[n++] = (int16_t)predictor;
        }
    }
    st.predictor = (int16_t)predictor;
    st.index = (uint8_t)index;
    return n;
}

bool decodeChunk(const uint8_t* payload, size_t len, int16_t* out, size_t maxOut, size_t& nOut) {
    if (len < 4) return false;
    int16_t predictor = (int16_t)(payload[0] | (payload[1] << 8));
    uint8_t index = payload[2];
    // reserved = payload[3]
    size_t nSamples = (len - 4) * 2;
    if (nSamples > maxOut) return false;
    State st;
    st.predictor = predictor;
    st.index = index;
    decode(payload + 4, len - 4, st, out);
    nOut = nSamples;
    return true;
}

} // namespace adpcm
} // namespace pt
