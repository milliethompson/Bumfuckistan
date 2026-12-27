// ==== Custom Music ==== in-repo decoders (mp3/flac/ogg/wav/aiff) and the stream-ready piece builder.
// minimp3 and dr_flac are single-header libraries: this TU is the one place their implementations are compiled.
// stb_vorbis is already compiled into tools/deck_viewer/weather_sounds.cpp (C linkage), so this TU only declares it;
// the custom-music test exe compiles its own copy via tests/custom_music_stb.cpp.
#include "custom_music.hpp"

#include "music_stream.hpp" // MusicPcm, load_music_wav
#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define MINIMP3_IMPLEMENTATION
#include "../../third_party/minimp3/minimp3_ex.h"

#define DR_FLAC_IMPLEMENTATION
#include "../../third_party/dr_flac/dr_flac.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

// defined in weather_sounds.cpp (deck viewer) / tests/custom_music_stb.cpp (tests); output is malloc'd
extern "C" int stb_vorbis_decode_memory(const unsigned char* mem, int len, int* channels, int* sample_rate, short** output);

namespace skate3::viewer::audio {
namespace {

bool read_file(const std::filesystem::path& path, std::vector<std::uint8_t>& bytes) {
    skate3::io::ifstream f(path, std::ios::binary);
    if (!f) return false;
    bytes = skate3::io::read_rest(f);
    return !bytes.empty();
}

// ---- AIFF / AIFC ----

std::uint16_t aiff_be16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint16_t>(b[at] << 8 | b[at + 1]);
}
std::uint32_t aiff_be32(std::span<const std::uint8_t> b, std::size_t at) {
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | std::uint32_t(b[at + 3]);
}
std::uint64_t aiff_be64(std::span<const std::uint8_t> b, std::size_t at) {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = v << 8 | b[at + i];
    return v;
}

// 80-bit IEEE 754 extended float (the AIFF sample-rate field)
double aiff_extended_rate(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 10 > b.size()) return 0.0;
    const std::uint16_t se = aiff_be16(b, at);
    const int exponent = se & 0x7FFF;
    const std::uint64_t mantissa = aiff_be64(b, at + 2);
    if (exponent == 0 && mantissa == 0) return 0.0;
    if (exponent == 0x7FFF) return 0.0; // inf/nan: not a usable rate
    double value = std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63);
    return (se & 0x8000) ? -value : value;
}

std::int16_t clamp16(double v) {
    if (v > 32767.0) return 32767;
    if (v < -32768.0) return -32768;
    return static_cast<std::int16_t>(v < 0 ? v - 0.5 : v + 0.5);
}

