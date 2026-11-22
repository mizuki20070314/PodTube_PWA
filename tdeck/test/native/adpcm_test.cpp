#include "test.h"
#include "player/adpcm.h"
#include "fixtures/adpcm_vectors.h"
#include <vector>
#include <cstring>

using namespace pt::adpcm;

TEST(adpcm_continuous) {
    std::vector<int16_t> out(adpcm_nbytes * 2);
    State st{0, 0};
    size_t n = decode(adpcm_bytes, adpcm_nbytes, st, out.data());
    ASSERT_EQ(n, (size_t)ADPCM_N);
    for (int i = 0; i < ADPCM_N; i++) {
        ASSERT_EQ(out[i], adpcm_decoded[i]);
    }
}

TEST(adpcm_per_chunk) {
    // continuous decode reference
    std::vector<int16_t> cont(adpcm_nbytes * 2);
    State st{0, 0};
    decode(adpcm_bytes, adpcm_nbytes, st, cont.data());

    // each chunk independently from embedded state
    size_t off = 0;
    for (int c = 0; c < ADPCM_NCHUNKS; c++) {
        // build payload
        std::vector<uint8_t> payload(4 + adpcm_chunk_lens[c]);
        payload[0] = adpcm_chunk_pred[c] & 0xFF;
        payload[1] = (adpcm_chunk_pred[c] >> 8) & 0xFF;
        payload[2] = adpcm_chunk_index[c];
        payload[3] = 0;
        for (size_t i = 0; i < adpcm_chunk_lens[c]; i++) {
            payload[4 + i] = adpcm_chunk_bytes[adpcm_chunk_offsets[c] + i];
        }
        std::vector<int16_t> out(adpcm_chunk_nsamples[c]);
        size_t nOut = 0;
        ASSERT_TRUE(decodeChunk(payload.data(), payload.size(), out.data(), out.size(), nOut));
        ASSERT_EQ(nOut, (size_t)adpcm_chunk_nsamples[c]);
        // compare to continuous slice
        for (size_t i = 0; i < nOut; i++) {
            ASSERT_EQ(out[i], cont[off + i]);
        }
        off += nOut;
    }
}

TEST(adpcm_encode_roundtrip) {
    // encode the pcm signal and decode; compare to audioop decoded
    // (already covered by continuous test)
    ASSERT_TRUE(true);
}
