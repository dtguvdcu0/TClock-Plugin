#pragma once

// Line view of a formatted note for the browser editor. Host independent: it reads and writes the note's own
// formatted source and never touches files, windows or settings.

#include "card_rich.h"
#include "card_portal_merge.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace tcard_portal {

// One line per paragraph. "- " and "N. " at the start of a line mark list items. A paragraph the text view cannot
// express (image, dated rule, columns, a line break inside) is a locked line: it stays exactly as it is while its line
// is unchanged, and a save that alters or removes it is refused.
//
// The same lines exist in a second, marked form that also carries the inline formatting; the browser's tool buttons
// work on it. Grammar of a marked line (a backslash never appears alone):
//   \!text      a locked line, shown as text; never parsed
//   \=          a new dated rule ("today's stopping point"); only ever sent by the browser
//   \*  \#N.    at the start: bullet item, numbered item N
//   \[flags]    the following text has this style: b i u s, cRRGGBB, pN (percent); \[] is the default style
//   \\          a backslash
struct RichLines { Lines lines, marked; std::vector<char> locked; tcard_rich::Document document; };

inline std::wstring MarkLine(const tcard_rich::Paragraph& paragraph)
{
    std::wstring line = paragraph.list == 1 ? L"\\*" : paragraph.list == 2 ? L"\\#" + std::to_wstring(paragraph.number) + L"." : L"";
    tcard_rich::Style at;
    for (const auto& run : paragraph.runs) {
        if (!(run.style == at)) {
            at = run.style; line += L"\\[";
            if (at.marks & tcard_rich::Bold) line += L'b';
            if (at.marks & tcard_rich::Italic) line += L'i';
            if (at.marks & tcard_rich::Underline) line += L'u';
            if (at.marks & tcard_rich::Strike) line += L's';
            if (at.explicitColor) { wchar_t hex[8]{}; swprintf_s(hex, L"c%02X%02X%02X", GetRValue(at.color), GetGValue(at.color), GetBValue(at.color)); line += hex; }
            if (at.percent != 100) line += L'p' + std::to_wstring(at.percent);
            line += L']';
        }
        for (const wchar_t c : run.text) { if (c == L'\\') line += L"\\\\"; else line += c; }
    }
    return line;
}

