#pragma once

// 261227 2H (design animation audit §3.4): soft synthesized chime bank.
// Header-only (<cmath>/<cstddef>/<cstdint>/<cstring>). Each sound is a pre-baked
// 44.1 kHz 16-bit mono RIFF/WAVE image: Hann-windowed sine + soft 5th harmonic,
// zero at both note edges (no click). Images build on first use as function-
// local statics and stay resident while PlaySoundW(SND_MEMORY) reads them.
// ADDITIVE beside the legacy kToneTable / ::Beep fallback in sound.cpp; the
// caller runs PlaySoundW(Data(k), nullptr, SND_MEMORY|SND_SYNC|SND_NODEFAULT)
// and falls back to ::Beep when it returns FALSE. Recipes (audit §3.4, exact):
// Enable C6->E6 45+65 ms, Disable G5->E5 50+70 ms, CycleLang A5 55 ms,
// ToggleAutoSend D6 60 ms.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace emebalachat::sound_synth {

enum class SoundKind { Enable, Disable, CycleLang, ToggleAutoSend };

namespace detail {
inline constexpr std::uint32_t kSampleRate = 44100;
inline constexpr std::size_t kWavHeaderBytes = 44;
inline constexpr double kPi = 3.14159265358979323846;
// hz_b == 0 => single note; h5 = 5th-harmonic level, amp = peak of the mix.
// Equal-temperament notes (A4 = 440 Hz); row order == SoundKind order.
struct Recipe { double hz_a, ms_a, hz_b, ms_b, h5, amp; };
inline constexpr Recipe kRecipes[4] = {
    {1046.5023, 45.0, 1318.5102, 65.0, 0.12, 0.50}, // Enable:         C6 -> E6
    {783.9909, 50.0, 659.2551, 70.0, 0.12, 0.42},   // Disable:        G5 -> E5
    {880.0, 55.0, 0.0, 0.0, 0.22, 0.55},            // CycleLang:      A5
    {1174.6591, 60.0, 0.0, 0.0, 0.16, 0.46},        // ToggleAutoSend: D6
};
inline constexpr std::size_t SamplesForMs(double ms) noexcept {
    return static_cast<std::size_t>((static_cast<double>(kSampleRate) * ms + 500.0) / 1000.0);
}

// Canonical 44-byte RIFF/WAVE PCM header (little-endian host): riff_size =
// 36 + data_size, fmt_size = 16, format = 1 (PCM), 1 channel, 44100 Hz, 16-bit.
struct WavHeader {
    char riff[4]; std::uint32_t riff_size; char wave[4]; char fmt[4]; std::uint32_t fmt_size;
    std::uint16_t format, channels; std::uint32_t rate, byte_rate;
    std::uint16_t block_align, bits; char data[4]; std::uint32_t data_size;
};
static_assert(sizeof(WavHeader) == kWavHeaderBytes, "261227 2H: WAV header is 44 bytes");

template <std::size_t kSamples>
struct WavImage { std::uint8_t bytes[kWavHeaderBytes + kSamples * 2]; };
// One note: (sin f + h5 * sin 5f) * Hann, normalized, 16-bit little-endian.
inline void WriteNote(std::uint8_t* dst, std::size_t count, double hz, double h5, double amp) noexcept {
    const double span = count > 1 ? static_cast<double>(count - 1) : 1.0;
    const double norm = amp / (1.0 + h5);
    for (std::size_t i = 0; i < count; ++i) {
        const double x = static_cast<double>(i);
        const double phase = 2.0 * kPi * hz * x / static_cast<double>(kSampleRate);
        const double hann = 0.5 - 0.5 * std::cos(2.0 * kPi * x / span);
        const double s = (std::sin(phase) + h5 * std::sin(5.0 * phase)) * hann * norm;
        const std::int16_t sample = static_cast<std::int16_t>(std::lround(s * 32767.0));
        std::memcpy(dst + i * 2, &sample, 2);
    }
}

inline void Tag(char (&dst)[4], const char* src) noexcept { std::memcpy(dst, src, 4); }

template <std::size_t kSamples>
inline void BuildWav(WavImage<kSamples>& img, const Recipe& r) noexcept {
    const std::uint32_t bytes = static_cast<std::uint32_t>(kSamples * 2);
    WavHeader h{};
    Tag(h.riff, "RIFF"); h.riff_size = 36u + bytes;
    Tag(h.wave, "WAVE"); Tag(h.fmt, "fmt "); h.fmt_size = 16u;
    h.format = 1u; h.channels = 1u; h.rate = kSampleRate; h.byte_rate = kSampleRate * 2u;
    h.block_align = 2u; h.bits = 16u; Tag(h.data, "data"); h.data_size = bytes;
    std::memcpy(img.bytes, &h, sizeof(h));
    std::uint8_t* pcm = img.bytes + kWavHeaderBytes;
    const std::size_t split = r.hz_b > 0.0 ? SamplesForMs(r.ms_a) : kSamples;
    WriteNote(pcm, split, r.hz_a, r.h5, r.amp);
    if (r.hz_b > 0.0) WriteNote(pcm + split * 2, kSamples - split, r.hz_b, r.h5, r.amp);
}
// Per-note rounding: each note keeps its exact recipe length (Enable is
// 1985 + 2867 samples for 45 ms + 65 ms).
template <std::size_t kIndex>
inline constexpr std::size_t kSamplesAt = SamplesForMs(kRecipes[kIndex].ms_a) + SamplesForMs(kRecipes[kIndex].ms_b);

template <std::size_t kIndex>
inline const WavImage<kSamplesAt<kIndex>>& Image() {
    static const WavImage<kSamplesAt<kIndex>> image = [] {
        WavImage<kSamplesAt<kIndex>> out{};
        BuildWav(out, kRecipes[kIndex]);
        return out;
    }();
    return image;
}

// Resident bank: 4 WAV images, 30,608 bytes (9748 + 10628 + 4896 + 5336); the
// audit's "~12 KB" predates the exact 44.1 kHz/16-bit mono recipe lengths.
inline constexpr std::size_t kBankBytes = sizeof(WavImage<kSamplesAt<0>>) + sizeof(WavImage<kSamplesAt<1>>) +
    sizeof(WavImage<kSamplesAt<2>>) + sizeof(WavImage<kSamplesAt<3>>);
static_assert(kBankBytes == 30608, "261227 2H: resident WAV bank size pin");

struct Buffer { const void* data; std::size_t size; };
inline Buffer BufferFor(SoundKind kind) noexcept {
    switch (kind) {
        case SoundKind::Enable: return {Image<0>().bytes, sizeof(Image<0>().bytes)};
        case SoundKind::Disable: return {Image<1>().bytes, sizeof(Image<1>().bytes)};
        case SoundKind::CycleLang: return {Image<2>().bytes, sizeof(Image<2>().bytes)};
        case SoundKind::ToggleAutoSend: return {Image<3>().bytes, sizeof(Image<3>().bytes)};
    }
    return {nullptr, 0};
}
} // namespace detail

// RIFF/WAVE image for `kind` (nullptr when out of range); 44.1 kHz 16-bit mono.
inline const void* Data(SoundKind kind) noexcept { return detail::BufferFor(kind).data; }
// Byte size of the WAV image (44-byte header + PCM payload); 0 out of range.
inline std::size_t Size(SoundKind kind) noexcept { return detail::BufferFor(kind).size; }
inline bool Valid(SoundKind kind) noexcept { return Data(kind) != nullptr; }

} // namespace emebalachat::sound_synth
