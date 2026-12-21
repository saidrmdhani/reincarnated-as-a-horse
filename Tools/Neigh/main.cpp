// Writes the placeholder calls as WAV files, to listen to the synthesis without Unreal.
//   ./Tools/Neigh/build.sh && ls build/neigh/*.wav
#include "Call.h"
#include "Voice.h"
#include <cstdio>
#include <fstream>
#include <string>

using namespace neigh;

static void wav(const std::string& path, const std::vector<int16_t>& pcm)
{
    std::ofstream out(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = uint32_t(pcm.size() * 2);
    out.write("RIFF", 4), u32(36 + bytes), out.write("WAVEfmt ", 8), u32(16), u16(1), u16(1);
    u32(kSampleRate), u32(kSampleRate * 2), u16(2), u16(16), out.write("data", 4), u32(bytes);
    out.write(reinterpret_cast<const char*>(pcm.data()), bytes);
}

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    wav(dir + "/tap.wav", whinny(0, 1, length(0)));
    wav(dir + "/held.wav", whinny(strength(.7), 1, length(strength(.7))));
    wav(dir + "/full.wav", whinny(1, 1, length(1)));
    wav(dir + "/harmony.wav", whinny(.6, fifthFrom(1), 1.2));
    wav(dir + "/inhale.wav", inhale(kFullBreath));
    std::printf("wrote tap, held, full, harmony and inhale WAV files to %s\n", dir.c_str());
    return 0;
}
