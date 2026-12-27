#pragma once
// Custom music: songs the player drops into a music folder (gamedata\music by default) are scanned, tagged and
// decoded here, and handed to the music system as extra songs with stable ids (FNV-1a over the relative path, so a
// song keeps its id across runs and never collides with the retail TU3 ids).
//
// Tag readers are in-repo (ID3v2 for mp3/aiff, vorbis comments for flac/ogg, RIFF LIST/INFO for wav, AIFF
// NAME/AUTH/ANNO); anything missing falls back to the file name ("Artist - Title.mp3", optional leading track
// number, optional "(Album)" suffix). Decoding is in-repo for mp3 (minimp3), flac (dr_flac), ogg (stb_vorbis),
// wav and aiff; every other extension goes through Media Foundation (custom_music_mf.cpp), so m4a/wma/opus/...
// work when the machine has the codec.
//
// PROVISIONAL (host): the retail game has no custom-music folder; the folder convention, id scheme and tag
// precedence are this port's own design, not recovered TU3 behaviour.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::audio {

struct MusicPcm; // music_stream.hpp

// Embedded tag fields; empty when absent.
struct CustomSongInfo {
    std::u16string artist;
    std::u16string title;
    std::u16string album;
};

struct CustomSong {
    std::uint32_t id{};
    std::filesystem::path path;
    std::string relative;      // path relative to the music root, '/' separators (id input, display)
    CustomSongInfo info;       // tags merged over the filename fallback
    std::string extension;     // lower-case, with dot
};

// Raw decode result before stereo-ising/resampling: interleaved PCM16, `channels` channels at `rate` Hz.
struct CustomRawAudio {
    std::vector<std::int16_t> interleaved;
    std::uint32_t channels{};
    std::uint32_t rate{};
};

// Stable song id: FNV-1a 32 over "custom-music\x1F" + relative path (exact case).
std::uint32_t custom_song_id(std::string_view relative);

// Filename fallback: "Artist - Title", leading track number dropped, "Title (Album)" suffix split off.
CustomSongInfo custom_info_from_filename(const std::string& relative);

// Tag parsers (raw container payloads; see custom_music.cpp).
CustomSongInfo parse_id3v2(std::span<const std::uint8_t> bytes);
CustomSongInfo parse_vorbis_comment(std::span<const std::uint8_t> bytes);
CustomSongInfo parse_riff_info(std::span<const std::uint8_t> bytes);
CustomSongInfo parse_aiff_tags(std::span<const std::uint8_t> bytes);

// Tags win per field; missing fields come from the fallback (usually the filename).
CustomSongInfo merge_custom_info(const CustomSongInfo& tags, const CustomSongInfo& fallback);

// All accepted extensions, lower-case with dot: in-repo decoders first, then the Media Foundation fallback set.
const std::vector<std::string>& custom_music_extensions();

// Embedded tags of one file, dispatching on the container (extension lower-case with dot).
CustomSongInfo read_embedded_tags(const std::string& ext, std::span<const std::uint8_t> bytes);

// Recursive scan of `root`; ids that collide with `taken` (retail ids, earlier songs) are re-hashed with "#n".
// Sorted by relative path. Missing root gives an empty list.
std::vector<CustomSong> scan_custom_music(const std::filesystem::path& root, const std::vector<std::uint32_t>& taken);

// In-repo decoders (mp3/flac/ogg/wav/aiff). False when the extension has no in-repo decoder or decoding failed.
bool decode_custom_song_raw(const CustomSong& song, CustomRawAudio& out);

// Media Foundation fallback for the remaining extensions (m4a/wma/opus/...). False when MF cannot decode it.
bool decode_custom_song_mf(const CustomSong& song, CustomRawAudio& out);

// Full decode to stream-ready pieces: raw (then MF) decode, stereo-ised (mono duplicated, >2ch keeps ch0/ch1),
// linearly resampled to `target_rate` (the music stream's fixed rate) and cut into `chunk_frames`-frame pieces.
// Empty when the song cannot be decoded at all.
std::vector<std::shared_ptr<const MusicPcm>> decode_custom_song(const CustomSong& song, std::uint32_t target_rate,
                                                                std::size_t chunk_frames = 352800);

} // namespace skate3::viewer::audio
