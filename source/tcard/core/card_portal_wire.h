#pragma once
// Browser-access boundary between TCard and the isolated TCardWeb inner process.
// TCard treats every request as untrusted input: notes are named by id, never by path.
#include <windows.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace tcard_portal {
// Open, Save and Create exist only for the edit mode; TCard refuses them while its own setting is view-only.
// Tags is a read-only question with its own answer, so a TCard or worker without it leaves every other operation unchanged.
enum class Op : uint32_t { List = 1, Get = 2, Open = 3, Save = 4, Create = 5, Delete = 6, SaveMarked = 7, CreateMarked = 8, Tags = 9, SetTags = 10 };
// Held: the note is open in a TCard editor. Blank: the result would empty a note that has text.
// Fixed: the note has formatting, images or rules that the browser's plain editor cannot keep.
// Modal: TCard has a dialog or panel open, or a window is being moved. Store: TCard could not write the note.
// Error: an unexpected failure inside TCard. Busy is left for a locked store and for no answer within the wait.
enum class Status : uint32_t { Okay = 0, Missing = 1, Denied = 2, Invalid = 3, Busy = 4, Held = 5, Blank = 6, Fixed = 7, Modal = 8, Store = 9, Error = 10, Locked = 11 };
inline constexpr uint32_t kRequestLimit = 1u << 19;
// Largest note text (UTF-8 bytes, LF line ends) the browser editor handles, and the title field's byte limit.
inline constexpr size_t kEditLimit = 64 * 1024, kTitleLimit = 1024;
inline constexpr uint32_t kResponseLimit = 32u << 20;
// kFlagLive: the note contains format tokens that TCard keeps current, so a viewer may refetch its body.
// kFlagEditable: set on a single note when the edit mode is on and the note fits the browser editor (size, readable).
// SaveMarked / CreateMarked: Save / Create whose lines are in the marked form (core/card_portal_lines.h).
// Open answers with the note's lines in both forms; the marked form is empty for a note without formatting.
// Status::Locked: the save would alter or remove a line the browser editor cannot express (image, rule, columns).
inline constexpr uint32_t kFlagMarkdown = 1, kFlagRich = 2, kFlagLive = 4, kFlagEditable = 8;
inline constexpr size_t kIdLimit = 128;
// Tags: the request is one wanted tag name (may be empty; "/" stands for the notes without tags). The answer is the accepted name, the tags in use (name, count;
// parents first) and, for each listed note that has tags, its id, its tag names joined by line feeds and whether the wanted tag covers it.
// SetTags (edit mode only): note id, the tag names the page was showing (one per line) and the names typed there
// (comma-separated). TCard applies only the difference, so a tag changed elsewhere meanwhile is not undone.
inline constexpr size_t kTagLimit = 1024, kTagLineLimit = 64 * 1024;

struct Summary {
    std::string id, title, color;
    uint64_t updated = 0; // FILETIME ticks, UTC.
    uint32_t flags = 0;
    uint64_t created = 0; // FILETIME ticks, UTC.
    std::string excerpt;  // Same short text as the app's list tile.
};
struct Note {
    Summary summary;
    std::string font;   // Effective font family of the note in TCard (its own or the default).
    uint64_t size = 0;  // Effective font size in tenths of a point; 0 when unknown.
    std::string text; // Already expanded by TCard; the web side only formats it.
};

struct Writer {
    std::string bytes;
    void Number(uint64_t value) { for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xff)); }
    void Text(std::string_view value) { Number(value.size()); bytes.append(value); }
    void Entry(const Summary& value) { Text(value.id); Text(value.title); Text(value.color); Number(value.updated); Number(value.flags); Number(value.created); Text(value.excerpt); }
};
struct Reader {
    std::string_view bytes;
    size_t at = 0;
    bool Number(uint64_t& value)
    {
        if (bytes.size() - at < 8) return false;
        value = 0;
        for (int i = 0; i < 8; ++i) value |= static_cast<uint64_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
        at += 8; return true;
    }
    bool Text(std::string& value, size_t limit)
    {
        uint64_t size = 0;
        if (!Number(size) || size > limit || bytes.size() - at < size) return false;
        value.assign(bytes.substr(at, static_cast<size_t>(size))); at += static_cast<size_t>(size); return true;
    }
    bool Entry(Summary& value)
    {
        uint64_t flags = 0;
        if (!Text(value.id, kIdLimit) || !Text(value.title, 4096) || !Text(value.color, 32) || !Number(value.updated) || !Number(flags) || flags > 0xff ||
            !Number(value.created) || !Text(value.excerpt, 2048)) return false;
        value.flags = static_cast<uint32_t>(flags); return true;
    }
    bool End() const { return at == bytes.size(); }
};

inline bool ReadAll(HANDLE pipe, void* data, DWORD size)
{
    auto* out = static_cast<BYTE*>(data);
    while (size) {
        DWORD got = 0;
        if (!ReadFile(pipe, out, size, &got, nullptr) || !got) return false;
        out += got; size -= got;
    }
    return true;
}
inline bool WriteAll(HANDLE pipe, const void* data, DWORD size)
{
    const auto* in = static_cast<const BYTE*>(data);
    while (size) {
        DWORD put = 0;
        if (!WriteFile(pipe, in, size, &put, nullptr) || !put) return false;
        in += put; size -= put;
    }
    return true;
}
inline bool ReadFrame(HANDLE pipe, uint32_t& code, std::string& payload, uint32_t limit)
{
    uint32_t header[2]{};
    if (!ReadAll(pipe, header, sizeof(header)) || header[1] > limit) return false;
    code = header[0]; payload.resize(header[1]);
    return !header[1] || ReadAll(pipe, payload.data(), header[1]);
}
inline bool WriteFrame(HANDLE pipe, uint32_t code, std::string_view payload)
{
    if (payload.size() > kResponseLimit) return false;
    const uint32_t header[2]{ code, static_cast<uint32_t>(payload.size()) };
    return WriteAll(pipe, header, sizeof(header)) && (payload.empty() || WriteAll(pipe, payload.data(), header[1]));
}

inline std::string Utf8(std::wstring_view text)
{
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size > 0 ? size : 0), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}
inline std::wstring Wide(std::string_view text)
{
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}
}