bool decode_aiff(std::span<const std::uint8_t> b, CustomRawAudio& out) {
    if (b.size() < 12 || std::memcmp(b.data(), "FORM", 4) != 0) return false;
    const bool aifc = std::memcmp(b.data() + 8, "AIFC", 4) == 0;
    if (!aifc && std::memcmp(b.data() + 8, "AIFF", 4) != 0) return false;
    std::uint32_t channels = 0, frames = 0, bits = 0;
    double rate = 0.0;
    std::string compression = aifc ? "" : "NONE";
    const std::uint8_t* sound = nullptr;
    std::size_t sound_bytes = 0;
    for (std::size_t at = 12; at + 8 <= b.size();) {
        const auto size = aiff_be32(b, at + 4);
        if (at + 8 + size > b.size()) break;
        const auto id = std::string_view(reinterpret_cast<const char*>(b.data() + at), 4);
        if (id == "COMM" && size >= 18) {
            channels = aiff_be16(b, at + 8);
            frames = aiff_be32(b, at + 10);
            bits = aiff_be16(b, at + 14);
            rate = aiff_extended_rate(b, at + 16);
            if (aifc && size >= 22) compression = std::string(reinterpret_cast<const char*>(b.data() + at + 26), 4);
        } else if (id == "SSND" && size >= 8) {
            const auto offset = aiff_be32(b, at + 8);
            if (8 + offset <= size) {
                sound = b.data() + at + 8 + 8 + offset;
                sound_bytes = size - 8 - offset;
            }
        }
        at += 8 + size + (size & 1);
    }
    if (!sound || channels == 0 || channels > 2 || bits == 0 || rate <= 0.0) return false;
    const std::size_t bytes_per_sample = (bits + 7) / 8;
    if (bytes_per_sample == 0) return false;
    std::size_t total_frames = sound_bytes / (bytes_per_sample * channels);
    if (frames != 0) total_frames = std::min<std::size_t>(total_frames, frames);
    if (total_frames == 0) return false;

    out.channels = channels;
    out.rate = static_cast<std::uint32_t>(rate + 0.5);
    out.interleaved.resize(total_frames * channels);
    const bool little_endian = compression == "sowt";
    const bool is_float = compression == "fl32" || compression == "fl64" || compression == "FL32" || compression == "FL64";
    const bool unsigned8 = compression == "raw ";
    if (compression != "NONE" && compression != "twos" && compression != "sowt" && !is_float && !unsigned8) {
        std::cout << "CUSTOM MUSIC unsupported AIFF compression '" << compression << "'\n";
        return false; // ulaw/alaw/...: let Media Foundation try
    }
    for (std::size_t i = 0; i < total_frames * channels; ++i) {
        const std::uint8_t* s = sound + i * bytes_per_sample;
        double v = 0.0;
        if (is_float) {
            if (bits == 32) {
                const std::uint32_t u = std::uint32_t(s[0]) << 24 | std::uint32_t(s[1]) << 16 | std::uint32_t(s[2]) << 8 | s[3];
                float f;
                std::memcpy(&f, &u, 4);
                v = f * 32767.0;
            } else if (bits == 64) {
                std::uint64_t u = 0;
                for (int k = 0; k < 8; ++k) u = u << 8 | s[k];
                double d;
                std::memcpy(&d, &u, 8);
                v = d * 32767.0;
            } else return false;
        } else if (bits == 8) {
            v = unsigned8 ? (static_cast<int>(s[0]) - 128) * 256.0 : static_cast<int>(static_cast<std::int8_t>(s[0])) * 256.0;
        } else if (bits == 16) {
            const std::uint16_t u = little_endian ? static_cast<std::uint16_t>(s[0] | s[1] << 8)
                                                  : static_cast<std::uint16_t>(s[0] << 8 | s[1]);
            v = static_cast<std::int16_t>(u);
        } else if (bits == 24) {
            std::int32_t u = little_endian ? (std::int32_t(s[0]) | std::int32_t(s[1]) << 8 | std::int32_t(s[2]) << 16)
                                           : (std::int32_t(s[0]) << 16 | std::int32_t(s[1]) << 8 | std::int32_t(s[2]));
            if (u & 0x800000) u |= ~0xFFFFFF; // sign-extend
            v = u / 256.0;
        } else if (bits == 32) {
            std::int32_t u = little_endian ? (std::int32_t(s[0]) | std::int32_t(s[1]) << 8 | std::int32_t(s[2]) << 16 | std::int32_t(s[3]) << 24)
                                           : (std::int32_t(s[0]) << 24 | std::int32_t(s[1]) << 16 | std::int32_t(s[2]) << 8 | std::int32_t(s[3]));
            v = u / 65536.0;
        } else return false;
        out.interleaved[i] = clamp16(v);
    }
    return true;
}

// ---- per-format decoders, each filling out ----+

bool decode_mp3(std::span<const std::uint8_t> b, CustomRawAudio& out) {
    mp3dec_t dec;
    mp3dec_init(&dec);
    mp3dec_file_info_t info{};
    if (mp3dec_load_buf(&dec, b.data(), b.size(), &info, nullptr, nullptr) != 0 || !info.buffer || info.samples == 0) {
        std::free(info.buffer);
        return false;
    }
    out.interleaved.assign(info.buffer, info.buffer + info.samples);
    out.channels = static_cast<std::uint32_t>(info.channels);
    out.rate = static_cast<std::uint32_t>(info.hz);
    std::free(info.buffer);
    return out.channels > 0 && out.rate > 0;
}

bool decode_flac(std::span<const std::uint8_t> b, CustomRawAudio& out) {
    unsigned int channels = 0, rate = 0;
    drflac_uint64 frames = 0;
    drflac_int16* pcm = drflac_open_memory_and_read_pcm_frames_s16(b.data(), b.size(), &channels, &rate, &frames, nullptr);
    if (!pcm || frames == 0 || channels == 0 || rate == 0) {
        drflac_free(pcm, nullptr);
        return false;
    }
    const std::size_t samples = static_cast<std::size_t>(frames) * channels;
    out.interleaved.assign(pcm, pcm + samples);
    out.channels = channels;
    out.rate = rate;
    drflac_free(pcm, nullptr);
    return true;
}

