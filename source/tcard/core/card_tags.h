#pragma once
#include "tcard_core.h"
#include "card_assets.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Tags: an optional store of its own beside the notes. It is not part of card.json or of the
// operation journal, both of which are rebuilt from known fields by every build, so a build without
// tag support leaves this store alone and never states "no tags". A name may contain '/' to show as
// a hierarchy; the stored value is a plain string. Each (note, tag) pair keeps its last decision with
// a stamp, including removals, so that merging two stores is commutative and cannot resurrect a tag.
namespace tcard_tags {
constexpr size_t maxName = 64, maxDepth = 4, maxPerNote = 32, maxNotes = 20000, maxEntries = 200000;
constexpr wchar_t lane[] = L"_tags", leaf[] = L"notes.json";

struct Entry {
    std::wstring name; // As typed (normalized); the map key is Key(name).
    bool on = false;
    uint64_t time = 0; // Stamp of the decision: wall-clock milliseconds, never below what the store has seen.
    bool operator==(const Entry&) const = default;
};
using Note = std::map<std::wstring, Entry>;
struct Store {
    std::map<std::wstring, Note> notes; // By note id.
    bool operator==(const Store&) const = default;
};

inline bool Space(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\u3000' || c == L'\u00a0'; }
inline bool Separator(wchar_t c) { return c == L',' || c == L'\uff0c' || c == L'\u3001'; }
inline std::wstring Trim(std::wstring_view text)
{
    size_t first = 0, last = text.size();
    while (first < last && Space(text[first])) ++first;
    while (last > first && Space(text[last - 1])) --last;
    return std::wstring(text.substr(first, last - first));
}
// One tag name: spaces inside a segment are kept, spaces around a segment and empty segments are dropped.
// Returns an empty string for a name that cannot be used.
inline std::wstring Normalize(std::wstring_view raw)
{
    std::wstring result; size_t depth = 0, start = 0;
    for (const wchar_t c : raw) if (c < 32 || c == 127 || Separator(c)) return {};
    for (;;) {
        const auto end = raw.find(L'/', start);
        const auto segment = Trim(raw.substr(start, end == std::wstring_view::npos ? end : end - start));
        if (!segment.empty()) { if (++depth > maxDepth) return {}; if (!result.empty()) result += L'/'; result += segment; }
        if (end == std::wstring_view::npos) break;
        start = end + 1;
    }
    return result.size() > maxName ? std::wstring() : result;
}
// Comparison form: the same tag regardless of letter case.
inline std::wstring Key(const std::wstring& name)
{
    if (name.empty()) return {};
    std::wstring lower(name.size(), L'\0');
    const int count = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, name.data(), static_cast<int>(name.size()), lower.data(), static_cast<int>(lower.size()), nullptr, nullptr, 0);
    if (count <= 0) return name;
    lower.resize(static_cast<size_t>(count)); return lower;
}
// Several names in one input, separated by ',' (also the full-width comma and the ideographic comma).
inline std::vector<std::wstring> Split(std::wstring_view input)
{
    std::vector<std::wstring> names; std::set<std::wstring> seen; size_t start = 0;
    for (size_t i = 0; i <= input.size(); ++i) {
        if (i < input.size() && !Separator(input[i])) continue;
        const auto name = Normalize(input.substr(start, i - start)); start = i + 1;
        if (!name.empty() && seen.insert(Key(name)).second) names.push_back(name);
    }
    return names;
}
inline uint64_t Now()
{
    FILETIME time{}; GetSystemTimeAsFileTime(&time);
    ULARGE_INTEGER ticks{}; ticks.LowPart = time.dwLowDateTime; ticks.HighPart = time.dwHighDateTime; return ticks.QuadPart / 10000;
}
// Stamp for the next local decision(s): later than everything this store has seen, whatever the clock says.
inline uint64_t Stamp(const Store& store, uint64_t now = Now())
{
    uint64_t latest = 0;
    for (const auto& [id, note] : store.notes) for (const auto& [key, entry] : note) latest = (std::max)(latest, entry.time);
    return (std::max)(now, latest + 1);
}
inline size_t Count(const Note& note) { return static_cast<size_t>(std::count_if(note.begin(), note.end(), [](const auto& item) { return item.second.on; })); }
// Returns false for an unusable name or a full note; an unchanged decision keeps its stamp.
inline bool Set(Store& store, const std::wstring& note, std::wstring_view raw, bool on, uint64_t stamp)
{
    const auto name = Normalize(raw); if (name.empty() || note.empty()) return false;
    const auto key = Key(name); auto found = store.notes.find(note);
    if (found == store.notes.end()) { if (!on) return true; if (store.notes.size() >= maxNotes) return false; found = store.notes.emplace(note, Note{}).first; }
    auto& entries = found->second; const auto entry = entries.find(key);
    if (entry != entries.end() && entry->second.on == on) return true;
    if (on && Count(entries) >= maxPerNote) return false;
    if (entry == entries.end()) { if (!on) return true; entries.emplace(key, Entry{name, true, stamp}); }
    else { entry->second.on = on; entry->second.time = stamp; if (on) entry->second.name = name; }
    return true;
}
inline std::vector<std::wstring> Names(const Store& store, const std::wstring& note)
{
    std::vector<std::wstring> names; const auto found = store.notes.find(note);
    if (found != store.notes.end()) for (const auto& [key, entry] : found->second) if (entry.on) names.push_back(entry.name);
    return names;
}
// A tag is under a filter when it is that tag or one of its children ("work" covers "work/minutes").
inline bool Under(const std::wstring& key, const std::wstring& parent)
{
    return key == parent || (key.size() > parent.size() && key.compare(0, parent.size(), parent) == 0 && key[parent.size()] == L'/');
}
inline bool Has(const Store& store, const std::wstring& note, const std::wstring& filterKey)
{
    const auto found = store.notes.find(note); if (found == store.notes.end()) return false;
    return std::any_of(found->second.begin(), found->second.end(), [&](const auto& item) { return item.second.on && Under(item.first, filterKey); });
}
struct Used { std::wstring name; size_t count = 0; };
// Tags in use, by key; with ids given, only those notes count (for example the notes that are not deleted).
inline std::map<std::wstring, Used> Catalog(const Store& store, const std::set<std::wstring>* ids = nullptr)
{
    std::map<std::wstring, Used> result;
    for (const auto& [id, note] : store.notes) {
        if (ids && !ids->contains(id)) continue;
        for (const auto& [key, entry] : note) if (entry.on) { auto& used = result[key]; if (used.name.empty()) used.name = entry.name; ++used.count; }
    }
    return result;
}
// The later decision wins; on a tie a removal wins, then the smaller name, so the result does not depend on the order.
inline bool Wins(const Entry& candidate, const Entry& current)
{
    if (candidate.time != current.time) return candidate.time > current.time;
    if (candidate.on != current.on) return !candidate.on;
    return candidate.name < current.name;
}
// Returns true when `into` changed. Entries that exceed the bounds are ignored, never a reason to drop others.
inline bool Merge(Store& into, const Store& other)
{
    bool changed = false;
    for (const auto& [id, note] : other.notes) {
        auto found = into.notes.find(id);
        if (found == into.notes.end()) { if (into.notes.size() >= maxNotes) continue; found = into.notes.emplace(id, Note{}).first; }
        for (const auto& [key, entry] : note) {
            const auto current = found->second.find(key);
            if (current == found->second.end()) { found->second.emplace(key, entry); changed = true; }
            else if (!(entry == current->second) && Wins(entry, current->second)) { current->second = entry; changed = true; }
        }
    }
    return changed;
}
// Moves every tag under `fromKey` to `to` (children keep their tail); an empty `to` removes them. Returns the number of notes changed.
inline size_t Rename(Store& store, const std::wstring& fromKey, std::wstring_view to, uint64_t stamp)
{
    const auto target = Normalize(to); size_t notes = 0;
    for (auto& [id, note] : store.notes) {
        std::vector<std::pair<std::wstring, std::wstring>> moves;
        for (const auto& [key, entry] : note) if (entry.on && Under(key, fromKey)) moves.emplace_back(key, target.empty() ? std::wstring() : Normalize(target + entry.name.substr(fromKey.size())));
        if (moves.empty()) continue;
        for (const auto& [key, next] : moves) {
            if (!next.empty() && Key(next) == key) { note[key].name = next; note[key].time = stamp; continue; }
            note[key].on = false; note[key].time = stamp;
            if (next.empty()) continue;
            auto& entry = note[Key(next)]; entry.name = next; entry.on = true; entry.time = stamp;
        }
        ++notes;
    }
    return notes;
}

using winrt::Windows::Data::Json::JsonArray;
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValue;
inline std::wstring Encode(const Store& store)
{
    JsonObject notes;
    for (const auto& [id, note] : store.notes) {
        JsonArray entries;
        for (const auto& [key, entry] : note) {
            JsonObject item; item.Insert(L"Name", JsonValue::CreateStringValue(entry.name)); item.Insert(L"On", JsonValue::CreateBooleanValue(entry.on));
            item.Insert(L"Time", JsonValue::CreateStringValue(std::to_wstring(entry.time))); entries.Append(item);
        }
        if (entries.Size()) notes.Insert(id, entries);
    }
    JsonObject root; root.Insert(L"Version", JsonValue::CreateNumberValue(1)); root.Insert(L"Notes", notes);
    return std::wstring(root.Stringify());
}
// Strict: an unknown version or a malformed entry fails the whole read, so a caller never saves over what it could not read.
inline bool Decode(const std::wstring& text, Store& store)
{
    store = {};
    try {
        const auto root = JsonObject::Parse(text);
        if (root.GetNamedNumber(L"Version") != 1) return false;
        size_t total = 0;
        for (const auto& pair : root.GetNamedObject(L"Notes")) {
            const std::wstring id(pair.Key()); if (id.empty() || id.size() > 200 || store.notes.size() >= maxNotes) return false;
            Note note;
            for (const auto& value : pair.Value().GetArray()) {
                const auto item = value.GetObject(); const std::wstring name(item.GetNamedString(L"Name")), time(item.GetNamedString(L"Time"));
                if (name.empty() || Normalize(name) != name || time.empty() || time.size() > 20 || time.find_first_not_of(L"0123456789") != std::wstring::npos) return false;
                Entry entry{name, item.GetNamedBoolean(L"On"), std::stoull(time)};
                if (++total > maxEntries || !note.emplace(Key(name), std::move(entry)).second) return false;
            }
            if (Count(note) > maxPerNote) return false;
            if (!note.empty()) store.notes.emplace(id, std::move(note));
        }
        return true;
    } catch (...) { store = {}; return false; }
}
// Order-independent identity of the whole store, for comparing two stores without sending them.
inline std::wstring Digest(const Store& store)
{
    std::wstring text = L"TCard.Tags.v1\n";
    for (const auto& [id, note] : store.notes) for (const auto& [key, entry] : note) {
        text += id; text += L'\x1f'; text += key; text += L'\x1f'; text += entry.name; text += L'\x1f'; text += entry.on ? L'1' : L'0'; text += L'\x1f'; text += std::to_wstring(entry.time); text += L'\n';
    }
    return tcard_asset::hash(tcard_asset::encode(text));
}
// The store lives in the visible note directory, so it follows that directory through encryption,
// key changes and the copies made for incoming synchronization, and stays behind on a replacement.
inline std::wstring Folder(const std::wstring& storagePath)
{
    auto path = tcard::CardDirectory(storagePath, L"_sync"); path.resize(path.size() - 6); return path + L"\\" + lane;
}
// A missing store is an empty one. A store that exists but cannot be read returns false: do not save then.
inline bool Load(const std::wstring& storagePath, Store& store)
{
    store = {};
    const auto folder = Folder(storagePath), file = folder + L"\\" + leaf;
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) { const auto error = GetLastError(); return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }
    std::vector<BYTE> bytes;
    return tcard_asset::read(folder, leaf, bytes) && Decode(tcard_asset::decode(bytes), store);
}
inline bool Save(const std::wstring& storagePath, const Store& store)
{
    const auto folder = Folder(storagePath);
    { tcard_asset::File directory(tcard_asset::open_dir(folder, true)); if (!directory) return false; }
    if (!tcard_asset::publish(folder, leaf, tcard_asset::encode(Encode(store)))) return false;
    Store verified; return Load(storagePath, verified) && verified == store;
}
}
