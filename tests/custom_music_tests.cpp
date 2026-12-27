// Custom music (viewer/src/custom_music.hpp): tag parsers, filename fallback, id stability, the folder scan and the
// in-repo decoders, on synthesised files (no retail assets, no encoders: mp3/flac/ogg *decoding* is exercised at
// runtime with real files, only their tag containers are synthesised here).
#include "custom_music.hpp"

#include "music_stream.hpp" // MusicPcm (the piece type decode_custom_song returns)
#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using skate3::viewer::audio::CustomRawAudio;
using skate3::viewer::audio::CustomSong;
using skate3::viewer::audio::CustomSongInfo;
int failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

// ---- byte builders ----

void put_be32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 24)); v.push_back(static_cast<std::uint8_t>(x >> 16));
    v.push_back(static_cast<std::uint8_t>(x >> 8)); v.push_back(static_cast<std::uint8_t>(x));
}
void put_le32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x)); v.push_back(static_cast<std::uint8_t>(x >> 8));
    v.push_back(static_cast<std::uint8_t>(x >> 16)); v.push_back(static_cast<std::uint8_t>(x >> 24));
}
void put_le16(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x)); v.push_back(static_cast<std::uint8_t>(x >> 8));
}
void put_be16(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 8)); v.push_back(static_cast<std::uint8_t>(x));
}
void put_syncsafe(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>((x >> 21) & 0x7F)); v.push_back(static_cast<std::uint8_t>((x >> 14) & 0x7F));
    v.push_back(static_cast<std::uint8_t>((x >> 7) & 0x7F)); v.push_back(static_cast<std::uint8_t>(x & 0x7F));
}
void put_str(std::vector<std::uint8_t>& v, std::string_view s) {
    for (const char c : s) v.push_back(static_cast<std::uint8_t>(c));
}

