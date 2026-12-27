// ==== Custom Music ==== tag readers, filename fallback and the folder scan (custom_music.hpp).
#include "custom_music.hpp"

#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <iostream>

namespace skate3::viewer::audio {
namespace {

// ---- text conversion helpers ----

std::u16string latin1_to_u16(std::span<const std::uint8_t> bytes) {
    std::u16string out;
    out.reserve(bytes.size());
    for (const auto b : bytes) {
        if (b == 0) break;
        out.push_back(static_cast<char16_t>(b));
    }
    return out;
}

std::u16string utf8_to_u16(std::string_view text) {
    std::u16string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<std::uint8_t>(text[i]);
        if (c == 0) break;
        if (c < 0x80) { out.push_back(static_cast<char16_t>(c)); ++i; continue; }
        std::uint32_t cp = 0; std::size_t n = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
        else { out.push_back(static_cast<char16_t>(0xFFFD)); ++i; continue; } // lone continuation byte
        if (i + n > text.size()) { out.push_back(static_cast<char16_t>(0xFFFD)); break; }
        bool ok = true;
        for (std::size_t k = 1; k < n; ++k) {
            const auto d = static_cast<std::uint8_t>(text[i + k]);
            if ((d & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (d & 0x3F);
        }
        if (!ok) { out.push_back(static_cast<char16_t>(0xFFFD)); ++i; continue; }
        i += n;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { out.push_back(static_cast<char16_t>(0xFFFD)); continue; }
        if (cp > 0xFFFF) {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        } else out.push_back(static_cast<char16_t>(cp));
    }
    return out;
}

// ID3 text encoding 1 (UTF-16 with BOM) / 2 (UTF-16BE without BOM)
std::u16string utf16_to_u16(std::span<const std::uint8_t> bytes, bool big_endian) {
    std::u16string out;
    bool be = big_endian;
    std::size_t i = 0;
    if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) { be = false; i = 2; }
    else if (bytes.size() >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF) { be = true; i = 2; }
    for (; i + 1 < bytes.size(); i += 2) {
        const std::uint16_t u = be ? static_cast<std::uint16_t>(bytes[i] << 8 | bytes[i + 1])
                                   : static_cast<std::uint16_t>(bytes[i] | bytes[i + 1] << 8);
        if (u == 0) break;
        out.push_back(static_cast<char16_t>(u));
    }
    return out;
}

std::u16string id3_text(std::span<const std::uint8_t> data) {
    if (data.empty()) return {};
    const auto encoding = data[0];
    const auto body = data.subspan(1);
    switch (encoding) {
        case 0: return latin1_to_u16(body);
        case 1: return utf16_to_u16(body, false);
        case 2: return utf16_to_u16(body, true);
        case 3: return utf8_to_u16(std::string_view(reinterpret_cast<const char*>(body.data()), body.size()));
        default: return {};
    }
}

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    return at + 4 <= b.size() ? (std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 |
                                 std::uint32_t(b[at + 2]) << 8 | std::uint32_t(b[at + 3])) : 0;
}
std::uint32_t le32(std::span<const std::uint8_t> b, std::size_t at) {
    return at + 4 <= b.size() ? (std::uint32_t(b[at]) | std::uint32_t(b[at + 1]) << 8 |
                                 std::uint32_t(b[at + 2]) << 16 | std::uint32_t(b[at + 3]) << 24) : 0;
}
std::uint32_t syncsafe32(std::span<const std::uint8_t> b, std::size_t at) {
    return at + 4 <= b.size() ? (std::uint32_t(b[at] & 0x7F) << 21 | std::uint32_t(b[at + 1] & 0x7F) << 14 |
                                 std::uint32_t(b[at + 2] & 0x7F) << 7 | std::uint32_t(b[at + 3] & 0x7F)) : 0;
}

// undo ID3 unsynchronisation (0xFF 0x00 -> 0xFF) in place
void deunsync(std::vector<std::uint8_t>& data) {
    std::size_t w = 0;
    for (std::size_t r = 0; r < data.size(); ++r) {
        data[w++] = data[r];
        if (data[r] == 0xFF && r + 1 < data.size() && data[r + 1] == 0x00) ++r;
    }
    data.resize(w);
}

void put_field(CustomSongInfo& info, std::string_view id, const std::u16string& value) {
    if (value.empty()) return;
    if (id == "TIT2" || id == "TT2") info.title = value;
    else if (id == "TPE1" || id == "TP1") info.artist = value;
    else if (id == "TALB" || id == "TAL") info.album = value;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool all_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

} // namespace

std::uint32_t custom_song_id(std::string_view relative) {
    // FNV-1a 32 over a domain separator + the relative path (exact case, '/' separators)
    std::uint32_t h = 2166136261u;
    const auto mix = [&h](std::uint8_t b) { h ^= b; h *= 16777619u; };
    for (const char c : std::string_view("custom-music\x1F")) mix(static_cast<std::uint8_t>(c));
    for (const char c : relative) mix(static_cast<std::uint8_t>(c));
    return h;
}

CustomSongInfo custom_info_from_filename(const std::string& relative) {
    CustomSongInfo info;
    std::string stem = relative;
    const auto slash = stem.find_last_of("/\\");
    if (slash != std::string::npos) stem = stem.substr(slash + 1);
    const auto dot = stem.find_last_of('.');
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    // split on " - "
    std::vector<std::string> parts;
    for (std::size_t at = 0;;) {
        const auto next = stem.find(" - ", at);
        if (next == std::string::npos) { parts.push_back(stem.substr(at)); break; }
        parts.push_back(stem.substr(at, next - at));
        at = next + 3;
    }
    if (parts.size() >= 2 && all_digits(parts[0])) parts.erase(parts.begin()); // leading track number
    if (parts.size() >= 2) {
        info.artist = utf8_to_u16(parts[0]);
        std::string title;
        for (std::size_t i = 1; i < parts.size(); ++i) { if (i > 1) title += " - "; title += parts[i]; }
        info.title = utf8_to_u16(title);
    } else if (!parts.empty() && !parts[0].empty()) {
        info.title = utf8_to_u16(parts[0]);
    }
    // "Title (Album)" suffix, checked on the wide string so non-ASCII titles keep their indices
    if (!info.title.empty() && info.title.back() == u')') {
        const auto open = info.title.find_last_of(u'(');
        if (open != std::u16string::npos && open > 0 && info.title[open - 1] == u' ') {
            info.album = info.title.substr(open + 1, info.title.size() - open - 2);
            info.title = info.title.substr(0, open - 1);
        }
    }
    return info;
}

CustomSongInfo parse_id3v2(std::span<const std::uint8_t> bytes) {
    CustomSongInfo info;
    if (bytes.size() < 10 || bytes[0] != 'I' || bytes[1] != 'D' || bytes[2] != '3') return info;
    const int major = bytes[3];
    const auto flags = bytes[5];
    const std::uint32_t tag_size = syncsafe32(bytes, 6);
    if (tag_size == 0 || 10 + tag_size > bytes.size()) return info;
    std::vector<std::uint8_t> tag(bytes.begin() + 10, bytes.begin() + 10 + tag_size);
    if (flags & 0x80) deunsync(tag); // whole-tag unsynchronisation (v2.2/.3; v2.4 does it per frame)
    std::size_t at = 0;
    if (flags & 0x40) { // extended header
        if (major == 3) { const auto sz = be32(tag, 0); at = 4 + sz; }
        else if (major == 4) { const auto sz = syncsafe32(tag, 0); at = sz; }
        if (at > tag.size()) return info;
    }
    while (at < tag.size()) {
        std::string id;
        std::uint32_t size = 0;
        std::size_t header = 0;
        if (major == 2) {
            if (at + 6 > tag.size()) break;
            id = std::string(reinterpret_cast<const char*>(tag.data() + at), 3);
            size = std::uint32_t(tag[at + 3]) << 16 | std::uint32_t(tag[at + 4]) << 8 | tag[at + 5];
            header = 6;
        } else {
            if (at + 10 > tag.size()) break;
            id = std::string(reinterpret_cast<const char*>(tag.data() + at), 4);
            size = major == 4 ? syncsafe32(tag, at + 4) : be32(tag, at + 4);
            header = 10;
        }
        if (id.empty() || id[0] == '\0') break; // padding
        if (size == 0 || at + header + size > tag.size()) break;
        std::vector<std::uint8_t> frame(tag.begin() + at + header, tag.begin() + at + header + size);
        if (major == 4 && (tag[at + 9] & 0x02)) deunsync(frame); // per-frame unsynchronisation
        if (id == "TIT2" || id == "TT2" || id == "TPE1" || id == "TP1" || id == "TALB" || id == "TAL")
            put_field(info, id, id3_text(frame));
        at += header + size;
    }
    return info;
}

CustomSongInfo parse_vorbis_comment(std::span<const std::uint8_t> bytes) {
    // raw payload: LE32 vendor length, vendor string, LE32 count, then count x (LE32 length + "KEY=value" UTF-8)
    CustomSongInfo info;
    std::size_t at = 0;
    const auto vendor = le32(bytes, at); at += 4;
    if (vendor > bytes.size() || at + vendor > bytes.size()) return info;
    at += vendor;
    const auto count = le32(bytes, at); at += 4;
    for (std::uint32_t i = 0; i < count && at + 4 <= bytes.size(); ++i) {
        const auto len = le32(bytes, at); at += 4;
        if (at + len > bytes.size()) break;
        const std::string_view entry(reinterpret_cast<const char*>(bytes.data() + at), len);
        at += len;
        const auto eq = entry.find('=');
        if (eq == std::string_view::npos) continue;
        const auto key = lower(std::string(entry.substr(0, eq)));
        const auto value = utf8_to_u16(entry.substr(eq + 1));
        if (key == "artist") info.artist = value;
        else if (key == "title") info.title = value;
        else if (key == "album") info.album = value;
    }
    return info;
}

CustomSongInfo parse_riff_info(std::span<const std::uint8_t> bytes) {
    CustomSongInfo info;
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return info;
    std::size_t at = 12;
    while (at + 8 <= bytes.size()) {
        const auto size = le32(bytes, at + 4);
        if (std::memcmp(bytes.data() + at, "LIST", 4) == 0 && at + 12 <= bytes.size() &&
            std::memcmp(bytes.data() + at + 8, "INFO", 4) == 0) {
            std::size_t sub = at + 12;
            const std::size_t end = std::min(bytes.size(), at + 8 + size);
            while (sub + 8 <= end) {
                const auto ssize = le32(bytes, sub + 4);
                if (sub + 8 + ssize > end) break;
                const auto id = std::string_view(reinterpret_cast<const char*>(bytes.data() + sub), 4);
                const auto text = latin1_to_u16(bytes.subspan(sub + 8, ssize));
                if (id == "INAM") info.title = text;
                else if (id == "IART") info.artist = text;
                else if (id == "IPRD") info.album = text;
                sub += 8 + ssize + (ssize & 1);
            }
            return info;
        }
        at += 8 + size + (size & 1);
    }
    return info;
}

CustomSongInfo parse_aiff_tags(std::span<const std::uint8_t> bytes) {
    CustomSongInfo info;
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "FORM", 4) != 0) return info;
    if (std::memcmp(bytes.data() + 8, "AIFF", 4) != 0 && std::memcmp(bytes.data() + 8, "AIFC", 4) != 0) return info;
    std::size_t at = 12;
    while (at + 8 <= bytes.size()) {
        const auto size = be32(bytes, at + 4);
        if (at + 8 + size > bytes.size()) break;
        const auto id = std::string_view(reinterpret_cast<const char*>(bytes.data() + at), 4);
        const auto text = latin1_to_u16(bytes.subspan(at + 8, size));
        if (id == "NAME") info.title = text;
        else if (id == "AUTH") info.artist = text;
        else if (id == "ANNO") info.album = text;
        at += 8 + size + (size & 1);
    }
    return info;
}

