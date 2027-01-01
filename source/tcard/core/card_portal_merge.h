#pragma once
// Line-wise three-way merge for edits that arrive from a browser. The browser returns the text it
// started from (base) together with its edited text (mine); the edit is replayed on the note as it
// is now (current), so changes made elsewhere to other lines are kept. Where both sides changed the
// same lines the browser's version is used; TCard's history keeps the other one.
#include <algorithm>
#include <cwctype>
#include <string>
#include <string_view>
#include <vector>

namespace tcard_portal {
using Lines = std::vector<std::wstring>;
struct LineHunk { size_t start = 0, count = 0; Lines insert; };

// CR LF, LF and CR each end a line; an empty text is one empty line.
inline Lines SplitLines(std::wstring_view text)
{
    Lines lines; lines.emplace_back();
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r' || text[i] == L'\n') {
            if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            lines.emplace_back();
        } else lines.back().push_back(text[i]);
    }
    return lines;
}
inline std::wstring JoinLines(const Lines& lines, std::wstring_view newline)
{
    std::wstring text;
    for (size_t i = 0; i < lines.size(); ++i) { if (i) text.append(newline); text += lines[i]; }
    return text;
}
inline bool BlankLines(const Lines& lines)
{
    for (const auto& line : lines) for (const wchar_t c : line) if (!iswspace(c)) return false;
    return true;
}
// Changed regions that turn before into after. False when the texts differ beyond the fixed work budget.
inline bool DiffLines(const Lines& before, const Lines& after, std::vector<LineHunk>& hunks)
{
    hunks.clear();
    size_t prefix = 0, suffix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) ++prefix;
    while (suffix < before.size() - prefix && suffix < after.size() - prefix && before[before.size() - suffix - 1] == after[after.size() - suffix - 1]) ++suffix;
    const size_t n = before.size() - prefix - suffix, m = after.size() - prefix - suffix;
    if (!n && !m) return true;
    if (!n || !m) { hunks.push_back({ prefix, n, Lines(after.begin() + prefix, after.end() - suffix) }); return true; }
    if ((n + 1) > 4000000 / (m + 1)) return false;
    // Longest common subsequence lengths; the budget above keeps every value below 2001.
    std::vector<unsigned short> lengths((n + 1) * (m + 1));
    const auto at = [&](size_t i, size_t j) -> unsigned short& { return lengths[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;) for (size_t j = m; j-- > 0;)
        at(i, j) = before[prefix + i] == after[prefix + j] ? static_cast<unsigned short>(1 + at(i + 1, j + 1)) : (std::max)(at(i + 1, j), at(i, j + 1));
    size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && before[prefix + i] == after[prefix + j]) { ++i; ++j; continue; }
        LineHunk hunk{ prefix + i, 0, {} };
        while (i < n || j < m) {
            if (i < n && j < m && before[prefix + i] == after[prefix + j]) break;
            if (j < m && (i == n || at(i, j + 1) > at(i + 1, j))) hunk.insert.push_back(after[prefix + j++]);
            else { ++hunk.count; ++i; }
        }
        hunks.push_back(std::move(hunk));
    }
    return true;
}
// Replays the change base -> mine on current. False only when a difference exceeds the work budget.
inline bool MergeLines(const Lines& base, const Lines& mine, const Lines& current, Lines& merged)
{
    if (base == current) { merged = mine; return true; }
    std::vector<LineHunk> theirs, ours;
    if (!DiffLines(base, current, theirs) || !DiffLines(base, mine, ours)) return false;
    // A boundary between base lines, expressed as a position in current. A boundary inside a region that
    // current changed is widened to that region's edge, so an overlapping edit replaces the whole region.
    const auto low = [&](size_t boundary) {
        long long shift = 0;
        for (const auto& hunk : theirs) {
            if (boundary < hunk.start) break;
            if (boundary < hunk.start + hunk.count) return static_cast<size_t>(static_cast<long long>(hunk.start) + shift);
            shift += static_cast<long long>(hunk.insert.size()) - static_cast<long long>(hunk.count);
        }
        return static_cast<size_t>(static_cast<long long>(boundary) + shift);
    };
    const auto high = [&](size_t boundary) {
        long long shift = 0;
        for (const auto& hunk : theirs) {
            if (boundary <= hunk.start) break;
            if (boundary < hunk.start + hunk.count) return static_cast<size_t>(static_cast<long long>(hunk.start) + shift) + hunk.insert.size();
            shift += static_cast<long long>(hunk.insert.size()) - static_cast<long long>(hunk.count);
        }
        return static_cast<size_t>(static_cast<long long>(boundary) + shift);
    };
    merged.clear();
    size_t cursor = 0;
    for (const auto& hunk : ours) {
        const size_t from = (std::min)((std::max)(low(hunk.start), cursor), current.size());
        const size_t to = (std::min)((std::max)(high(hunk.start + hunk.count), from), current.size());
        merged.insert(merged.end(), current.begin() + cursor, current.begin() + from);
        merged.insert(merged.end(), hunk.insert.begin(), hunk.insert.end());
        cursor = to;
    }
    merged.insert(merged.end(), current.begin() + cursor, current.end());
    return true;
}
}
