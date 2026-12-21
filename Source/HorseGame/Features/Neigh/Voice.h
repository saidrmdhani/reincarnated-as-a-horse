#pragma once
// Field recordings, mono 16-bit little-endian PCM. The offline player reads the
// same files as Unreal. Playback never needs network access or an audio decoder.
#include "Features/Neigh/Call.h"
#if defined(WITH_ENGINE) && WITH_ENGINE
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#else
#include <fstream>
#include <string>
#endif

namespace neigh
{
inline constexpr int kSampleRate = 22050;
inline constexpr double kPeak = .89;

namespace detail
{
inline std::vector<int16_t> recording(const char* name)
{
#if defined(WITH_ENGINE) && WITH_ENGINE
    const FString path = FPaths::ProjectContentDir() / TEXT("Features/Neigh") / UTF8_TO_TCHAR(name);
    TArray<uint8> bytes;
    if (!FFileHelper::LoadFileToArray(bytes, *path) || bytes.Num() < 4 || bytes.Num() % 2)
        return {};
    std::vector<int16_t> samples(bytes.Num() / 2);
    FMemory::Memcpy(samples.data(), bytes.GetData(), bytes.Num());
#else
    std::ifstream file(std::string("Content/Features/Neigh/") + name, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() < 4 || file.tellg() % 2)
        return {};
    std::vector<int16_t> samples(size_t(file.tellg()) / 2);
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(samples.data()), samples.size() * 2))
        return {};
#endif
    return samples;
}

struct Calls
{
    std::vector<int16_t> snorts[2] = {recording("SnortA.pcm"), recording("SnortB.pcm")};
    std::vector<int16_t> whinnies[2] = {recording("WhinnyA.pcm"), recording("WhinnyB.pcm")};
    std::vector<int16_t> breath = recording("Breath.pcm");
};

inline const Calls& calls()
{
    static const Calls bank;
    return bank;
}

// Keep the network release window, including on a shortened harmony. Fade the
// last part of the recording before the cutoff and never loop a horse's call.
inline std::vector<int16_t> play(const std::vector<int16_t>& source, double pitch, double seconds, double gain)
{
    std::vector<int16_t> out(std::max(1, int(seconds * kSampleRate)), 0);
    for (size_t i = 0; i < out.size(); ++i)
    {
        const double pos = i * pitch;
        const size_t index = size_t(pos);
        if (index + 1 >= source.size())
            break;
        const double sample = std::lerp(double(source[index]), double(source[index + 1]), pos - index);
        const double fade = std::min(1., (out.size() - 1 - i) / (.065 * kSampleRate));
        out[i] = int16_t(std::lround(sample * fade * gain));
    }
    return out;
}
} // namespace detail

inline std::vector<int16_t> whinny(double strength, double pitch, double seconds, uint32_t seed = 7)
{
    const auto& bank = detail::calls();
    const auto& takes = strength > 0 ? bank.whinnies : bank.snorts;
    return detail::play(takes[(seed ^ (seed >> 1)) & 1], pitch, seconds, 1.);
}

inline std::vector<int16_t> inhale(double seconds)
{
    return detail::play(detail::calls().breath, 1., seconds, .38);
}

// Root-mean-square level of a buffer, 0 to 1 of full scale.
inline double rms(const std::vector<int16_t>& pcm, size_t from = 0, size_t to = SIZE_MAX)
{
    to = std::min(to, pcm.size());
    if (from >= to)
        return 0;
    double sum = 0;
    for (size_t i = from; i < to; ++i)
        sum += double(pcm[i]) * pcm[i];
    return std::sqrt(sum / double(to - from)) / 32767;
}
} // namespace neigh
