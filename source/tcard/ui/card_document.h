#pragma once
#include "card_images.h"
#include "card_image_actions.h"
#include "card_fonts.h"
#include "../core/card_assets.h"
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <string_view>
#ifndef MD4C_USE_UTF16
#define MD4C_USE_UTF16
#endif
#include "../third_party/md4c/local/src/md4c.h"
extern "C" {
#include "../third_party/md4c/local/src/entity.h"
}
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

namespace tcard_md {
// RTF is presentation only. Never recover editable Markdown from this document.
inline std::string rtf_text(std::wstring_view text)
{
    std::string out;
    for (wchar_t c : text) {
        if (c == L'\\' || c == L'{' || c == L'}') { out += '\\'; out += static_cast<char>(c); }
        else if (c == L'\n') out += "\\line ";
        else if (c == L'\r') {}
        else if (c == L'\t') out += "\\tab ";
        else if (c >= 32 && c < 127) out += static_cast<char>(c);
        else out += "\\u" + std::to_string(static_cast<short>(c)) + "?";
    }
    return out;
}
// Font-table name. RichEdit does not take \u escapes there (the name turns into document text), so the name is written as UTF-8 and the
// document is streamed in as UTF-8; everything else in the document is ASCII.
inline std::string rtf_face(const std::wstring& family)
{
    std::wstring name = family.empty() ? L"Segoe UI" : family;
    for (const wchar_t c : name) if (c < 32 || c == L';' || c == L'\\' || c == L'{' || c == L'}' || c == 127) { name = L"Segoe UI"; break; }
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) return "Segoe UI";
    std::string out(static_cast<size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), out.data(), count, nullptr, nullptr);
    return out;
}
// Code text: East Asian characters get the fixed-pitch face (\f2) because the code face has no such glyphs and the fallback face is proportional.
inline std::string rtf_code(std::wstring_view text)
{
    std::string out; size_t at = 0;
    const auto wide = [](wchar_t c) { return c >= 0x2E80 && !(c >= 0xD800 && c <= 0xDFFF); };
    while (at < text.size()) {
        size_t end = at; const bool east = wide(text[at]);
        while (end < text.size() && wide(text[end]) == east) ++end;
        const auto part = rtf_text(text.substr(at, end - at));
        out += east ? "{\\f2 " + part + "}" : part; at = end;
    }
    return out;
}
inline void codepoint(std::wstring& out, unsigned value)
{
    if (!value || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) value = 0xfffd;
    if (value < 0x10000) out += static_cast<wchar_t>(value);
    else { value -= 0x10000; out += static_cast<wchar_t>(0xd800 + (value >> 10)); out += static_cast<wchar_t>(0xdc00 + (value & 1023)); }
}
inline std::wstring entity(std::wstring_view value)
{
    std::wstring result;
    if (value.size() > 3 && value[1] == L'#') {
        const bool hex = value[2] == L'x' || value[2] == L'X'; unsigned number = 0;
        for (size_t i = hex ? 3 : 2; i + 1 < value.size(); ++i) {
            const wchar_t c = value[i];
            const unsigned digit = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : 99;
            if (digit >= (hex ? 16u : 10u) || number > 0x10ffff) return L"\ufffd";
            number = number * (hex ? 16 : 10) + digit;
        }
        codepoint(result, number);
    } else {
        std::string name;
        for (wchar_t c : value) { if (c > 127) return std::wstring(value); name += static_cast<char>(c); }
        const auto* found = entity_lookup(name.data(), name.size());
        if (!found) return std::wstring(value);
        codepoint(result, found->codepoints[0]); if (found->codepoints[1]) codepoint(result, found->codepoints[1]);
    }
    return result;
}
inline std::wstring attribute(const MD_ATTRIBUTE& value)
{
    std::wstring out;
    for (size_t i = 0; value.size && value.substr_offsets[i] < value.size; ++i) {
        const auto start = value.substr_offsets[i], end = value.substr_offsets[i + 1];
        const std::wstring_view part(value.text + start, end - start);
        out += value.substr_types[i] == MD_TEXT_ENTITY ? entity(part) : value.substr_types[i] == MD_TEXT_NULLCHAR ? L"\ufffd" : std::wstring(part);
    }
    return out;
}
inline std::wstring safe_link(const std::wstring& link)
{
    if (link.empty() || link.size() > 8192) return {};
    for (wchar_t c : link) if (c < 32 || c == L'"' || c == L'\\') return {};
    if (link[0] == L'#') return link;
    return tcard_clip::url(link, L"");
}
struct List { bool ordered = false; unsigned next = 1; bool tight = true; };
// text: what the anchored paragraph starts with (a heading: all of it). The place in the control is looked up on demand.
struct Anchor { std::wstring id, text; bool whole = false; LONG position = -1; };
inline std::wstring slug(const std::wstring& text)
{
    std::wstring out;
    for (wchar_t c : text) {
        if (iswspace(c)) out += L'-';
        else if (iswalnum(c) || c == L'-' || c == L'_' || c >= 128) out += static_cast<wchar_t>(towlower(c));
    }
    return out;
}
struct Document {
    std::string rtf;
    std::vector<std::wstring> images;
    std::vector<int> imageWidths;
    std::vector<int> imageSizes;
    std::wstring imageMarker = L"\uf8ff"; // one private-use character that the text does not contain
    size_t headingAnchor = 0;
    std::vector<Anchor> anchors;
    std::wstring heading, htmlBlock;
    std::vector<std::wstring> htmlStyles;
    bool inHeading = false, inHtml = false;
    int htmlDepth = 0;
    int body = 28, width = 3600, quote = 0, imageDepth = 0;
    unsigned columns = 0;
    bool itemStart = false, cell = false, imageLinked = false, lineOpen = false, tables = false;
    std::vector<List> lists;
    std::vector<bool> links;
    // Per open link: where it starts in the document, where its text starts, and how much was put in front of it.
    struct Span { size_t start = 0, fill = 0, moved = 0; };
    std::vector<Span> spans;
    // Ballot boxes in the order they are written, each with its place in the Markdown source (-1: not a place in the source itself).
    std::vector<LONG> boxes;
    const wchar_t* base = nullptr; size_t baseSize = 0;
    void note_boxes(std::wstring_view shown, const wchar_t* origin) {
        const auto first = reinterpret_cast<uintptr_t>(base), from = reinterpret_cast<uintptr_t>(origin);
        const bool inside = base && origin && from >= first && from + shown.size() * sizeof(wchar_t) <= first + baseSize * sizeof(wchar_t);
        for (size_t i = 0; i < shown.size(); ++i) if (shown[i] == L'\u2610' || shown[i] == L'\u2611') boxes.push_back(inside ? static_cast<LONG>((from - first) / sizeof(wchar_t) + i) : -1);
    }
    void paragraph(bool tight = false) {
        if (lineOpen && !cell) rtf += "\\par ";
        lineOpen = true;
        rtf += "\\pard\\plain\\f0\\fs" + std::to_string(body) + "\\cf0";
        if (cell) rtf += "\\intbl";
        rtf += "\\li" + std::to_string(quote * 240 + static_cast<int>(lists.size()) * 360);
        rtf += tight ? "\\sa0 " : "\\sa120 ";
    }
    void link(const std::wstring& target) {
        const auto safe = safe_link(target); links.push_back(!safe.empty()); spans.push_back({rtf.size(), 0, 0});
        rtf += safe.empty() ? "{" : "{\\field{\\*\\fldinst HYPERLINK \"" + rtf_text(safe) + "\"}{\\fldrslt\\ul\\cf1 "; note_boxes(safe, nullptr); spans.back().fill = rtf.size();
    }
    void end_link() {
        // A link whose only content was a picture (now in front of it) would show its address as its text.
        if (links.back() && spans.back().moved && rtf.find_first_not_of("{}", spans.back().fill) == std::string::npos) rtf += rtf_text(L"\u2197");
        rtf += links.back() ? "}}" : "}"; links.pop_back(); spans.pop_back();
    }
    void anchor(const std::wstring& id, const std::wstring& text = {}) { anchors.push_back({id, text}); }
    void close_html() { while (!htmlStyles.empty()) { rtf += "}"; htmlStyles.pop_back(); } }
    int parse(const std::wstring& source) {
        if (!htmlDepth) { base = source.data(); baseSize = source.size(); }
        MD_PARSER parser{};
        parser.flags = MD_FLAG_TABLES | MD_FLAG_TASKLISTS | MD_FLAG_STRIKETHROUGH | MD_FLAG_PERMISSIVEAUTOLINKS | MD_FLAG_FOOTNOTES | MD_FLAG_ADMONITIONS;
        parser.enter_block = enter_block; parser.leave_block = leave_block;
        parser.enter_span = enter_span; parser.leave_span = leave_span; parser.text = text;
        return md_parse(source.data(), static_cast<MD_SIZE>(source.size()), &parser, this);
    }
    static int enter_block(MD_BLOCKTYPE type, void* detail, void* data) {
        auto& d = *static_cast<Document*>(data);
        if (d.lists.size() > 128 || d.quote > 128 || d.rtf.size() > 32 * 1024 * 1024) return 1;
        switch (type) {
        case MD_BLOCK_QUOTE: ++d.quote; break;
        case MD_BLOCK_UL: d.lists.push_back({false, 1, static_cast<MD_BLOCK_UL_DETAIL*>(detail)->is_tight != 0}); break;
        case MD_BLOCK_OL: { auto* p = static_cast<MD_BLOCK_OL_DETAIL*>(detail); d.lists.push_back({true, p->start, p->is_tight != 0}); break; }
        case MD_BLOCK_LI: {
            d.paragraph(d.lists.back().tight);
            d.rtf += "\\fi-300\\tx" + std::to_string(d.quote * 240 + static_cast<int>(d.lists.size()) * 360) + " ";
            const auto* li = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
            const std::wstring marker = li->is_task ? (li->task_mark == L' ' ? L"\u2610" : L"\u2611") : d.lists.back().ordered ? std::to_wstring(d.lists.back().next++) + L"." : L"\u2022";
            if (li->is_task) d.boxes.push_back(d.htmlDepth == 0 && li->task_mark_offset < d.baseSize ? static_cast<LONG>(li->task_mark_offset) : -1);
            d.rtf += rtf_text(marker) + "\\tab "; d.itemStart = true; break;
        }
        case MD_BLOCK_P: if (!d.itemStart) d.paragraph(!d.lists.empty() && d.lists.back().tight); d.itemStart = false; break;
        case MD_BLOCK_H: {
            d.heading.clear(); d.inHeading = true;
            d.paragraph(); const int scale[] = {160, 140, 125, 115, 108, 100};
            d.rtf += "{\\b\\fs" + std::to_string(d.body * scale[static_cast<MD_BLOCK_H_DETAIL*>(detail)->level - 1] / 100) + " ";
            d.headingAnchor = d.anchors.size(); d.anchor(L""); break;
        }
        case MD_BLOCK_CODE: d.paragraph(); d.rtf += "{\\f1\\highlight2\\cf4 "; break;
        case MD_BLOCK_HTML: d.inHtml = true; d.htmlBlock.clear(); break;
        case MD_BLOCK_HR: d.paragraph(); d.rtf += "\\brdrb\\brdrs\\brdrw10\\brdrcf3 \\par "; d.lineOpen = false; break;
        case MD_BLOCK_TABLE: d.columns = static_cast<MD_BLOCK_TABLE_DETAIL*>(detail)->col_count; if (!d.columns || d.columns > 64) return 1; break;
        case MD_BLOCK_TR:
            d.rtf += "\\trowd\\trgaph60\\trleft0"; d.tables = true;
            for (unsigned i = 1; i <= d.columns; ++i)
                d.rtf += "\\clvertalt\\clbrdrt\\brdrs\\brdrw8\\brdrcf3\\clbrdrl\\brdrs\\brdrw8\\brdrcf3\\clbrdrb\\brdrs\\brdrw8\\brdrcf3\\clbrdrr\\brdrs\\brdrw8\\brdrcf3\\cellx" + std::to_string(d.width * i / d.columns);
            d.rtf += " "; break;
        case MD_BLOCK_TH: case MD_BLOCK_TD: {
            d.cell = true; d.paragraph(true); const auto align = static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align;
            d.rtf += align == MD_ALIGN_CENTER ? "\\qc " : align == MD_ALIGN_RIGHT ? "\\qr " : "\\ql ";
            if (type == MD_BLOCK_TH) d.rtf += "\\b "; break;
        }
        case MD_BLOCK_FOOTNOTE_DEF_SECTION: d.paragraph(); d.rtf += "\\brdrt\\brdrs\\brdrw8\\brdrcf3 \\par "; break;
        case MD_BLOCK_FOOTNOTE_DEF: {
            const auto id = std::to_wstring(static_cast<MD_BLOCK_FOOTNOTE_DEF_DETAIL*>(detail)->id);
            d.paragraph(); d.anchor(L"fn-" + id, L"[" + id + L"] "); d.rtf += rtf_text(L"[" + id + L"] "); d.itemStart = true; break;
        }
        case MD_BLOCK_ADMONITION: { const auto kind = attribute(static_cast<MD_BLOCK_ADMONITION_DETAIL*>(detail)->type); d.note_boxes(kind, nullptr); d.paragraph(); d.rtf += "{\\b " + rtf_text(kind) + "}\\par "; ++d.quote; break; }
        default: break;
        }
        return 0;
    }
    static int leave_block(MD_BLOCKTYPE type, void*, void* data) {
        auto& d = *static_cast<Document*>(data);
        switch (type) {
        case MD_BLOCK_QUOTE: case MD_BLOCK_ADMONITION: --d.quote; break;
        case MD_BLOCK_UL: case MD_BLOCK_OL: d.lists.pop_back(); break;
        case MD_BLOCK_H: {
            const auto base = slug(d.heading); auto id = base; unsigned suffix = 0;
            while (std::any_of(d.anchors.begin(), d.anchors.end(), [&](const Anchor& a) { return &a != &d.anchors[d.headingAnchor] && a.id == id; })) id = base + L"-" + std::to_wstring(++suffix);
            d.anchors[d.headingAnchor].id = id; d.anchors[d.headingAnchor].text = d.heading; d.anchors[d.headingAnchor].whole = true; d.inHeading = false; d.close_html(); d.rtf += "}\\par "; d.lineOpen = false; break;
        }
        case MD_BLOCK_CODE: d.rtf += "}\\par "; d.lineOpen = false; break;
        case MD_BLOCK_P: d.close_html(); d.rtf += "\\par "; d.lineOpen = false; break;
        case MD_BLOCK_HTML: {
            d.inHtml = false; const auto html = std::move(d.htmlBlock);
            if (d.htmlDepth >= 8) { d.paragraph(); d.note_boxes(html, nullptr); d.rtf += rtf_text(html) + "\\par "; d.lineOpen = false; break; }
            ++d.htmlDepth;
            try { const auto converted = tcard_clip::html(html); if (d.parse(converted.source)) return 1; }
            catch (const std::exception&) { return 1; }
            --d.htmlDepth; break;
        }
        case MD_BLOCK_LI: d.close_html(); if (d.lineOpen) d.rtf += "\\par "; d.itemStart = false; d.lineOpen = false; break;
        case MD_BLOCK_TH: case MD_BLOCK_TD: d.rtf += "\\cell "; d.cell = false; d.lineOpen = false; break;
        case MD_BLOCK_TR: d.rtf += "\\row "; break;
        case MD_BLOCK_TABLE: d.columns = 0; d.paragraph(true); d.lineOpen = false; break;
        default: break;
        }
        return 0;
    }
    static int enter_span(MD_SPANTYPE type, void* detail, void* data) {
        auto& d = *static_cast<Document*>(data);
        if (d.imageDepth) { if (type == MD_SPAN_IMG) ++d.imageDepth; return 0; }
        switch (type) {
        case MD_SPAN_EM: d.rtf += "{\\i "; break;
        case MD_SPAN_STRONG: d.rtf += "{\\b "; break;
        case MD_SPAN_DEL: d.rtf += "{\\strike "; break;
        case MD_SPAN_CODE: d.rtf += "{\\f1\\highlight2\\cf4 "; break;
        case MD_SPAN_A: d.link(attribute(static_cast<MD_SPAN_A_DETAIL*>(detail)->href)); break;
        case MD_SPAN_IMG: {
            const auto uri = attribute(static_cast<MD_SPAN_IMG_DETAIL*>(detail)->src);
            d.imageLinked = !((uri.rfind(L"data:image/", 0) == 0 || tcard_asset::relative(uri, true)));
            if (!d.imageLinked) {
                d.images.push_back(uri);
                const auto title=attribute(static_cast<MD_SPAN_IMG_DETAIL*>(detail)->title);const auto marker=title.rfind(L"[tcard-size:");int requested=0;
                if(marker!=std::wstring::npos&&title.back()==L']'){const auto digits=title.substr(marker+12,title.size()-marker-13);if(!digits.empty()&&digits.size()<=4&&digits.find_first_not_of(L"0123456789")==std::wstring::npos)requested=std::clamp(_wtoi(digits.c_str()),0,8192);}
                d.imageSizes.push_back(requested);
                d.imageWidths.push_back((std::max)(120, d.width / static_cast<int>(d.cell && d.columns ? d.columns : 1) - 240));
                // A picture inside a link: the control cannot swap the marker for the picture inside a hyperlink field (a stray
                // "!" stayed), so the marker goes in front of the link, after any earlier picture of the same link.
                if (!d.links.empty() && d.links.back()) {
                    auto& span = d.spans.back(); const auto marker = "{\\cf5 " + rtf_text(d.imageMarker) + "}";
                    d.rtf.insert(span.start + span.moved, marker); span.moved += marker.size(); span.fill += marker.size();
                } else d.rtf += "{\\cf5 " + rtf_text(d.imageMarker) + "}";
            } else d.link(uri);
            d.imageDepth = 1; d.rtf += "{"; break;
        }
        case MD_SPAN_FOOTNOTE_REF: {
            const auto id = std::to_wstring(static_cast<MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail)->id);
            d.link(L"#fn-" + id); d.rtf += "{\\super " + rtf_text(L"[" + id + L"]"); break;
        }
        default: d.rtf += "{"; break;
        }
        return 0;
    }
    static int leave_span(MD_SPANTYPE type, void*, void* data) {
        auto& d = *static_cast<Document*>(data);
        if (d.imageDepth) {
            if (type == MD_SPAN_IMG && --d.imageDepth == 0) { d.rtf += "}"; if (d.imageLinked) d.end_link(); }
            return 0;
        }
        if (type == MD_SPAN_A) d.end_link();
        else if (type == MD_SPAN_FOOTNOTE_REF) { d.rtf += "}"; d.end_link(); }
        else d.rtf += "}";
        return 0;
    }
    static int text(MD_TEXTTYPE type, const MD_CHAR* value, MD_SIZE size, void* data) {
        auto& d = *static_cast<Document*>(data);
        if (d.rtf.size() > 32 * 1024 * 1024) return 1;
        if (type == MD_TEXT_HTML) {
            const std::wstring raw(value, size);
            if (d.inHtml) { d.htmlBlock += raw; return 0; }
            const auto tag = tcard_clip::lower(raw);
            if (tag == L"<br>" || tag == L"<br/>" || tag == L"<br />") { d.rtf += "\\line "; return 0; }
            const std::pair<const wchar_t*, const char*> allowed[] = {{L"b","\\b "},{L"strong","\\b "},{L"i","\\i "},{L"em","\\i "},{L"u","\\ul "},{L"s","\\strike "},{L"del","\\strike "},{L"sub","\\sub "},{L"sup","\\super "},{L"code","\\f1 "}};
            for (const auto& item : allowed) {
                if (tag == L"<" + std::wstring(item.first) + L">") { d.rtf += "{"; d.rtf += item.second; d.htmlStyles.push_back(item.first); return 0; }
                if (tag == L"</" + std::wstring(item.first) + L">" && !d.htmlStyles.empty() && d.htmlStyles.back() == item.first) { d.rtf += "}"; d.htmlStyles.pop_back(); return 0; }
            }
            // Unsupported inline HTML remains inert and visible, never executed.
            d.note_boxes(std::wstring_view(value, size), value); d.rtf += rtf_text(raw); return 0;
        }
        if (d.inHeading) d.heading += type == MD_TEXT_ENTITY ? entity(std::wstring_view(value, size)) : std::wstring(value, size);
        if (type == MD_TEXT_BR) d.rtf += "\\line ";
        else if (type == MD_TEXT_SOFTBR) d.rtf += " ";
        else if (type == MD_TEXT_NULLCHAR) d.rtf += "\\u-3?";
        else if (type == MD_TEXT_ENTITY) { const auto shown = entity(std::wstring_view(value, size)); d.note_boxes(shown, nullptr); d.rtf += rtf_text(shown); }
        else if (type == MD_TEXT_CODE) { d.note_boxes(std::wstring_view(value, size), value); d.rtf += rtf_code(std::wstring_view(value, size)); }
        else { d.note_boxes(std::wstring_view(value, size), value); d.rtf += rtf_text(std::wstring_view(value, size)); }
        return 0;
    }
};
inline COLORREF code_background(COLORREF paper)
{
    const int brightness = GetRValue(paper) * 299 + GetGValue(paper) * 587 + GetBValue(paper) * 114;
    const int mix = brightness >= 128000 ? 0 : 255;
    return RGB((GetRValue(paper) * 90 + mix * 10 + 50) / 100,
        (GetGValue(paper) * 90 + mix * 10 + 50) / 100,
        (GetBValue(paper) * 90 + mix * 10 + 50) / 100);
}
inline std::string rtf_color(COLORREF color)
{
    return "\\red" + std::to_string(GetRValue(color)) + "\\green" + std::to_string(GetGValue(color)) + "\\blue" + std::to_string(GetBValue(color)) + ";";
}
inline Document document(const std::wstring& source, float size, const std::wstring& family, int width, COLORREF paper = RGB(255,255,255))
{
    Document d; d.body = (std::max)(16, (std::min)(96, static_cast<int>(size * 2 + 0.5f))); d.width = (std::max)(120, width);
    for (wchar_t mark = L'\uf8ff'; mark >= L'\ue000' && source.find(d.imageMarker) != std::wstring::npos; --mark) d.imageMarker.assign(1, mark);
    const auto code = code_background(paper);
    const auto ink = GetRValue(code) * 299 + GetGValue(code) * 587 + GetBValue(code) * 114 >= 128000 ? RGB(24,24,24) : RGB(245,245,245);
    d.rtf = "{\\rtf1\\ansi\\deff0\\uc1{\\fonttbl{\\f0 " + rtf_face(family) + ";}{\\f1 Consolas;}{\\f2 MS Gothic;}}{\\colortbl;\\red30\\green85\\blue170;" + rtf_color(code) + "\\red140\\green140\\blue140;" + rtf_color(ink) + rtf_color(paper) + "}\\viewkind4\\fs" + std::to_string(d.body) + " ";
    if (source.size() > tcard_clip::max_source || d.parse(source) != 0) {
        d.images.clear(); d.anchors.clear(); d.boxes.clear(); d.rtf = "{\\rtf1\\ansi\\uc1 " + rtf_text(source);
    }
    d.rtf += "}"; return d;
}
inline std::wstring control_text(HWND control)
{
    GETTEXTLENGTHEX length{GTL_NUMCHARS | GTL_PRECISE, 1200};
    const auto count = SendMessageW(control, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&length), 0);
    std::wstring value(static_cast<size_t>((std::max)(LRESULT(0), count)) + 1, L'\0');
    GETTEXTEX get{static_cast<DWORD>(value.size() * sizeof(wchar_t)), GT_RAWTEXT, 1200, nullptr, nullptr};
    const auto copied = SendMessageW(control, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&get), reinterpret_cast<LPARAM>(value.data()));
    value.resize(static_cast<size_t>((std::max)(LRESULT(0), copied))); return value;
}
// wide/tall: the built document depends on the control's width (tables, pictures) or height (pictures).
// Plain running text depends on neither; the control wraps it again by itself.
// A picture still to be put at its place (one character) in the shown document.
struct Waiting { LONG at; DWORD identity; std::wstring uri; LONG available; int fixed; };
struct View { std::vector<Waiting> pending; size_t next = 0, placedBytes = 0; LONG hold = -1; std::wstring source, family, assetRoot; std::vector<Anchor> anchors; std::vector<LONG> boxes; POINT press{}; bool pressed = false; std::map<std::wstring, tcard_image::Picture> pictures; float size = 0; bool enabled = false, busy = false, valid = false, wide = false, tall = false; int width = 0,height=0; COLORREF paper = RGB(255,255,255); };
inline constexpr UINT_PTR view_id = 0x54434d44;
inline constexpr UINT_PTR view_timer = 0x54434d45;
inline constexpr UINT_PTR image_timer = 0x54434d46;
inline constexpr size_t view_prompt = 20000;
// Position of a marker at or after a given place, without copying the text out of the control.
inline LONG locate(HWND control, const std::wstring& token, LONG from)
{
    FINDTEXTEXW find{}; find.chrg.cpMin = from; find.chrg.cpMax = -1; find.lpstrText = token.c_str();
    return static_cast<LONG>(SendMessageW(control, EM_FINDTEXTEXW, FR_DOWN | FR_MATCHCASE, reinterpret_cast<LPARAM>(&find)));
}
inline View* view(HWND control);
inline void render(HWND control, const std::wstring& source, bool enabled, float size, const std::wstring& family, const std::wstring& assetRoot = {}, COLORREF paper = RGB(255,255,255));
// Sent to the control's parent after the view built its document again by itself (a size change): colours put on the shown text are gone.
inline UINT rendered_message() { static const UINT value = RegisterWindowMessageW(L"TCardMarkdownRendered"); return value; }
// Sent (posted) to the control's parent when a ballot box was clicked: wParam is the control, lParam the place in View::source.
inline UINT toggle_message() { static const UINT value = RegisterWindowMessageW(L"TCardMarkdownToggle"); return value; }
inline bool is_box(wchar_t c) { return c == L'\u2610' || c == L'\u2611'; }
// Switches the box at one place: the character itself, or the mark between the brackets of a task item.
inline bool toggle(std::wstring& text, size_t at)
{
    if (at >= text.size()) return false;
    wchar_t& c = text[at];
    if (is_box(c)) c = c == L'\u2610' ? L'\u2611' : L'\u2610';
    else if (at && at + 1 < text.size() && text[at - 1] == L'[' && text[at + 1] == L']' && (c == L' ' || c == L'x' || c == L'X')) c = c == L' ' ? L'x' : L' ';
    else return false;
    return true;
}
// The same, for a source whose shown form may differ (date fields): only when both agree up to that place.
inline bool toggle_source(std::wstring& source, const std::wstring& shown, size_t at)
{
    if (at >= source.size() || at >= shown.size() || source.compare(0, at + 1, shown, 0, at + 1) != 0) return false;
    return toggle(source, at);
}
// Character position of the box under a point of the control, or -1.
inline LONG box_at(HWND control, const View& state, POINT point)
{
    if (state.boxes.empty()) return -1;
    POINTL spot{point.x, point.y};
    const LONG close = static_cast<LONG>(SendMessageW(control, EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&spot)));
    HDC dc = GetDC(control); const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96; if (dc) ReleaseDC(control, dc);
    const LONG tall = MulDiv(static_cast<int>(state.size * 2), dpi, 72);
    for (const LONG at : {close, close - 1}) {
        if (at < 0) continue;
        wchar_t cell[4]{}; TEXTRANGEW range{{at, at + 1}, cell};
        if (SendMessageW(control, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range)) != 1 || !is_box(cell[0])) continue;
        POINTL from{}, to{};
        SendMessageW(control, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&from), at);
        SendMessageW(control, EM_POSFROMCHAR, reinterpret_cast<WPARAM>(&to), at + 1);
        if (to.y != from.y || to.x <= from.x) to.x = from.x + tall;
        if (point.x >= from.x - 2 && point.x <= to.x + 2 && point.y >= from.y && point.y <= from.y + tall) return at;
    }
    return -1;
}
// Place in the source of the box at a character position, or -1 when that box does not come from the source text.
inline LONG box_source(HWND control, const View& state, LONG at)
{
    std::wstring before(static_cast<size_t>(at) + 1, L'\0'); size_t index = 0;
    if (at > 0) {
        TEXTRANGEW range{{0, at}, before.data()};
        before.resize(static_cast<size_t>((std::max)(LRESULT(0), SendMessageW(control, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range)))));
        index = static_cast<size_t>(std::count_if(before.begin(), before.end(), is_box));
    }
    return index < state.boxes.size() ? state.boxes[index] : -1;
}
// Character at the start of the first visible line.
inline LONG top_char(HWND control)
{
    return static_cast<LONG>(SendMessageW(control, EM_LINEINDEX, SendMessageW(control, EM_GETFIRSTVISIBLELINE, 0, 0), 0));
}
// Puts waiting pictures at their places for about `budget` milliseconds (at least one). Creating the embedded object
// costs tens of milliseconds per picture, so a note with many pictures is filled in slices instead of blocking the
// window for seconds. The text keeps its positions (one blank becomes one picture) and the line at the top stays.
inline void place_pending(HWND control, View& state, ULONGLONG budget, bool settle)
{
    if (state.next >= state.pending.size()) return;
    // Pictures are reduced to about 2 MB each when decoded; the total is only a guard against exhausting memory
    // (about a thousand pictures in one note), not a limit a normal note meets.
    constexpr size_t kPlacedLimit = size_t(2048) * 1024 * 1024;
    const bool wasBusy = state.busy; state.busy = true;
    const bool redraw = settle && (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
    CHARRANGE selection{}; LRESULT mask = 0; LONG keep = -1;
    if (settle) {
        keep = state.hold >= 0 ? state.hold : top_char(control);
        SendMessageW(control, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
        mask = SendMessageW(control, EM_SETEVENTMASK, 0, 0);
        if (redraw) SendMessageW(control, WM_SETREDRAW, FALSE, 0);
    }
    const ULONGLONG started = GetTickCount64(); bool first = true;
    while (state.next < state.pending.size() && (first || GetTickCount64() - started < budget)) {
        first = false; const auto& item = state.pending[state.next++];
        const auto place = [&](const tcard_image::Picture& original) {
            tcard_image::Picture picture; picture.width = original.width; picture.height = original.height;
            if (item.fixed) { picture.width = MulDiv(item.fixed, 2540, 96); picture.height = MulDiv(original.height, picture.width, original.width); }
            tcard_image_ui::fit(control, picture, item.available);
            tcard_image_ui::bind(control, item.identity, {state.assetRoot, item.uri, MulDiv(original.width, 96, 2540), MulDiv(original.height, 96, 2540), 1});
            // A picture that cannot be placed leaves the mark a missing one always had.
            if (!tcard_image::place(control, static_cast<size_t>(item.at), original, item.available, item.identity, false, picture.width, picture.height)) return;
            state.placedBytes += original.dib.size();
        };
        // The mark of a picture that cannot be shown; the marker's paper colour would hide it.
        const auto missing = [&] {
            SendMessageW(control, EM_SETSEL, item.at, item.at + 1); SendMessageW(control, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L"!"));
            CHARFORMAT2W plain{}; plain.cbSize = sizeof(plain); plain.dwMask = CFM_COLOR; plain.dwEffects = CFE_AUTOCOLOR;
            SendMessageW(control, EM_SETSEL, item.at, item.at + 1); SendMessageW(control, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&plain));
        };
        auto found = state.pictures.find(item.uri);
        if (found == state.pictures.end()) {
            const auto imageData = tcard_asset::relative(item.uri, true) ? tcard_asset::load_image(state.assetRoot, item.uri) : item.uri;
            auto picture = tcard_image::decode(imageData, 512000);
            if (picture.dib.empty() || picture.dib.size() > kPlacedLimit - state.placedBytes) { missing(); continue; }
            size_t cached = 0; for (const auto& entry : state.pictures) cached += entry.second.dib.size();
            if (cached + picture.dib.size() <= 16 * 1024 * 1024) found = state.pictures.emplace(item.uri, std::move(picture)).first;
            else { place(picture); continue; }
        }
        if (!found->second.dib.empty() && found->second.dib.size() <= kPlacedLimit - state.placedBytes) place(found->second); else missing();
    }
    if (state.next >= state.pending.size()) { state.pending.clear(); state.next = 0; }
    if (settle) {
        const bool readonly = (GetWindowLongPtrW(control, GWL_STYLE) & ES_READONLY) != 0;
        SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
        if (keep >= 0) {
            const LRESULT line = SendMessageW(control, EM_EXLINEFROMCHAR, 0, keep), shown = SendMessageW(control, EM_GETFIRSTVISIBLELINE, 0, 0);
            if (line != shown) SendMessageW(control, EM_LINESCROLL, 0, line - shown);
        }
        SendMessageW(control, EM_SETREADONLY, readonly, 0); SendMessageW(control, EM_EMPTYUNDOBUFFER, 0, 0);
        SendMessageW(control, EM_SETEVENTMASK, 0, mask);
        if (redraw) { SendMessageW(control, WM_SETREDRAW, TRUE, 0); RedrawWindow(control, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME); }
    }
    state.busy = wasBusy;
}
inline LRESULT CALLBACK view_proc(HWND control, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    auto* state = reinterpret_cast<View*>(data);
    if (message == WM_NCDESTROY) { RemoveWindowSubclass(control, view_proc, id); delete state; return DefSubclassProc(control, message, wp, lp); }
    if (message == WM_SETTEXT && !state->busy) state->valid = false;
    // Once the reader moves the view, the line kept at the top while pictures arrive is the one they chose.
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL || message == WM_KEYDOWN) state->hold = -1;
    if (message == WM_TIMER && wp == image_timer) {
        if (!state->valid || !state->enabled || state->busy) { if (!state->busy) { KillTimer(control, image_timer); state->pending.clear(); state->next = 0; } return 0; }
        place_pending(control, *state, 25, true);
        if (state->next >= state->pending.size()) KillTimer(control, image_timer);
        return 0;
    }
    const bool boxes = state->valid && state->enabled && !state->busy && !state->boxes.empty();
    if (message == WM_SETCURSOR && boxes && LOWORD(lp) == HTCLIENT) {
        POINT point{}; GetCursorPos(&point); ScreenToClient(control, &point);
        const LONG at = box_at(control, *state, point);
        if (at >= 0 && box_source(control, *state, at) >= 0) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
    }
    if (message == WM_LBUTTONDOWN) { state->press = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))}; state->pressed = true; }
    const auto result = DefSubclassProc(control, message, wp, lp);
    if (message == WM_LBUTTONUP && state->pressed) {
        state->pressed = false; const POINT point{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        // A click, not the end of a selection drag.
        if (boxes && abs(point.x - state->press.x) <= 3 && abs(point.y - state->press.y) <= 3) {
            const LONG at = box_at(control, *state, point); const LONG place = at >= 0 ? box_source(control, *state, at) : -1;
            if (place >= 0) PostMessageW(GetParent(control), toggle_message(), reinterpret_cast<WPARAM>(control), place);
        }
    }
    if (message == WM_TIMER && wp == view_timer) {
        KillTimer(control, view_timer);
        if (state->valid && state->enabled && !state->busy) { render(control, state->source, true, state->size, state->family, state->assetRoot, state->paper); SendMessageW(GetParent(control), rendered_message(), reinterpret_cast<WPARAM>(control), 0); }
        return 0;
    }
    // Rebuilding a long document takes seconds: it waits until the size has stopped changing, and is skipped when the size does not matter.
    if (message == WM_SIZE && state->valid && state->enabled && !state->busy && (state->wide || state->tall)) {
        if (state->source.size() < view_prompt) { render(control, state->source, true, state->size, state->family, state->assetRoot, state->paper); SendMessageW(GetParent(control), rendered_message(), reinterpret_cast<WPARAM>(control), 0); }
        else SetTimer(control, view_timer, 200, nullptr);
    }
    return result;
}
inline View* view(HWND control)
{
    DWORD_PTR value = 0;
    return GetWindowSubclass(control, view_proc, view_id, &value) ? reinterpret_cast<View*>(value) : nullptr;
}
struct Stream { const std::string* text; size_t at = 0; };
inline DWORD CALLBACK stream_in(DWORD_PTR cookie, LPBYTE bytes, LONG capacity, LONG* count)
{
    auto& s = *reinterpret_cast<Stream*>(cookie);
    *count = static_cast<LONG>((std::min)(static_cast<size_t>(capacity), s.text->size() - s.at));
    memcpy(bytes, s.text->data() + s.at, *count); s.at += *count; return 0;
}
inline void render(HWND control, const std::wstring& source, bool enabled, float size, const std::wstring& family, const std::wstring& assetRoot, COLORREF paper)
{
    if (!control) return;
    auto* state = view(control);
    if (!state) { state = new View; if (!SetWindowSubclass(control, view_proc, view_id, reinterpret_cast<DWORD_PTR>(state))) { delete state; return; } }
    if (state->busy) return;
    tcard_fonts::bind(control, family);
    RECT rect{}; GetClientRect(control, &rect);
    HDC dc = GetDC(control); const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96; if (dc) ReleaseDC(control, dc);
    const int width = MulDiv((std::max)(8L, rect.right - 24), 1440, dpi);
    if (state->valid && state->source == source && state->assetRoot == assetRoot && state->enabled == enabled && state->size == size && state->family == family && state->paper == paper && (!enabled || ((!state->wide || state->width == width) && (!state->tall || state->height == rect.bottom)))) return;
    // The same note built again (a size change): the line at the top is kept while its pictures are placed again.
    const LONG top = state->valid && state->enabled && enabled && state->source == source && state->assetRoot == assetRoot ? top_char(control) : -1;
    KillTimer(control, image_timer); state->pending.clear(); state->next = 0; state->placedBytes = 0; state->hold = -1;
    if (state->source != source || state->assetRoot != assetRoot) state->pictures.clear();
    state->assetRoot = assetRoot; state->paper = paper;
    state->source = source; state->family = family; state->enabled = enabled; state->size = size; state->width = width;state->height=rect.bottom; state->busy = true;
    CHARRANGE selection{}; POINT scroll{};
    SendMessageW(control, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection)); SendMessageW(control, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
    const bool readonly = (GetWindowLongPtrW(control, GWL_STYLE) & ES_READONLY) != 0;
    // WM_SETREDRAW(TRUE) would reveal a reader hidden during source editing.
    const bool redraw = (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
    SendMessageW(control, EM_SETREADONLY, FALSE, 0);
    if (redraw) SendMessageW(control, WM_SETREDRAW, FALSE, 0);
    if (enabled) {
        const auto doc = document(source, size, family, width, paper);
        state->anchors = doc.anchors; state->wide = doc.tables || !doc.images.empty(); state->tall = !doc.images.empty(); state->boxes.clear();
        Stream data{&doc.rtf}; EDITSTREAM stream{reinterpret_cast<DWORD_PTR>(&data), 0, stream_in};
        SendMessageW(control, EM_STREAMIN, SF_RTF | SF_USECODEPAGE | (static_cast<WPARAM>(CP_UTF8) << 16), reinterpret_cast<LPARAM>(&stream));
        if (stream.dwError) SetWindowTextW(control, source.c_str());
        else {
            tcard_image_ui::clear(control,true);
            // Each picture's marker is one character in the paper's colour; the picture replaces it later, so no place
            // in the text moves. (Changing the text here instead cost about 12 ms per picture in a long note.)
            size_t imageIndex = 0; LONG reached = 0;
            for (const auto& uri : doc.images) {
                const size_t index = imageIndex++;
                const LONG spot = locate(control, doc.imageMarker, reached);
                if (spot < 0) break;
                reached = spot + static_cast<LONG>(doc.imageMarker.size());
                state->pending.push_back({spot, static_cast<DWORD>(index + 1), uri, MulDiv(doc.imageWidths[index], 2540, 1440), doc.imageSizes[index]});
            }
            state->hold = top;
            // A note with a few pictures is complete at once; more are added while the window stays usable.
            place_pending(control, *state, 60, false);
            if (state->next < state->pending.size()) SetTimer(control, image_timer, 15, nullptr);
            // The boxes are matched to the source by their order; any doubt about that order turns clicking off.
            if (!doc.boxes.empty()) {
                const auto shown = control_text(control);
                if (static_cast<size_t>(std::count_if(shown.begin(), shown.end(), is_box)) == doc.boxes.size()) state->boxes = doc.boxes;
            }
        }
    } else {
        tcard_image_ui::clear(control);state->anchors.clear();state->boxes.clear();state->wide=state->tall=false;
        SetWindowTextW(control, source.c_str()); SendMessageW(control, EM_SETSEL, 0, -1);
        CHARFORMAT2W face{}; face.cbSize = sizeof(face); face.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_STRIKEOUT | CFM_HIDDEN | CFM_UNDERLINE | CFM_COLOR | CFM_BACKCOLOR | CFM_LINK;
        face.dwEffects = CFE_AUTOCOLOR | CFE_AUTOBACKCOLOR; face.yHeight = static_cast<LONG>(size * 20);
        wcsncpy_s(face.szFaceName, family.empty() ? L"Segoe UI" : family.c_str(), _TRUNCATE);
        SendMessageW(control, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&face));
        PARAFORMAT2 para{}; para.cbSize = sizeof(para); para.dwMask = PFM_STARTINDENT | PFM_OFFSET | PFM_ALIGNMENT | PFM_SPACEAFTER; para.wAlignment = PFA_LEFT;
        SendMessageW(control, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&para));
    }
    SendMessageW(control, EM_SETEVENTMASK, 0, SendMessageW(control, EM_GETEVENTMASK, 0, 0) | ENM_LINK);
    SendMessageW(control, EM_SETREADONLY, readonly, 0); SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    SendMessageW(control, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll)); SendMessageW(control, EM_EMPTYUNDOBUFFER, 0, 0);
    if (redraw) { SendMessageW(control, WM_SETREDRAW, TRUE, 0); InvalidateRect(control, nullptr, TRUE); }
    state->valid = true; state->busy = false;
}
inline bool matches(HWND control, const std::wstring& source)
{
    const auto* state = view(control); return state && state->valid && state->source == source;
}
// Finds the anchors up to one of them: each is the first paragraph, after the anchor before it, that starts with its text
// (a heading: that is nothing but its text). Nothing is written into the control for this.
inline void resolve(HWND control, std::vector<Anchor>& anchors, size_t last)
{
    const auto at_edge = [&](LONG place) {
        wchar_t cell[4]{}; TEXTRANGEW range{{place, place + 1}, cell};
        return SendMessageW(control, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range)) != 1 || cell[0] == L'\r' || cell[0] == L'\n' || cell[0] == L'\t' || cell[0] == 7;
    };
    LONG from = 0;
    for (size_t i = 0; i <= last && i < anchors.size(); ++i) {
        auto& anchor = anchors[i]; const LONG size = static_cast<LONG>(anchor.text.size());
        if (anchor.position >= 0) { from = anchor.position + size; continue; }
        if (!size) continue;
        for (LONG seek = from;;) {
            const LONG at = locate(control, anchor.text, seek);
            if (at < 0) break;
            if ((at == 0 || at_edge(at - 1)) && (!anchor.whole || at_edge(at + size))) { anchor.position = at; from = at + size; break; }
            seek = at + 1;
        }
    }
}
inline LRESULT notify(LPARAM parameter)
{
    const auto* event = reinterpret_cast<const ENLINK*>(parameter);
    if (!event || event->nmhdr.code != EN_LINK || event->msg != WM_LBUTTONUP) return 0;
    const auto length = event->chrg.cpMax - event->chrg.cpMin; if (length <= 0 || length > 16384) return 1;
    std::wstring text(static_cast<size_t>(length) + 1, L'\0'); TEXTRANGEW range{event->chrg, text.data()};
    text.resize(static_cast<size_t>(SendMessageW(event->nmhdr.hwndFrom, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&range))));
    if (text.rfind(L"HYPERLINK \"", 0) == 0) { const auto end = text.find(L'"', 11); if (end != std::wstring::npos) text = text.substr(11, end - 11); }
    const auto link = safe_link(text);
    if (!link.empty() && link[0] == L'#') {
        if (auto* state = view(event->nmhdr.hwndFrom)) {
            for (size_t index = 0; index < state->anchors.size(); ++index) if (state->anchors[index].id == link.substr(1)) {
                resolve(event->nmhdr.hwndFrom, state->anchors, index); const auto& anchor = state->anchors[index];
                if (anchor.position >= 0) { SendMessageW(event->nmhdr.hwndFrom, EM_SETSEL, anchor.position, anchor.position); SendMessageW(event->nmhdr.hwndFrom, EM_SCROLLCARET, 0, 0); }
                break;
            }
        }
    } else if (!link.empty()) ShellExecuteW(event->nmhdr.hwndFrom, L"open", link.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return 1;
}
}
