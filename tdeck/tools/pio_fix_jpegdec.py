import os

Import("env")

# JPEGDEC 1.8.5 ships three ESP32-S3 assembly files (src/s3_simd_*.S). The C side uses
# them only when jpeg.inl builds with ESP32S3_SIMD: no -DNO_SIMD, and dsps_fft2r_platform.h
# found on the include path. Those .S files include that esp-dsp header and the xtensa
# core config, which the Arduino framework ships in its esp32s3-libs package but does not
# put on the assembler's include path. This script adds those two directories to the
# assembler flags only.
#
# This script never deletes library files. The shared .pio/libdeps copy must stay intact:
# removing the .S files there broke every later link (undefined s3_ycbcr_convert_*).
#
# Default (no -DNO_SIMD): jpeg.inl uses the ESP32-S3 colour converter (ESP32S3_SIMD), which
# needs the esp-dsp header above on the C side (the framework puts it on the C include path)
# and on the assembler side (added here). -DNO_SIMD (platformio.ini build_flags, for a
# scalar-only build): jpeg.inl builds the scalar decoder, and the .S files compile to
# nothing because their body is guarded by !NO_SIMD. The define is repeated for the
# assembler here, so that does not depend on which flags reach it.

def _build_flags():
    flags = env.GetProjectOption("build_flags", [])
    if isinstance(flags, str):
        flags = flags.split()
    return " ".join(flags)

def _libs_dir():
    # The framework package is resolved by the platform; $FRAMEWORK_DIR is not set yet.
    fw = env.PioPlatform().get_package_dir("framework-arduinoespressif32")
    return os.path.join(os.path.dirname(fw), "framework-arduinoespressif32-esp32s3-libs")

SIMD_FILES = ("s3_simd_420.S", "s3_simd_444.S", "s3_simd_dequant.S")
libdeps = os.path.join(env.subst("$PROJECT_DIR"), ".pio", "libdeps")

# The include directories are needed in both modes: s3_simd_dequant.S includes
# dsps_fft2r_platform.h without the NO_SIMD guard that the other two files have.
libs_dir = _libs_dir()
fft_inc = os.path.join(libs_dir, "include", "espressif__esp-dsp", "modules", "fft", "include")
xtensa_inc = os.path.join(libs_dir, "include", "xtensa", "esp32s3", "include")
if os.path.isdir(fft_inc) and os.path.isdir(xtensa_inc):
    env.Append(ASPPFLAGS=["-I", fft_inc, "-I", xtensa_inc])
else:
    print("pio_fix_jpegdec: esp-dsp / xtensa include dirs not found under", libs_dir)

if "-DNO_SIMD" in _build_flags():
    env.Append(ASPPFLAGS=["-DNO_SIMD"])
    print("pio_fix_jpegdec: NO_SIMD, JPEGDEC scalar decoder (assembler flags: -DNO_SIMD)")
else:
    print("pio_fix_jpegdec: JPEGDEC ESP32-S3 SIMD colour converter enabled")

for root, dirs, files in os.walk(libdeps):
    if os.path.basename(root) != "JPEGDEC":
        continue
    missing = [n for n in SIMD_FILES if not os.path.exists(os.path.join(root, "src", n))]
    if missing:
        print("pio_fix_jpegdec: WARNING missing", missing,
              "in", os.path.join(root, "src"),
              "- reinstall JPEGDEC (delete the JPEGDEC folder and build again) or the SIMD link fails")
