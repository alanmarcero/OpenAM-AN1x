/* SPDX-License-Identifier: MPL-2.0 */
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <numeric>
#include <vector>

#ifndef OPENAN1X_PRESET_BANK
#define OPENAN1X_PRESET_BANK "presets/Alan_M_AN1x_Bank_A.syx"
#endif

namespace {

constexpr size_t kSlots = 128u;
constexpr size_t kFrameSize = 1953u;
constexpr size_t kExpectedBankSize = kSlots * kFrameSize;
constexpr size_t kNameOffset = 9u;
constexpr size_t kNameLen = 10u;

int gFails = 0;

void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", msg);
    if (!ok) ++gFails;
}

bool loadFile(const char* path, std::vector<uint8_t>& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto sz = file.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out.data()), sz));
}

bool hasValidHeaderAndTrailer(const uint8_t* frame, size_t slot) noexcept {
    return frame[0] == 0xF0u
           && frame[1] == 0x43u
           && frame[2] == 0x00u
           && frame[3] == 0x5Cu
           && frame[4] == 0x0Fu
           && frame[5] == 0x16u
           && frame[6] == 0x11u
           && frame[7] == static_cast<uint8_t>(slot)
           && frame[8] == 0x00u
           && frame[kFrameSize - 1u] == 0xF7u;
}

bool hasValidInteriorBytes(const uint8_t* frame) noexcept {
    return std::all_of(frame + 1, frame + kFrameSize - 1,
                       [](uint8_t b) noexcept { return b < 0x80u; });
}

bool hasValidChecksum(const uint8_t* frame) noexcept {
    const uint32_t sum = std::accumulate(frame + 4, frame + kFrameSize - 2, uint32_t{ 0 });
    const uint8_t expected = static_cast<uint8_t>((128u - (sum & 0x7Fu)) & 0x7Fu);
    return frame[kFrameSize - 2u] == expected;
}

bool hasValidVoiceName(const uint8_t* frame) noexcept {
    const uint8_t* begin = frame + kNameOffset;
    const uint8_t* end = begin + kNameLen;
    const bool printable = std::all_of(begin, end, [](uint8_t c) noexcept {
        return c >= 0x20u && c <= 0x7Eu;
    });
    const bool nonBlank = std::any_of(begin, end, [](uint8_t c) noexcept { return c != 0x20u; });
    return printable && nonBlank;
}

bool nameEquals(const uint8_t* frame, const char* expected10) noexcept {
    return std::memcmp(frame + kNameOffset, expected10, kNameLen) == 0;
}

} // namespace

int main(int argc, char** argv) {
    std::printf("=== OpenAM-AN1x Bundled Preset Bank Tests ===\n");
    const char* path = (argc > 1) ? argv[1] : OPENAN1X_PRESET_BANK;

    std::vector<uint8_t> data;
    const bool loaded = loadFile(path, data);
    check(loaded, "Loaded presets/Alan_M_AN1x_Bank_A.syx");
    check(data.size() == kExpectedBankSize, "Bank size is exactly 249,984 bytes (128 x 1,953 B)");
    if (!loaded || data.size() != kExpectedBankSize) return 1;

    std::array<size_t, kSlots> slots{};
    std::iota(slots.begin(), slots.end(), size_t{ 0 });

    const auto frameAt = [&](size_t slot) noexcept { return data.data() + slot * kFrameSize; };
    const bool headersOk = std::all_of(slots.begin(), slots.end(), [&](size_t s) noexcept {
        return hasValidHeaderAndTrailer(frameAt(s), s);
    });
    const bool interiorOk = std::all_of(slots.begin(), slots.end(), [&](size_t s) noexcept {
        return hasValidInteriorBytes(frameAt(s));
    });
    const bool checksumsOk = std::all_of(slots.begin(), slots.end(), [&](size_t s) noexcept {
        return hasValidChecksum(frameAt(s));
    });
    const bool namesOk = std::all_of(slots.begin(), slots.end(), [&](size_t s) noexcept {
        return hasValidVoiceName(frameAt(s));
    });

    check(headersOk, "All 128 frames match Yamaha AN1x User Voice header (F0 43 00 5C 0F 16 11 <slot> 00 ... F7)");
    check(interiorOk, "All 128 frames contain only 7-bit (< 0x80) interior bytes");
    check(checksumsOk, "All 128 frames carry valid Yamaha two's-complement checksums over bytes 4..1950");
    check(namesOk, "All 128 frames contain non-blank printable 10-char ASCII voice names at bytes 9..18");
    check(nameEquals(frameAt(0), "BA AlwsMog") && nameEquals(frameAt(127), "LD Saw 4 Y"),
          "Boundary voice names match expected slots 001 ('BA AlwsMog') and 128 ('LD Saw 4 Y')");

    std::printf("=== Summary: %s (%d failures) ===\n", gFails == 0 ? "ALL PASSED" : "FAILED", gFails);
    return gFails == 0 ? 0 : 1;
}