void write_file(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// ---- synthesised containers ----

std::vector<std::uint8_t> make_id3(int major) {
    std::vector<std::uint8_t> frames;
    const auto frame = [&](std::string_view id, std::uint8_t enc, std::string_view text) {
        put_str(frames, id);
        if (major == 2) {
            frames.push_back(static_cast<std::uint8_t>((text.size() + 1) >> 16));
            frames.push_back(static_cast<std::uint8_t>((text.size() + 1) >> 8));
            frames.push_back(static_cast<std::uint8_t>(text.size() + 1));
        } else if (major == 4) {
            put_syncsafe(frames, static_cast<std::uint32_t>(text.size() + 1));
        } else {
            put_be32(frames, static_cast<std::uint32_t>(text.size() + 1));
        }
        if (major != 2) { frames.push_back(0); frames.push_back(0); } // flags
        frames.push_back(enc);
        put_str(frames, text);
    };
    if (major == 2) {
        frame("TT2", 0, "Tagged Title");
        frame("TP1", 3, "Tagged Artist");
        frame("TAL", 0, "Tagged Album");
    } else {
        frame("TIT2", 0, "Tagged Title");
        frame("TPE1", 3, "Tagged Artist");
        frame("TALB", 0, "Tagged Album");
    }
    std::vector<std::uint8_t> tag;
    put_str(tag, "ID3");
    tag.push_back(static_cast<std::uint8_t>(major)); tag.push_back(0); tag.push_back(0);
    put_syncsafe(tag, static_cast<std::uint32_t>(frames.size()));
    tag.insert(tag.end(), frames.begin(), frames.end());
    return tag;
}

std::vector<std::uint8_t> make_vorbis_comment() {
    std::vector<std::uint8_t> v;
    put_le32(v, 4); put_str(v, "test"); // vendor
    put_le32(v, 3);
    const auto entry = [&](std::string_view s) { put_le32(v, static_cast<std::uint32_t>(s.size())); put_str(v, s); };
    entry("ARTIST=VC Artist"); entry("TITLE=VC Title"); entry("ALBUM=VC Album");
    return v;
}

std::vector<std::uint8_t> make_flac() {
    const auto comment = make_vorbis_comment();
    std::vector<std::uint8_t> f;
    put_str(f, "fLaC");
    f.push_back(0x00); // block type 0 (streaminfo), not last
    f.push_back(0); f.push_back(0); f.push_back(34);
    for (int i = 0; i < 34; ++i) f.push_back(0);
    f.push_back(0x84); // block type 4 (vorbis comment), last
    f.push_back(static_cast<std::uint8_t>(comment.size() >> 16));
    f.push_back(static_cast<std::uint8_t>(comment.size() >> 8));
    f.push_back(static_cast<std::uint8_t>(comment.size()));
    f.insert(f.end(), comment.begin(), comment.end());
    return f;
}

std::vector<std::uint8_t> make_ogg() {
    const auto comment = make_vorbis_comment();
    std::vector<std::uint8_t> o;
    put_str(o, "OggS"); // page garbage before the comment packet
    for (int i = 0; i < 20; ++i) o.push_back(static_cast<std::uint8_t>(i));
    o.push_back(0x03); put_str(o, "vorbis");
    o.insert(o.end(), comment.begin(), comment.end());
    return o;
}

std::vector<std::uint8_t> make_wav(std::uint32_t channels, std::uint32_t rate, const std::vector<std::int16_t>& samples,
                                   bool with_info) {
    std::vector<std::uint8_t> data;
    for (const auto s : samples) { put_le16(data, static_cast<std::uint16_t>(s)); }
    std::vector<std::uint8_t> body;
    put_str(body, "fmt "); put_le32(body, 16);
    put_le16(body, 1); put_le16(body, channels); put_le32(body, rate);
    put_le32(body, rate * channels * 2); put_le16(body, static_cast<std::uint32_t>(channels * 2)); put_le16(body, 16);
    if (with_info) {
        std::vector<std::uint8_t> info;
        put_str(info, "INFO");
        const auto field = [&](std::string_view id, std::string_view text) {
            put_str(info, id); put_le32(info, static_cast<std::uint32_t>(text.size() + 1));
            put_str(info, text); info.push_back(0);
            if ((text.size() + 1) & 1) info.push_back(0);
        };
        field("INAM", "Wav Title"); field("IART", "Wav Artist"); field("IPRD", "Wav Album");
        put_str(body, "LIST"); put_le32(body, static_cast<std::uint32_t>(info.size()));
        body.insert(body.end(), info.begin(), info.end());
    }
    put_str(body, "data"); put_le32(body, static_cast<std::uint32_t>(data.size()));
    body.insert(body.end(), data.begin(), data.end());
    std::vector<std::uint8_t> riff;
    put_str(riff, "RIFF"); put_le32(riff, static_cast<std::uint32_t>(4 + body.size())); put_str(riff, "WAVE");
    riff.insert(riff.end(), body.begin(), body.end());
    return riff;
}

// 80-bit extended 44100: exponent 15 + 16383, mantissa 44100 << 48
const std::uint8_t kRate44100[10] = {0x40, 0x0E, 0xAC, 0x44, 0, 0, 0, 0, 0, 0};

std::vector<std::uint8_t> make_aiff(std::uint32_t channels, const std::vector<std::int16_t>& samples, bool with_tags) {
    std::vector<std::uint8_t> chunks;
    if (with_tags) {
        const auto text_chunk = [&](std::string_view id, std::string_view text) {
            put_str(chunks, id); put_be32(chunks, static_cast<std::uint32_t>(text.size()));
            put_str(chunks, text);
            if (text.size() & 1) chunks.push_back(0);
        };
        text_chunk("NAME", "Aiff Title"); text_chunk("AUTH", "Aiff Artist"); text_chunk("ANNO", "Aiff Album");
    }
    put_str(chunks, "COMM"); put_be32(chunks, 18);
    put_be16(chunks, channels); put_be32(chunks, static_cast<std::uint32_t>(samples.size() / channels));
    put_be16(chunks, 16);
    chunks.insert(chunks.end(), std::begin(kRate44100), std::end(kRate44100));
    std::vector<std::uint8_t> sound;
    for (const auto s : samples) put_be16(sound, static_cast<std::uint16_t>(s));
    put_str(chunks, "SSND"); put_be32(chunks, static_cast<std::uint32_t>(8 + sound.size()));
    put_be32(chunks, 0); put_be32(chunks, 0); // offset, block size
    chunks.insert(chunks.end(), sound.begin(), sound.end());
    std::vector<std::uint8_t> form;
    put_str(form, "FORM"); put_be32(form, static_cast<std::uint32_t>(4 + chunks.size())); put_str(form, "AIFF");
    form.insert(form.end(), chunks.begin(), chunks.end());
    return form;
}

std::string narrow(const std::u16string& s) {
    std::string out; // test strings are ASCII
    for (const char16_t c : s) out.push_back(static_cast<char>(c));
    return out;
}

} // namespace