CustomSongInfo merge_custom_info(const CustomSongInfo& tags, const CustomSongInfo& fallback) {
    CustomSongInfo out = tags;
    if (out.artist.empty()) out.artist = fallback.artist;
    if (out.title.empty()) out.title = fallback.title;
    if (out.album.empty()) out.album = fallback.album;
    return out;
}

const std::vector<std::string>& custom_music_extensions() {
    static const std::vector<std::string> exts = {
        // decoded in-repo
        ".mp3", ".flac", ".ogg", ".oga", ".wav", ".wave", ".aif", ".aiff", ".aifc",
        // Media Foundation fallback (custom_music_mf.cpp)
        ".m4a", ".mp4", ".aac", ".wma", ".opus", ".ape", ".mp2", ".mpa", ".ac3", ".m4b", ".alac",
    };
    return exts;
}

CustomSongInfo read_embedded_tags(const std::string& ext, std::span<const std::uint8_t> bytes) {
    if (ext == ".mp3") {
        if (bytes.size() >= 3 && bytes[0] == 'I' && bytes[1] == 'D' && bytes[2] == '3') return parse_id3v2(bytes);
        return {}; // ID3v1 (last 128 bytes) is not read: TAG fields are latin1 and frequently wrong
    }
    if (ext == ".flac") {
        if (bytes.size() < 4 || std::memcmp(bytes.data(), "fLaC", 4) != 0) return {};
        std::size_t at = 4;
        while (at + 4 <= bytes.size()) {
            const auto type = bytes[at] & 0x7F;
            const auto last = (bytes[at] & 0x80) != 0;
            const auto len = std::uint32_t(bytes[at + 1]) << 16 | std::uint32_t(bytes[at + 2]) << 8 | bytes[at + 3];
            at += 4;
            if (at + len > bytes.size()) break;
            if (type == 4) return parse_vorbis_comment(bytes.subspan(at, len));
            at += len;
            if (last) break;
        }
        return {};
    }
    if (ext == ".ogg" || ext == ".oga") {
        // pragmatic: the comment packet is the second packet, near the start; find its "\x03vorbis" signature
        const std::size_t limit = std::min<std::size_t>(bytes.size(), 256 * 1024);
        for (std::size_t i = 0; i + 7 <= limit; ++i) {
            if (bytes[i] == 0x03 && std::memcmp(bytes.data() + i + 1, "vorbis", 6) == 0)
                return parse_vorbis_comment(bytes.subspan(i + 7));
        }
        return {};
    }
    if (ext == ".wav" || ext == ".wave") return parse_riff_info(bytes);
    if (ext == ".aif" || ext == ".aiff" || ext == ".aifc") {
        auto info = parse_aiff_tags(bytes);
        if (bytes.size() >= 3 && bytes[0] == 'I' && bytes[1] == 'D' && bytes[2] == '3') {
            const auto id3 = parse_id3v2(bytes); // AIFF files can carry an ID3 chunk instead
            info = merge_custom_info(id3, info);
        }
        return info;
    }
    return {}; // m4a/wma/...: no in-repo tag reader yet (filename fallback applies)
}

