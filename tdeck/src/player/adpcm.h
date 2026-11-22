#pragma once
#include <cstddef>
#include <cstdint>

namespace pt {
namespace adpcm {

struct State {
    int16_t predictor;
    uint8_t index;
};

// Decode `nbytes` ADPCM bytes (2 samples/byte, high nibble first) into `out`.
// Returns number of samples written (2*nbytes). Updates `st`.
size_t decode(const uint8_t* in, size_t nbytes, State& st, int16_t* out);

// Decode one 'P' chunk payload: [i16 predictor][u8 index][u8 reserved][adpcm bytes...].
// Returns true on success. Sets nOut to number of samples written.
bool decodeChunk(const uint8_t* payload, size_t len, int16_t* out, size_t maxOut, size_t& nOut);

} // namespace adpcm
} // namespace pt
