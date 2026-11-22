"""Generate ADPCM test vectors from audioop for native C++ test."""
import os, struct, warnings, math
warnings.filterwarnings("ignore", category=DeprecationWarning)
import audioop

OUT = os.path.join(os.path.dirname(__file__), "..", "test", "native", "fixtures", "adpcm_vectors.h")
os.makedirs(os.path.dirname(OUT), exist_ok=True)

# 2000-sample PCM signal: sine sweep + noise
N = 2000
pcm = []
for i in range(N):
    f = 200 + (i / N) * 1800
    v = 0.6 * math.sin(2 * math.pi * f * i / 22050) + 0.15 * ((i * 9973) % 1000 / 1000.0 - 0.5)
    pcm.append(int(max(-32767, min(32767, v * 32767))))

pcm_bytes = struct.pack("<%dh" % N, *pcm)

# continuous encode
adpcm_bytes, state = audioop.lin2adpcm(pcm_bytes, 2, (0, 0))
# decode back
decoded_bytes, _ = audioop.adpcm2lin(adpcm_bytes, 2, (0, 0))
decoded = list(struct.unpack("<%dh" % (len(decoded_bytes)//2), decoded_bytes))

# per-chunk: 100ms blocks (block_samples even)
rate = 22050
block_samples = 100  # even, for test chunks
block_bytes = block_samples * 2
chunks = []
st = (0, 0)
for off in range(0, N, block_samples):
    sl = pcm[off:off+block_samples]
    if len(sl) < block_samples:
        # pad? skip last partial
        break
    b = struct.pack("<%dh" % len(sl), *sl)
    ad, nst = audioop.lin2adpcm(b, 2, st)
    # embedded state is st (before)
    chunks.append((st, ad, len(sl)))
    st = nst

def hex_bytes(b):
    return ", ".join("0x%02x" % x for x in b)

with open(OUT, "w") as f:
    f.write("#pragma once\n#include <cstdint>\n#include <cstddef>\n\n")
    f.write("static const int ADPCM_N = %d;\n" % N)
    f.write("static const int ADPCM_RATE = %d;\n" % rate)
    f.write("static const int ADPCM_BLOCK_SAMPLES = %d;\n" % block_samples)
    f.write("static const int16_t adpcm_pcm[%d] = {\n" % N)
    f.write(", ".join(str(x) for x in pcm) + "\n};\n\n")
    f.write("static const unsigned char adpcm_bytes[] = {\n")
    f.write(hex_bytes(adpcm_bytes) + "\n};\n")
    f.write("static const size_t adpcm_nbytes = %d;\n\n" % len(adpcm_bytes))
    f.write("static const int16_t adpcm_decoded[%d] = {\n" % len(decoded))
    f.write(", ".join(str(x) for x in decoded) + "\n};\n\n")
    # chunks
    f.write("static const int ADPCM_NCHUNKS = %d;\n" % len(chunks))
    # arrays for chunk data
    # flatten adpcm chunk bytes
    allchunk = bytearray()
    offsets = []
    for st, ad, ns in chunks:
        offsets.append((len(allchunk), len(ad), st[0], st[1], ns))
        allchunk += ad
    f.write("static const unsigned char adpcm_chunk_bytes[] = {\n")
    f.write(hex_bytes(allchunk) + "\n};\n")
    f.write("static const size_t adpcm_chunk_offsets[%d] = {\n" % len(chunks))
    f.write(", ".join(str(o[0]) for o in offsets) + "\n};\n")
    f.write("static const size_t adpcm_chunk_lens[%d] = {\n" % len(chunks))
    f.write(", ".join(str(o[1]) for o in offsets) + "\n};\n")
    f.write("static const int16_t adpcm_chunk_pred[%d] = {\n" % len(chunks))
    f.write(", ".join(str(o[2]) for o in offsets) + "\n};\n")
    f.write("static const unsigned char adpcm_chunk_index[%d] = {\n" % len(chunks))
    f.write(", ".join(str(o[3]) for o in offsets) + "\n};\n")
    f.write("static const int adpcm_chunk_nsamples[%d] = {\n" % len(chunks))
    f.write(", ".join(str(o[4]) for o in offsets) + "\n};\n")

print("wrote", OUT)
print("chunks", len(chunks), "block_samples", block_samples)
