// ==== Custom Music ==== Media Foundation fallback decoder (custom_music.hpp).
// For extensions without an in-repo decoder (m4a/wma/opus/...) and for files the in-repo decoders reject
// (24-bit/float WAV, exotic AIFF compression): the source reader decodes to 16-bit PCM here.
// Mirrors the MF pattern of assets/src/local_cas_video.cpp (delay-loaded DLLs, Windows N without the Media
// Feature Pack simply reports false). PROVISIONAL: sample-time gaps are ignored, a mid-stream format change fails.
#include "custom_music.hpp"

#include <cstring>
#include <iostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // std::min / std::max, not the windows.h macros
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#endif

namespace skate3::viewer::audio {

#ifdef _WIN32
namespace {
using Microsoft::WRL::ComPtr;

struct MediaFoundation {
    HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // (Windows N without its Media Feature Pack has neither DLL, and both load on first use)
    bool installed = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) &&
                     LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    bool opened = installed && (SUCCEEDED(apartment) || apartment == RPC_E_CHANGED_MODE) && SUCCEEDED(MFStartup(MF_VERSION));
    ~MediaFoundation() {
        if (opened) MFShutdown();
        if (SUCCEEDED(apartment)) CoUninitialize();
    }
};

DWORD find_audio_stream(IMFSourceReader* reader) {
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(i, 0, &type))) break;
        GUID major{};
        if (SUCCEEDED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) && major == MFMediaType_Audio) return i;
    }
    return 0;
}

// the negotiated format must stay 16-bit PCM at one channel count / rate for the whole file
bool audio_format(IMFSourceReader* reader, DWORD stream, std::uint32_t& channels, std::uint32_t& rate) {
    ComPtr<IMFMediaType> type;
    GUID major{}, subtype{};
    UINT32 ch = 0, sr = 0, bits = 0;
    if (FAILED(reader->GetCurrentMediaType(stream, &type)) ||
        FAILED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) || major != MFMediaType_Audio ||
        FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFAudioFormat_PCM ||
        FAILED(type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch)) || ch == 0 || ch > 2 ||
        FAILED(type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr)) || sr == 0 ||
        FAILED(type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits)) || bits != 16) return false;
    channels = ch;
    rate = sr;
    return true;
}

bool decode_mf(const std::filesystem::path& path, CustomRawAudio& out) {
    MediaFoundation mf;
    if (!mf.opened || path.empty()) return false;
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &reader))) return false;
    if (FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE))) return false;
    const DWORD stream = find_audio_stream(reader.Get());
    if (FAILED(reader->SetStreamSelection(stream, TRUE))) return false;
    ComPtr<IMFMediaType> wanted;
    if (FAILED(MFCreateMediaType(&wanted)) ||
        FAILED(wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(wanted->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)) ||
        FAILED(wanted->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16)) ||
        FAILED(reader->SetCurrentMediaType(stream, nullptr, wanted.Get()))) return false;
    if (!audio_format(reader.Get(), stream, out.channels, out.rate)) return false;
    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &sample))) return false;
        if (flags & MF_SOURCE_READERF_ERROR) return false;
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            std::uint32_t ch = 0, rate = 0;
            if (!audio_format(reader.Get(), stream, ch, rate) || ch != out.channels || rate != out.rate) return false;
        }
        if (!sample) {
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
            continue;
        }
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return false;
        BYTE* data = nullptr;
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return false;
        const std::size_t old = out.interleaved.size();
        out.interleaved.resize(old + length / 2);
        std::memcpy(out.interleaved.data() + old, data, length);
        buffer->Unlock();
    }
    return !out.interleaved.empty();
}

} // namespace
#endif // _WIN32

bool decode_custom_song_mf(const CustomSong& song, CustomRawAudio& out) {
    out = CustomRawAudio{};
#ifdef _WIN32
    // no extension gate: the caller has already tried the in-repo decoders, so MF gets whatever is left
    if (decode_mf(song.path, out)) return true;
    std::cout << "CUSTOM MUSIC Media Foundation cannot decode " << song.relative << '\n';
#else
    (void)song;
#endif
    return false;
}

} // namespace skate3::viewer::audio