bool decode_ogg(std::span<const std::uint8_t> b, CustomRawAudio& out) {
    if (b.size() > static_cast<std::size_t>(INT32_MAX)) return false;
    int channels = 0, rate = 0;
    short* samples = nullptr;
    const int frames = stb_vorbis_decode_memory(b.data(), static_cast<int>(b.size()), &channels, &rate, &samples);
    if (frames <= 0 || !samples || channels <= 0 || rate <= 0) {
        std::free(samples);
        return false;
    }
    out.interleaved.assign(samples, samples + static_cast<std::size_t>(frames) * channels);
    out.channels = static_cast<std::uint32_t>(channels);
    out.rate = static_cast<std::uint32_t>(rate);
    std::free(samples);
    return true;
}

bool decode_wav(const std::filesystem::path& path, CustomRawAudio& out) {
    // load_music_wav handles RIFF/WAVE PCM16 mono/stereo; anything else (24-bit, float, >2ch) falls to Media Foundation
    const auto pcm = load_music_wav(path);
    if (!pcm) return false;
    out.interleaved = pcm->lr; // already stereo interleaved
    out.channels = 2;
    out.rate = pcm->rate;
    return true;
}

} // namespace

bool decode_custom_song_raw(const CustomSong& song, CustomRawAudio& out) {
    out = CustomRawAudio{};
    if (song.extension == ".wav" || song.extension == ".wave") return decode_wav(song.path, out);
    std::vector<std::uint8_t> bytes;
    if (!read_file(song.path, bytes)) return false;
    const std::span<const std::uint8_t> b(bytes);
    if (song.extension == ".mp3") return decode_mp3(b, out);
    if (song.extension == ".flac") return decode_flac(b, out);
    if (song.extension == ".ogg" || song.extension == ".oga") return decode_ogg(b, out);
    if (song.extension == ".aif" || song.extension == ".aiff" || song.extension == ".aifc") return decode_aiff(b, out);
    return false; // no in-repo decoder: caller tries Media Foundation
}

namespace {

// stereo-ise (mono duplicated, >2ch keeps ch0/ch1), then linear resample to target_rate
std::vector<std::int16_t> to_stereo_rate(const CustomRawAudio& raw, std::uint32_t target_rate) {
    const std::size_t frames = raw.interleaved.size() / raw.channels;
    std::vector<std::int16_t> stereo(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
        const std::int16_t l = raw.interleaved[i * raw.channels];
        const std::int16_t r = raw.channels >= 2 ? raw.interleaved[i * raw.channels + 1] : l;
        stereo[i * 2] = l;
        stereo[i * 2 + 1] = r;
    }
    if (raw.rate == target_rate || frames == 0) return stereo;
    const std::size_t out_frames = static_cast<std::size_t>((static_cast<double>(frames) * target_rate) / raw.rate);
    std::vector<std::int16_t> out(out_frames * 2);
    const double step = static_cast<double>(raw.rate) / target_rate;
    for (std::size_t i = 0; i < out_frames; ++i) {
        const double pos = i * step;
        const std::size_t j = static_cast<std::size_t>(pos);
        const double frac = pos - j;
        const std::size_t j1 = std::min(j + 1, frames - 1);
        for (int c = 0; c < 2; ++c) {
            const double a = stereo[j * 2 + c];
            const double b = stereo[j1 * 2 + c];
            out[i * 2 + c] = clamp16(a + (b - a) * frac);
        }
    }
    return out;
}

} // namespace

std::vector<std::shared_ptr<const MusicPcm>> decode_custom_song(const CustomSong& song, std::uint32_t target_rate,
                                                                std::size_t chunk_frames) {
    std::vector<std::shared_ptr<const MusicPcm>> pieces;
    CustomRawAudio raw;
    if (!decode_custom_song_raw(song, raw) && !decode_custom_song_mf(song, raw)) {
        std::cout << "CUSTOM MUSIC cannot decode " << song.relative << '\n';
        return pieces;
    }
    if (raw.rate == 0 || raw.channels == 0 || raw.interleaved.empty()) return pieces;
    if (target_rate == 0) target_rate = raw.rate;
    auto stereo = to_stereo_rate(raw, target_rate);
    const std::size_t frames = stereo.size() / 2;
    if (chunk_frames == 0) chunk_frames = std::max<std::size_t>(frames, 1);
    for (std::size_t at = 0; at < frames; at += chunk_frames) {
        const std::size_t n = std::min(chunk_frames, frames - at);
        auto pcm = std::make_shared<MusicPcm>();
        pcm->rate = target_rate;
        pcm->lr.assign(stereo.begin() + at * 2, stereo.begin() + (at + n) * 2);
        pieces.push_back(std::move(pcm));
    }
    return pieces;
}

} // namespace skate3::viewer::audio