enum class Marked { Okay, Bad, Locked };
// date: local "YYYY/MM/DD HH:MM:SS", used when the line asks for a new dated rule.
inline Marked ParseMarked(std::wstring_view line, const std::wstring& date, tcard_rich::Paragraph& paragraph)
{
    paragraph = {};
    if (line.rfind(L"\\!", 0) == 0) return Marked::Locked;
    if (line == L"\\=") {
        const auto text = L"-- " + date + L" --";
        if (!tcard_rich::is_checkpoint(text)) return Marked::Bad;
        paragraph.checkpoint = true; tcard_rich::append(paragraph, text, {}); return Marked::Okay;
    }
    size_t i = 0;
    if (line.rfind(L"\\*", 0) == 0) { paragraph.list = 1; i = 2; }
    else if (line.rfind(L"\\#", 0) == 0) {
        size_t end = 2; int number = 0;
        while (end < line.size() && end < 6 && line[end] >= L'0' && line[end] <= L'9') number = number * 10 + (line[end++] - L'0');
        if (end == 2 || end == line.size() || line[end] != L'.' || number < 1) return Marked::Bad;
        paragraph.list = 2; paragraph.number = number; i = end + 1;
    }
    tcard_rich::Style style; std::wstring text;
    const auto flush = [&] { tcard_rich::append(paragraph, std::move(text), style); text.clear(); };
    while (i < line.size()) {
        if (line[i] != L'\\') { text += line[i++]; continue; }
        if (i + 1 == line.size()) return Marked::Bad;
        if (line[i + 1] == L'\\') { text += L'\\'; i += 2; continue; }
        if (line[i + 1] != L'[') return Marked::Bad;
        flush(); style = {}; i += 2;
        for (;; ++i) {
            if (i == line.size()) return Marked::Bad;
            const wchar_t c = line[i];
            if (c == L']') { ++i; break; }
            if (c == L'b') style.marks |= tcard_rich::Bold;
            else if (c == L'i') style.marks |= tcard_rich::Italic;
            else if (c == L'u') style.marks |= tcard_rich::Underline;
            else if (c == L's') style.marks |= tcard_rich::Strike;
            else if (c == L'c') {
                if (i + 6 >= line.size()) return Marked::Bad;
                unsigned value = 0;
                for (int k = 1; k <= 6; ++k) { const wchar_t h = line[i + k]; const int d = h >= L'0' && h <= L'9' ? h - L'0' : h >= L'A' && h <= L'F' ? h - L'A' + 10 : h >= L'a' && h <= L'f' ? h - L'a' + 10 : -1; if (d < 0) return Marked::Bad; value = value * 16 + static_cast<unsigned>(d); }
                style.color = RGB((value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff); style.explicitColor = true; i += 6;
            }
            else if (c == L'p') {
                int percent = 0, digits = 0;
                while (i + 1 < line.size() && digits < 4 && line[i + 1] >= L'0' && line[i + 1] <= L'9') { percent = percent * 10 + (line[++i] - L'0'); ++digits; }
                if (!digits || percent < 10 || percent > 1000) return Marked::Bad;
                style.percent = percent;
            }
            else return Marked::Bad;
        }
    }
    flush();
    return Marked::Okay;
}

inline void ReadRich(std::wstring_view source, std::wstring_view imageMark, RichLines& view)
{
    view = {};
    view.document = tcard_rich::parse(source);
    if (view.document.paragraphs.empty()) view.document.paragraphs.emplace_back();
    for (const auto& paragraph : view.document.paragraphs) {
        bool locked = paragraph.checkpoint || paragraph.columns != 1;
        std::wstring line = paragraph.list == 1 ? L"- " : paragraph.list == 2 ? std::to_wstring(paragraph.number) + L". " : L"";
        for (const auto& run : paragraph.runs) {
            if (!run.image.empty()) { locked = true; line += imageMark; continue; }
            for (const wchar_t c : run.text) { if (c == L'\r' || c == L'\n' || c == L'\v') { locked = true; line += L" \u23CE "; } else line += c; }
        }
        // A dated rule is shown with the same dash on both sides, whatever its stored text uses.
        if (paragraph.checkpoint && tcard_rich::is_checkpoint(line)) line = L"\u2500\u2500 " + line.substr(3, 19) + L" \u2500\u2500";
        view.marked.push_back(locked ? L"\\!" + line : MarkLine(paragraph));
        view.lines.push_back(std::move(line)); view.locked.push_back(locked ? 1 : 0);
    }
}

// A changed or new line becomes a paragraph of its text. When it replaces exactly one line whose text had one style
// throughout (a heading, a coloured line), it keeps that style.
inline tcard_rich::Paragraph LineParagraph(std::wstring text, const tcard_rich::Paragraph* replaced)
{
    tcard_rich::Paragraph paragraph;
    size_t digits = 0;
    while (digits < text.size() && digits < 4 && text[digits] >= L'0' && text[digits] <= L'9') ++digits;
    if (text.rfind(L"- ", 0) == 0) { paragraph.list = 1; text.erase(0, 2); }
    else if (digits && text.compare(digits, 2, L". ") == 0) { paragraph.list = 2; paragraph.number = (std::max)(1, _wtoi(text.substr(0, digits).c_str())); text.erase(0, digits + 2); }
    tcard_rich::Style style;
    if (replaced && !replaced->runs.empty() &&
        std::all_of(replaced->runs.begin(), replaced->runs.end(), [&](const auto& run) { return run.image.empty() && run.style == replaced->runs.front().style; })) style = replaced->runs.front().style;
    tcard_rich::append(paragraph, std::move(text), style);
    return paragraph;
}

enum class Composed { Okay, Budget, Locked, Bad };
// The note's new source for the given lines. Lines that did not change keep their paragraph, formatting included.
// marked: the lines are in the marked form, and changed lines take their formatting from their marks.
inline Composed ComposeRich(const RichLines& view, const Lines& lines, std::wstring& source, bool marked = false, const std::wstring& date = {})
{
    std::vector<LineHunk> hunks;
    if (!DiffLines(marked ? view.marked : view.lines, lines, hunks)) return Composed::Budget;
    const auto& paragraphs = view.document.paragraphs;
    tcard_rich::Document next; size_t at = 0;
    for (const auto& hunk : hunks) {
        if (hunk.start < at || hunk.start + hunk.count > paragraphs.size()) return Composed::Budget;
        for (; at < hunk.start; ++at) next.paragraphs.push_back(paragraphs[at]);
        for (size_t i = 0; i < hunk.count; ++i) if (view.locked[hunk.start + i]) return Composed::Locked;
        for (size_t i = 0; i < hunk.insert.size(); ++i) {
            if (!marked) { next.paragraphs.push_back(LineParagraph(hunk.insert[i], hunk.count == hunk.insert.size() ? &paragraphs[hunk.start + i] : nullptr)); continue; }
            tcard_rich::Paragraph paragraph;
            const auto parsed = ParseMarked(hunk.insert[i], date, paragraph);
            if (parsed != Marked::Okay) return parsed == Marked::Locked ? Composed::Locked : Composed::Bad;
            next.paragraphs.push_back(std::move(paragraph));
        }
        at = hunk.start + hunk.count;
    }
    for (; at < paragraphs.size(); ++at) next.paragraphs.push_back(paragraphs[at]);
    if (next.paragraphs.empty()) next.paragraphs.emplace_back();
    source = tcard_rich::serialize(next);
    return Composed::Okay;
}

}