int main() {
    using namespace skate3::viewer::audio;

    // ---- id ----
    check(custom_song_id("a/b.mp3") == custom_song_id("a/b.mp3"), "id stable for the same relative path");
    check(custom_song_id("a/b.mp3") != custom_song_id("a/c.mp3"), "id differs across paths");
    check(custom_song_id("a/b.mp3") != custom_song_id("A/b.mp3"), "id is case-sensitive");

    // ---- filename fallback ----
    {
        const auto i = custom_info_from_filename("Artist - Title.mp3");
        check(narrow(i.artist) == "Artist" && narrow(i.title) == "Title" && i.album.empty(), "filename 'Artist - Title'");
    }
    {
        const auto i = custom_info_from_filename("03 - Artist - Title.mp3");
        check(narrow(i.artist) == "Artist" && narrow(i.title) == "Title", "leading track number dropped");
    }
    {
        const auto i = custom_info_from_filename("Title (Album).mp3");
        check(narrow(i.title) == "Title" && narrow(i.album) == "Album" && i.artist.empty(), "'(Album)' suffix split");
    }
    {
        const auto i = custom_info_from_filename("sub/dir/Artist - Title (Album).mp3");
        check(narrow(i.artist) == "Artist" && narrow(i.title) == "Title" && narrow(i.album) == "Album",
              "subfolder stem + suffix");
    }
    {
        const auto i = custom_info_from_filename("JustTitle.mp3");
        check(narrow(i.title) == "JustTitle" && i.artist.empty(), "bare title");
    }
    {
        const auto i = custom_info_from_filename("A - B - C.mp3");
        check(narrow(i.artist) == "A" && narrow(i.title) == "B - C", "extra ' - ' stays in the title");
    }

    // ---- ID3v2 ----
    for (const int major : {2, 3, 4}) {
        const auto tag = make_id3(major);
        const auto i = parse_id3v2(tag);
        check(narrow(i.title) == "Tagged Title" && narrow(i.artist) == "Tagged Artist" && narrow(i.album) == "Tagged Album",
              "ID3v2." + std::to_string(major) + " frames");
    }
    {
        std::vector<std::uint8_t> junk = {'I', 'D', '3', 3, 0, 0, 0, 0, 0, 5, 1, 2}; // truncated
        check(parse_id3v2(junk).title.empty(), "truncated ID3 gives nothing");
        check(parse_id3v2(std::span<const std::uint8_t>()).title.empty(), "empty span gives nothing");
    }

    // ---- vorbis comment / flac / ogg containers ----
    {
        const auto i = parse_vorbis_comment(make_vorbis_comment());
        check(narrow(i.artist) == "VC Artist" && narrow(i.title) == "VC Title" && narrow(i.album) == "VC Album",
              "vorbis comment fields");
    }
    {
        const auto i = read_embedded_tags(".flac", make_flac());
        check(narrow(i.artist) == "VC Artist" && narrow(i.title) == "VC Title", "flac metadata walk finds the comment");
    }
    {
        const auto i = read_embedded_tags(".ogg", make_ogg());
        check(narrow(i.artist) == "VC Artist" && narrow(i.title) == "VC Title", "ogg comment signature scan");
    }

    // ---- WAV LIST/INFO ----
    {
        const auto wav = make_wav(2, 44100, {1, 2, 3, 4}, true);
        const auto i = read_embedded_tags(".wav", wav);
        check(narrow(i.title) == "Wav Title" && narrow(i.artist) == "Wav Artist" && narrow(i.album) == "Wav Album",
              "wav LIST/INFO fields");
    }

    // ---- AIFF tags ----
    {
        const auto aiff = make_aiff(1, {256, -256, 32767, -32768}, true);
        const auto i = read_embedded_tags(".aiff", aiff);
        check(narrow(i.title) == "Aiff Title" && narrow(i.artist) == "Aiff Artist" && narrow(i.album) == "Aiff Album",
              "aiff NAME/AUTH/ANNO fields");
    }

    // ---- merge ----
    {
        CustomSongInfo tags; tags.title = u"T";
        CustomSongInfo fallback; fallback.artist = u"A"; fallback.title = u"F"; fallback.album = u"L";
        const auto m = merge_custom_info(tags, fallback);
        check(narrow(m.title) == "T" && narrow(m.artist) == "A" && narrow(m.album) == "L", "merge: tags win, fallback fills");
    }

    // ---- scan ----
    const fs::path root = fs::temp_directory_path() / "skate3_custom_music_tests";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "a");
    fs::create_directories(root / "b");
    fs::create_directories(root / "c");
    fs::create_directories(root / "d" / "deep");
    write_file(root / "a" / "Artist - Song.mp3", make_id3(3));
    write_file(root / "b" / "plain.wav", make_wav(2, 44100, {1, 2, 3, 4}, false));
    write_file(root / "c" / "skip.txt", {'h', 'i'});
    write_file(root / "d" / "deep" / "tune.ogg", make_ogg());
    {
        const auto songs = scan_custom_music(root, {});
        check(songs.size() == 3, "scan finds 3 supported files, skips .txt");
        if (songs.size() == 3) {
            check(songs[0].relative == "a/Artist - Song.mp3" && songs[1].relative == "b/plain.wav" &&
                  songs[2].relative == "d/deep/tune.ogg", "scan is recursive and sorted by relative path");
            check(narrow(songs[0].info.artist) == "Tagged Artist" && narrow(songs[0].info.title) == "Tagged Title",
                  "scan: mp3 tags win over the filename");
            check(narrow(songs[1].info.title) == "plain" && songs[1].info.artist.empty(),
                  "scan: untagged wav falls back to the filename");
            check(narrow(songs[2].info.artist) == "VC Artist", "scan: ogg comment read");
            check(songs[0].id != songs[1].id && songs[1].id != songs[2].id && songs[0].id != songs[2].id,
                  "scan: ids unique");
            const auto again = scan_custom_music(root, {});
            check(again.size() == 3 && again[0].id == songs[0].id && again[2].id == songs[2].id, "scan: ids stable across runs");
            // a taken id (retail collision) is re-hashed with "#1"
            const auto taken_id = custom_song_id("b/plain.wav");
            const auto collided = scan_custom_music(root, {taken_id});
            check(collided.size() == 3 && collided[1].id != taken_id &&
                  collided[1].id == custom_song_id("b/plain.wav#1"), "scan: taken id re-hashed with #1");
        }
        check(scan_custom_music(root / "missing", {}).empty(), "missing root scans empty");
    }

    // ---- in-repo decoders ----
    {
        CustomSong song;
        song.path = root / "b" / "plain.wav";
        song.relative = "b/plain.wav";
        song.extension = ".wav";
        CustomRawAudio raw;
        check(decode_custom_song_raw(song, raw), "wav decodes in-repo");
        check(raw.channels == 2 && raw.rate == 44100 && raw.interleaved.size() == 4 &&
              raw.interleaved[0] == 1 && raw.interleaved[1] == 2 && raw.interleaved[2] == 3 && raw.interleaved[3] == 4,
              "wav samples keep their values");
    }
    {
        // AIFF: big-endian 16-bit mono at 44100
        const auto path = root / "b" / "tone.aiff";
        write_file(path, make_aiff(1, {256, -256, 32767, -32768}, false));
        CustomSong song;
        song.path = path;
        song.relative = "b/tone.aiff";
        song.extension = ".aiff";
        CustomRawAudio raw;
        check(decode_custom_song_raw(song, raw), "aiff decodes in-repo");
        check(raw.channels == 1 && raw.rate == 44100 && raw.interleaved.size() == 4, "aiff format fields");
        if (raw.interleaved.size() == 4) {
            check(raw.interleaved[0] == 256 && raw.interleaved[1] == -256 && raw.interleaved[2] == 32767 &&
                  raw.interleaved[3] == -32768, "aiff big-endian samples byte-swapped correctly");
        }
    }
    {
        // mono 48 kHz constant signal -> stereo 44.1 kHz pieces, exact linear-resample of a constant
        const auto path = root / "b" / "const.wav";
        write_file(path, make_wav(1, 48000, std::vector<std::int16_t>(4800, 1000), false));
        CustomSong song;
        song.path = path;
        song.relative = "b/const.wav";
        song.extension = ".wav";
        const auto pieces = decode_custom_song(song, 44100, 1000);
        std::size_t total = 0;
        bool all_1000 = true, all_rate = true;
        for (const auto& p : pieces) {
            total += p->frames();
            all_rate = all_rate && p->rate == 44100;
            for (const auto s : p->lr) all_1000 = all_1000 && s == 1000;
        }
        check(pieces.size() == 5, "resampled song cut into ceil(4410/1000) = 5 pieces");
        check(total == 4410, "48000 -> 44100 keeps the duration (4800 * 44100 / 48000 = 4410 frames)");
        check(all_rate, "every piece carries the stream rate");
        check(all_1000, "linear resample of a constant signal stays constant, mono duplicated to stereo");
    }
    {
        // garbage mp3: the in-repo decoder refuses (Media Foundation is not exercised in this test)
        const auto path = root / "c" / "garbage.mp3";
        write_file(path, {'n', 'o', 'p', 'e'});
        CustomSong song;
        song.path = path;
        song.relative = "c/garbage.mp3";
        song.extension = ".mp3";
        CustomRawAudio raw;
        check(!decode_custom_song_raw(song, raw), "garbage mp3 refused by the in-repo decoder");
    }

    fs::remove_all(root, ec);
    if (failures == 0) std::cout << "custom music: all checks passed\n";
    else std::cout << "custom music: " << failures << " failure(s)\n";
    return failures == 0 ? 0 : 1;
}