std::vector<CustomSong> scan_custom_music(const std::filesystem::path& root, const std::vector<std::uint32_t>& taken) {
    std::vector<CustomSong> out;
    std::vector<std::uint32_t> used = taken;
    std::error_code ec;
    if (root.empty() || !skate3::io::is_directory(root, ec) || ec) return out;
    const auto& exts = custom_music_extensions();
    // the listing carries the long-path ("\\?\") form; the plain form is what relatives, display and MF use
    skate3::io::recursive_directory_iterator it(root, ec), end;
    if (ec) {
        std::cout << "CUSTOM MUSIC cannot list " << root.string() << ": " << ec.message() << '\n';
        return out;
    }
    while (it != end) {
        const auto entry = *it; // copy: the increment invalidates the reference
        it.increment(ec);
        if (ec) { // a folder that cannot be listed ends the iteration; anything else is skipped by the iterator
            std::cout << "CUSTOM MUSIC listing stopped at " << root.string() << ": " << ec.message() << '\n';
            ec.clear();
            continue;
        }
        if (!entry.is_regular_file()) continue;
        const auto plain = skate3::io::plain_path(entry.path());
        const auto ext = lower(plain.extension().string());
        if (std::find(exts.begin(), exts.end(), ext) == exts.end()) continue;
        const std::string relative = plain.lexically_relative(root).generic_string();
        skate3::io::ifstream f(entry.path(), std::ios::binary);
        if (!f) { std::cout << "CUSTOM MUSIC cannot open " << relative << '\n'; continue; }
        const auto bytes = skate3::io::read_rest(f);
        CustomSong song;
        song.path = plain;
        song.relative = relative;
        song.extension = ext;
        song.info = merge_custom_info(read_embedded_tags(ext, bytes), custom_info_from_filename(relative));
        song.id = custom_song_id(relative);
        for (std::uint32_t n = 1; std::find(used.begin(), used.end(), song.id) != used.end(); ++n)
            song.id = custom_song_id(relative + "#" + std::to_string(n));
        used.push_back(song.id);
        out.push_back(std::move(song));
    }
    std::sort(out.begin(), out.end(), [](const CustomSong& a, const CustomSong& b) { return a.relative < b.relative; });
    std::cout << "CUSTOM MUSIC " << out.size() << " song(s) under " << root.string() << '\n';
    return out;
}

} // namespace skate3::viewer::audio
