#pragma once
#include <map>
#include <set>
// HTML produced for the browser. Every note-derived byte passes through Escape, the Markdown
// renderer or the allowlist sanitizer. The edit form is plain HTML; it needs no script.
#include "../core/card_portal_wire.h"
#include "../third_party/md4c/local/src/md4c.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace tcard_portal {
// A value inside a query string.
inline void Query(std::string& out, std::string_view text)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    for (const unsigned char c : text) {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '.') out.push_back(static_cast<char>(c));
        else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
    }
}
inline void Escape(std::string& out, std::string_view text)
{
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        case '\0': break;
        default: out.push_back(c);
        }
    }
}
inline std::string Escaped(std::string_view text) { std::string out; Escape(out, text); return out; }
inline char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
inline std::string Lowered(std::string_view text) { std::string out(text); for (auto& c : out) c = Lower(c); return out; }
inline bool Alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// "&name;" / "&#123;" / "&#x1f;" pass through unchanged; any other ampersand is escaped.
inline size_t EntityLength(std::string_view text)
{
    if (text.size() < 3 || text[0] != '&') return 0;
    size_t at = 1;
    if (text[at] == '#') {
        ++at;
        const bool hex = at < text.size() && (text[at] == 'x' || text[at] == 'X');
        if (hex) ++at;
        const size_t start = at;
        while (at < text.size() && at - start < 7 && (hex ? isxdigit(static_cast<unsigned char>(text[at])) != 0 : (text[at] >= '0' && text[at] <= '9'))) ++at;
        if (at == start) return 0;
    } else {
        const size_t start = at;
        while (at < text.size() && at - start < 32 && Alnum(text[at])) ++at;
        if (at == start) return 0;
    }
    return at < text.size() && text[at] == ';' ? at + 1 : 0;
}
// Escape text while keeping well-formed character references such as "&amp;" intact.
inline void EscapeKeeping(std::string& out, std::string_view run)
{
    for (size_t i = 0; i < run.size();) {
        if (run[i] == '&') { const auto length = EntityLength(run.substr(i)); if (length) { out.append(run.substr(i, length)); i += length; continue; } }
        Escape(out, run.substr(i, 1)); ++i;
    }
}
// Only absolute web and mail links survive; everything else (javascript:, data:, relative) is dropped.
inline bool SafeLink(std::string_view link)
{
    if (link.empty() || link.size() > 2048) return false;
    for (const char c : link) if (static_cast<unsigned char>(c) <= 0x20 || c == '"' || c == '\'' || c == '<' || c == '>' || c == '`' || c == '\\') return false;
    const auto lower = Lowered(link.substr(0, 8));
    return lower.rfind("https://", 0) == 0 || lower.rfind("http://", 0) == 0 || lower.rfind("mailto:", 0) == 0;
}
inline bool SafeColor(std::string_view color)
{
    if (color.size() != 7 || color[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i) if (!isxdigit(static_cast<unsigned char>(color[i]))) return false;
    return true;
}
inline std::string_view Trim(std::string_view text)
{
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= 0x20) text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= 0x20) text.remove_suffix(1);
    return text;
}
// Keep a small set of presentational declarations with a conservative value alphabet.
inline std::string SafeStyle(std::string_view style)
{
    static const char* const allowed[] = { "color", "background-color", "font-size", "font-weight", "font-style", "text-decoration", "text-align", "font-family" };
    std::string out;
    while (!style.empty()) {
        const auto end = style.find(';');
        auto declaration = style.substr(0, end);
        style = end == style.npos ? std::string_view{} : style.substr(end + 1);
        const auto colon = declaration.find(':');
        if (colon == declaration.npos) continue;
        const auto name = Lowered(Trim(declaration.substr(0, colon)));
        const auto value = Trim(declaration.substr(colon + 1));
        if (value.empty() || value.size() > 96) continue;
        if (std::none_of(std::begin(allowed), std::end(allowed), [&](const char* item) { return name == item; })) continue;
        bool plain = true;
        for (const char c : value) if (!(Alnum(c) || c == '#' || c == '%' || c == '.' || c == ',' || c == ' ' || c == '-')) plain = false;
        const auto lower = Lowered(value);
        if (!plain || lower.find("url") != lower.npos || lower.find("expression") != lower.npos) continue;
        out += name; out += ':'; out.append(value); out += ';';
    }
    return out;
}

struct Tag { const char* name; bool empty; };
inline const Tag* AllowedTag(std::string_view name)
{
    static const Tag tags[] = {
        {"p",false},{"br",true},{"hr",true},{"b",false},{"strong",false},{"i",false},{"em",false},{"u",false},{"s",false},{"strike",false},{"del",false},
        {"span",false},{"div",false},{"font",false},{"h1",false},{"h2",false},{"h3",false},{"h4",false},{"h5",false},{"h6",false},{"ul",false},{"ol",false},{"li",false},
        {"blockquote",false},{"pre",false},{"code",false},{"a",false},{"sub",false},{"sup",false},{"mark",false},
        {"table",false},{"thead",false},{"tbody",false},{"tr",false},{"th",false},{"td",false},
    };
    for (const auto& tag : tags) if (name == tag.name) return &tag;
    return nullptr;
}
inline bool DroppedContent(std::string_view name)
{
    static const char* const tags[] = { "script","style","iframe","object","embed","svg","math","template","noscript","textarea","title","head","select","xmp","noembed","noframes","plaintext" };
    return std::any_of(std::begin(tags), std::end(tags), [&](const char* item) { return name == item; });
}
// Allowlist sanitizer for rich notes. Unknown tags are removed while their text is kept,
// dangerous containers are removed with their content, and the output is always balanced.
inline std::string Sanitize(std::string_view html)
{
    std::string out;
    std::vector<std::string> open;
    size_t at = 0;
    auto text = [&](std::string_view run) { EscapeKeeping(out, run); };
    while (at < html.size()) {
        if (html[at] != '<') { const auto end = html.find('<', at); text(html.substr(at, end == html.npos ? html.npos : end - at)); at = end == html.npos ? html.size() : end; continue; }
        if (html.compare(at, 4, "<!--") == 0) { const auto end = html.find("-->", at + 4); at = end == html.npos ? html.size() : end + 3; continue; }
        size_t cursor = at + 1;
        const bool closing = cursor < html.size() && html[cursor] == '/';
        if (closing) ++cursor;
        const size_t nameStart = cursor;
        while (cursor < html.size() && Alnum(html[cursor])) ++cursor;
        if (cursor == nameStart) {
            if (cursor < html.size() && (html[cursor] == '!' || html[cursor] == '?')) { const auto end = html.find('>', cursor); at = end == html.npos ? html.size() : end + 1; continue; }
            out += "&lt;"; ++at; continue;
        }
        const auto name = Lowered(html.substr(nameStart, cursor - nameStart));
        // Find the end of the tag, honouring quoted attribute values.
        size_t end = cursor; char quote = 0;
        for (; end < html.size(); ++end) { const char c = html[end]; if (quote) { if (c == quote) quote = 0; } else if (c == '"' || c == '\'') quote = c; else if (c == '>') break; }
        if (end >= html.size()) break; // Unterminated tag: drop the remainder.
        const auto attributes = html.substr(cursor, end - cursor);
        at = end + 1;
        if (DroppedContent(name)) {
            if (closing) continue;
            const auto lower = Lowered(html.substr(at));
            const auto close = lower.find("</" + name);
            if (close == lower.npos) { at = html.size(); continue; }
            const auto after = html.find('>', at + close);
            at = after == html.npos ? html.size() : after + 1;
            continue;
        }
        // TCard's dated rule: an <hr> that carries its date in the title attribute. Shown as a line with the date.
        if (name == "hr" && !closing && Lowered(attributes).find("data-tcard-checkpoint") != std::string::npos) {
            const auto lower = Lowered(attributes);
            const auto start = lower.find("title=\"");
            const auto stop = start == lower.npos ? lower.npos : attributes.find('"', start + 7);
            out += "<div class=\"rule\">";
            if (stop != attributes.npos && stop - start - 7 <= 64) EscapeKeeping(out, attributes.substr(start + 7, stop - start - 7));
            out += "</div>";
            continue;
        }
        const auto* tag = AllowedTag(name);
        if (!tag) continue;
        if (closing) {
            const auto found = std::find(open.rbegin(), open.rend(), name);
            if (found == open.rend()) continue;
            while (!open.empty()) { const auto last = open.back(); open.pop_back(); out += "</" + last + ">"; if (last == name) break; }
            continue;
        }
        if (open.size() >= 64) continue;
        out += "<" + name;
        for (size_t i = 0; i < attributes.size();) {
            while (i < attributes.size() && (static_cast<unsigned char>(attributes[i]) <= 0x20 || attributes[i] == '/')) ++i;
            const size_t keyStart = i;
            while (i < attributes.size() && static_cast<unsigned char>(attributes[i]) > 0x20 && attributes[i] != '=' && attributes[i] != '/') ++i;
            if (i == keyStart) { ++i; continue; }
            const auto key = Lowered(attributes.substr(keyStart, i - keyStart));
            while (i < attributes.size() && static_cast<unsigned char>(attributes[i]) <= 0x20) ++i;
            std::string_view value;
            if (i < attributes.size() && attributes[i] == '=') {
                ++i;
                while (i < attributes.size() && static_cast<unsigned char>(attributes[i]) <= 0x20) ++i;
                if (i < attributes.size() && (attributes[i] == '"' || attributes[i] == '\'')) {
                    const char mark = attributes[i]; const auto close = attributes.find(mark, i + 1);
                    value = attributes.substr(i + 1, close == attributes.npos ? attributes.npos : close - i - 1);
                    i = close == attributes.npos ? attributes.size() : close + 1;
                } else {
                    const size_t valueStart = i;
                    while (i < attributes.size() && static_cast<unsigned char>(attributes[i]) > 0x20) ++i;
                    value = attributes.substr(valueStart, i - valueStart);
                }
            }
            if (key == "style") { const auto style = SafeStyle(value); if (!style.empty()) out += " style=\"" + style + "\""; }
            else if (key == "href" && name == "a") { if (SafeLink(value)) { out += " href=\""; EscapeKeeping(out, value); out += "\" rel=\"noopener noreferrer\""; } }
            else if ((key == "colspan" || key == "rowspan") && (name == "td" || name == "th")) {
                if (!value.empty() && value.size() <= 2 && std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; })) out += " " + key + "=\"" + std::string(value) + "\"";
            }
        }
        out += ">";
        if (!tag->empty) open.push_back(name);
    }
    while (!open.empty()) { out += "</" + open.back() + ">"; open.pop_back(); }
    return out;
}

// Markdown to HTML through md4c callbacks. Raw HTML is disabled in the parser, so every
// text run is escaped here and only the tags written below can appear.
struct MarkdownState { std::string out; int imageDepth = 0; };
inline int MarkdownBlock(MD_BLOCKTYPE type, void* detail, void* user, bool enter)
{
    auto& state = *static_cast<MarkdownState*>(user);
    auto simple = [&](const char* tag) { state.out += enter ? "<" : "</"; state.out += tag; state.out += enter ? ">" : ">\n"; };
    switch (type) {
    case MD_BLOCK_DOC: break;
    case MD_BLOCK_QUOTE: simple("blockquote"); break;
    case MD_BLOCK_UL: simple("ul"); break;
    case MD_BLOCK_OL:
        if (enter) { const auto start = static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start; state.out += start == 1 ? "<ol>" : "<ol start=\"" + std::to_string(start) + "\">"; }
        else state.out += "</ol>\n";
        break;
    case MD_BLOCK_LI:
        if (enter) {
            const auto* item = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
            state.out += "<li>";
            if (item->is_task) state.out += (item->task_mark == 'x' || item->task_mark == 'X') ? "&#9745; " : "&#9744; ";
        } else state.out += "</li>\n";
        break;
    case MD_BLOCK_HR: if (enter) state.out += "<hr>\n"; break;
    case MD_BLOCK_H: {
        const auto level = static_cast<MD_BLOCK_H_DETAIL*>(detail)->level;
        state.out += enter ? "<h" : "</h"; state.out += static_cast<char>('0' + (level < 1 ? 1 : level > 6 ? 6 : level)); state.out += enter ? ">" : ">\n";
        break;
    }
    case MD_BLOCK_CODE: state.out += enter ? "<pre><code>" : "</code></pre>\n"; break;
    case MD_BLOCK_HTML: break;
    case MD_BLOCK_P: simple("p"); break;
    case MD_BLOCK_TABLE: simple("table"); break;
    case MD_BLOCK_THEAD: simple("thead"); break;
    case MD_BLOCK_TBODY: simple("tbody"); break;
    case MD_BLOCK_TR: simple("tr"); break;
    case MD_BLOCK_TH: simple("th"); break;
    case MD_BLOCK_TD: simple("td"); break;
    default: break;
    }
    return 0;
}
inline int MarkdownSpan(MD_SPANTYPE type, void* detail, void* user, bool enter)
{
    auto& state = *static_cast<MarkdownState*>(user);
    if (type == MD_SPAN_IMG) {
        // Images are not served in this phase: show the alternative text as a placeholder.
        if (enter) { if (!state.imageDepth++) state.out += "<span class=\"image\">"; }
        else if (!--state.imageDepth) state.out += "</span>";
        return 0;
    }
    if (state.imageDepth) return 0;
    auto simple = [&](const char* tag) { state.out += enter ? "<" : "</"; state.out += tag; state.out += ">"; };
    switch (type) {
    case MD_SPAN_EM: simple("em"); break;
    case MD_SPAN_STRONG: simple("strong"); break;
    case MD_SPAN_CODE: simple("code"); break;
    case MD_SPAN_DEL: simple("del"); break;
    case MD_SPAN_U: simple("u"); break;
    case MD_SPAN_A:
        if (enter) {
            const auto* link = static_cast<MD_SPAN_A_DETAIL*>(detail);
            const std::string_view href(link->href.text, link->href.size);
            state.out += SafeLink(href) ? "<a href=\"" + Escaped(href) + "\" rel=\"noopener noreferrer\">" : "<a>";
        } else state.out += "</a>";
        break;
    default: break;
    }
    return 0;
}
inline int MarkdownText(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* user)
{
    auto& state = *static_cast<MarkdownState*>(user);
    const std::string_view run(text, size);
    switch (type) {
    case MD_TEXT_NULLCHAR: state.out += "\xEF\xBF\xBD"; break;
    case MD_TEXT_BR: state.out += state.imageDepth ? " " : "<br>\n"; break;
    case MD_TEXT_SOFTBR: state.out += state.imageDepth ? " " : "\n"; break;
    case MD_TEXT_ENTITY: if (EntityLength(run) == run.size()) state.out.append(run); else Escape(state.out, run); break;
    default: Escape(state.out, run); break;
    }
    return 0;
}
inline std::string Markdown(std::string_view source)
{
    MarkdownState state;
    MD_PARSER parser{};
    parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
    parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* user) { return MarkdownBlock(type, detail, user, true); };
    parser.leave_block = [](MD_BLOCKTYPE type, void* detail, void* user) { return MarkdownBlock(type, detail, user, false); };
    parser.enter_span = [](MD_SPANTYPE type, void* detail, void* user) { return MarkdownSpan(type, detail, user, true); };
    parser.leave_span = [](MD_SPANTYPE type, void* detail, void* user) { return MarkdownSpan(type, detail, user, false); };
    parser.text = MarkdownText;
    if (md_parse(source.data(), static_cast<MD_SIZE>(source.size()), &parser, &state) != 0) return "<pre class=\"plain\">" + Escaped(source) + "</pre>";
    return state.out;
}
inline std::string Body(const Note& note)
{
    // TCard's rich text is one paragraph per line with every space significant, as its own exported form declares.
    if (note.summary.flags & kFlagRich) return "<div class=\"rich\">" + Sanitize(note.text) + "</div>";
    if (note.summary.flags & kFlagMarkdown) return Markdown(note.text);
    return "<pre class=\"plain\">" + Escaped(note.text) + "</pre>";
}

struct Words { const char* title, * password, * signIn, * signOut, * wrong, * wait, * back, * empty, * missing, * busy, * viewOnly, * untitled, * byCreated, * byModified, * byTitle, * edit, * save, * create, * cancel, * titleHint, * held, * blank, * fixed, * failed, * modal, * store, * list, * stop, * size, * listTip, * color, * bold, * italic, * underline, * strike, * inkDefault, * red, * blue, * green, * purple, * other, * custom, * locked, * trash, * trashAsk, * trashFailed, * tags, * allTags, * narrow, * noTags, * tagsHint, * tagsFailed, * untagged, * tagsPick; };
inline const Words& Language(bool japanese)
{
    static const Words english{ "TCard", "Password", "Sign in", "Sign out", "The password is incorrect.", "Too many attempts. Try again later.", "Notes", "There are no notes.", "This note was not found.", "TCard is busy. Try again shortly.", "View only", "Untitled note", "Date created", "Date modified", "Title", "Edit", "Save", "New note", "Cancel", "Title", "This note is being edited in TCard, so it cannot be saved now. Your text is still on this page.", "An empty note cannot be saved from the browser.", "This note is too large for the browser editor or could not be read as lines, so it can only be viewed here.", "The note could not be saved. Your text is still on this page.", "TCard has a settings window or panel open, or a window is being moved, so it cannot accept this now. Close it in TCard and try again.", "TCard could not write the note to its store. Your text is still on this page.", "List", "Today's stopping point", "Selection scale (%)", "List", "Text color", "Bold", "Italic", "Underline", "Strikethrough", "Default", "Red", "Blue", "Green", "Purple", "Custom...", "Custom...", "A line with an image, a rule, columns or a line break inside cannot be changed or removed in the browser. Put that line back and save again. Your text is still on this page.", "Move to trash", "Move this note to the trash? It can be restored from the trash in TCard.", "The note could not be moved to the trash. Check that it is not being edited in TCard.", "Tags", "All", "Filter", "none", "Separate with commas; use / for levels", "The tags could not be saved. A name cannot be used, or the note has too many tags.", "Untagged", "Add existing tags:" };
    static const Words native{ "TCard", "\xE3\x83\x91\xE3\x82\xB9\xE3\x83\xAF\xE3\x83\xBC\xE3\x83\x89", "\xE3\x83\xAD\xE3\x82\xB0\xE3\x82\xA4\xE3\x83\xB3", "\xE3\x83\xAD\xE3\x82\xB0\xE3\x82\xA2\xE3\x82\xA6\xE3\x83\x88",
        "\xE3\x83\x91\xE3\x82\xB9\xE3\x83\xAF\xE3\x83\xBC\xE3\x83\x89\xE3\x81\x8C\xE9\x81\x95\xE3\x81\x84\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82",
        "\xE8\xA9\xA6\xE8\xA1\x8C\xE5\x9B\x9E\xE6\x95\xB0\xE3\x81\x8C\xE5\xA4\x9A\xE3\x81\x99\xE3\x81\x8E\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82\xE3\x81\x97\xE3\x81\xB0\xE3\x82\x89\xE3\x81\x8F\xE5\xBE\x85\xE3\x81\xA3\xE3\x81\xA6\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82",
        "\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE4\xB8\x80\xE8\xA6\xA7", "\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE3\x81\xAF\xE3\x81\x82\xE3\x82\x8A\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82",
        "\xE3\x81\x93\xE3\x81\xAE\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE3\x81\xAF\xE8\xA6\x8B\xE3\x81\xA4\xE3\x81\x8B\xE3\x82\x8A\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82",
        "TCard\xE3\x81\x8C\xE5\xBF\x9C\xE7\xAD\x94\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82\xE5\xB0\x91\xE3\x81\x97\xE5\xBE\x85\xE3\x81\xA3\xE3\x81\xA6\xE5\x86\x8D\xE8\xA9\xA6\xE8\xA1\x8C\xE3\x81\x97\xE3\x81\xA6\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82",
        "\xE9\x96\xB2\xE8\xA6\xA7\xE3\x81\xAE\xE3\x81\xBF", "\xE7\x84\xA1\xE9\xA1\x8C\xE3\x81\xAE\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88", "\xE4\xBD\x9C\xE6\x88\x90\xE6\x97\xA5\xE6\x99\x82", "\xE6\x9B\xB4\xE6\x96\xB0\xE6\x97\xA5\xE6\x99\x82", "\xE3\x82\xBF\xE3\x82\xA4\xE3\x83\x88\xE3\x83\xAB", "\xE7\xB7\xA8\xE9\x9B\x86", "\xE4\xBF\x9D\xE5\xAD\x98", "\xE6\x96\xB0\xE8\xA6\x8F\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88", "\xE3\x82\xAD\xE3\x83\xA3\xE3\x83\xB3\xE3\x82\xBB\xE3\x83\xAB", "\xE3\x82\xBF\xE3\x82\xA4\xE3\x83\x88\xE3\x83\xAB", "TCard \xE6\x9C\xAC\xE4\xBD\x93\xE3\x81\xA7\xE3\x81\x93\xE3\x81\xAE\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE3\x82\x92\xE7\xB7\xA8\xE9\x9B\x86\xE4\xB8\xAD\xE3\x81\xAE\xE3\x81\x9F\xE3\x82\x81\xE3\x80\x81\xE3\x81\x84\xE3\x81\xBE\xE3\x81\xAF\xE4\xBF\x9D\xE5\xAD\x98\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82\xE5\x85\xA5\xE5\x8A\x9B\xE5\x86\x85\xE5\xAE\xB9\xE3\x81\xAF\xE3\x81\x93\xE3\x81\xAE\xE7\x94\xBB\xE9\x9D\xA2\xE3\x81\xAB\xE6\xAE\x8B\xE3\x81\xA3\xE3\x81\xA6\xE3\x81\x84\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "\xE7\xA9\xBA\xE3\x81\xAE\xE5\x86\x85\xE5\xAE\xB9\xE3\x81\xAF\xE3\x83\x96\xE3\x83\xA9\xE3\x82\xA6\xE3\x82\xB6\xE3\x81\x8B\xE3\x82\x89\xE4\xBF\x9D\xE5\xAD\x98\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82", "\xE3\x81\x93\xE3\x81\xAE\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE3\x81\xAF\xE5\xA4\xA7\xE3\x81\x8D\xE3\x81\x99\xE3\x81\x8E\xE3\x82\x8B\xE3\x81\x8B\xE3\x80\x81\xE8\xA1\x8C\xE3\x81\xA8\xE3\x81\x97\xE3\x81\xA6\xE8\xAA\xAD\xE3\x81\xBF\xE5\x8F\x96\xE3\x82\x8C\xE3\x81\xAA\xE3\x81\x84\xE3\x81\x9F\xE3\x82\x81\xE3\x80\x81\xE3\x83\x96\xE3\x83\xA9\xE3\x82\xA6\xE3\x82\xB6\xE3\x81\xA7\xE3\x81\xAF\xE9\x96\xB2\xE8\xA6\xA7\xE3\x81\xAE\xE3\x81\xBF\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "\xE4\xBF\x9D\xE5\xAD\x98\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x81\xA7\xE3\x81\x97\xE3\x81\x9F\xE3\x80\x82\xE5\x85\xA5\xE5\x8A\x9B\xE5\x86\x85\xE5\xAE\xB9\xE3\x81\xAF\xE3\x81\x93\xE3\x81\xAE\xE7\x94\xBB\xE9\x9D\xA2\xE3\x81\xAB\xE6\xAE\x8B\xE3\x81\xA3\xE3\x81\xA6\xE3\x81\x84\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "TCard \xE6\x9C\xAC\xE4\xBD\x93\xE3\x81\xA7\xE8\xA8\xAD\xE5\xAE\x9A\xE7\x94\xBB\xE9\x9D\xA2\xE3\x82\x84\xE3\x83\x91\xE3\x83\x8D\xE3\x83\xAB\xE3\x82\x92\xE9\x96\x8B\xE3\x81\x84\xE3\x81\xA6\xE3\x81\x84\xE3\x82\x8B\xE3\x81\x8B\xE3\x80\x81\xE7\xAA\x93\xE3\x82\x92\xE7\xA7\xBB\xE5\x8B\x95\xE4\xB8\xAD\xE3\x81\xAE\xE3\x81\x9F\xE3\x82\x81\xE3\x80\x81\xE3\x81\x84\xE3\x81\xBE\xE3\x81\xAF\xE5\x8F\x97\xE3\x81\x91\xE4\xBB\x98\xE3\x81\x91\xE3\x82\x89\xE3\x82\x8C\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82\xE6\x9C\xAC\xE4\xBD\x93\xE5\x81\xB4\xE3\x82\x92\xE9\x96\x89\xE3\x81\x98\xE3\x81\xA6\xE3\x81\x8B\xE3\x82\x89\xE3\x82\x82\xE3\x81\x86\xE4\xB8\x80\xE5\xBA\xA6\xE3\x81\x8A\xE8\xA9\xA6\xE3\x81\x97\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82", "TCard \xE3\x81\x8C\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE3\x82\x92\xE4\xBF\x9D\xE5\xAD\x98\xE5\x85\x88\xE3\x81\xAB\xE6\x9B\xB8\xE3\x81\x8D\xE8\xBE\xBC\xE3\x82\x81\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x81\xA7\xE3\x81\x97\xE3\x81\x9F\xE3\x80\x82\xE5\x85\xA5\xE5\x8A\x9B\xE5\x86\x85\xE5\xAE\xB9\xE3\x81\xAF\xE3\x81\x93\xE3\x81\xAE\xE7\x94\xBB\xE9\x9D\xA2\xE3\x81\xAB\xE6\xAE\x8B\xE3\x81\xA3\xE3\x81\xA6\xE3\x81\x84\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "\xE3\x83\xAA\xE3\x82\xB9\xE3\x83\x88", "\xE4\xBB\x8A\xE6\x97\xA5\xE3\x81\xAF\xE3\x81\x93\xE3\x81\x93\xE3\x81\xBE\xE3\x81\xA7\xE6\x9B\xB8\xE3\x81\x84\xE3\x81\x9F", "\xE9\x81\xB8\xE6\x8A\x9E\xE7\xAF\x84\xE5\x9B\xB2\xE3\x81\xAE\xE6\x96\x87\xE5\xAD\x97\xE5\x80\x8D\xE7\x8E\x87\xEF\xBC\x88\xEF\xBC\x85\xEF\xBC\x89", "\xE7\xAE\x87\xE6\x9D\xA1\xE6\x9B\xB8\xE3\x81\x8D", "\xE6\x96\x87\xE5\xAD\x97\xE8\x89\xB2", "\xE5\xA4\xAA\xE5\xAD\x97", "\xE6\x96\x9C\xE4\xBD\x93", "\xE4\xB8\x8B\xE7\xB7\x9A", "\xE5\x8F\x96\xE3\x82\x8A\xE6\xB6\x88\xE3\x81\x97\xE7\xB7\x9A", "\xE6\xA8\x99\xE6\xBA\x96", "\xE8\xB5\xA4", "\xE9\x9D\x92", "\xE7\xB7\x91", "\xE7\xB4\xAB", "\xE3\x81\x9D\xE3\x81\xAE\xE4\xBB\x96\xE3\x81\xAE\xE8\x89\xB2...", "\xE5\x80\x8D\xE7\x8E\x87\xE3\x82\x92\xE6\x8C\x87\xE5\xAE\x9A...", "\xE7\x94\xBB\xE5\x83\x8F\xE3\x83\xBB\xE5\x8C\xBA\xE5\x88\x87\xE3\x82\x8A\xE7\xB7\x9A\xE3\x83\xBB\xE6\xAE\xB5\xE7\xB5\x84\xE3\x83\xBB\xE6\x94\xB9\xE8\xA1\x8C\xE3\x82\x92\xE5\x90\xAB\xE3\x82\x80\xE8\xA1\x8C\xE3\x81\xAF\xE3\x80\x81\xE3\x83\x96\xE3\x83\xA9\xE3\x82\xA6\xE3\x82\xB6\xE3\x81\xA7\xE3\x81\xAF\xE5\xA4\x89\xE6\x9B\xB4\xE3\x82\x82\xE5\x89\x8A\xE9\x99\xA4\xE3\x82\x82\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x80\x82\xE3\x81\x9D\xE3\x81\xAE\xE8\xA1\x8C\xE3\x82\x92\xE5\x85\x83\xE3\x81\xAB\xE6\x88\xBB\xE3\x81\x97\xE3\x81\xA6\xE3\x81\x8B\xE3\x82\x89\xE4\xBF\x9D\xE5\xAD\x98\xE3\x81\x97\xE3\x81\xA6\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82\xE5\x85\xA5\xE5\x8A\x9B\xE5\x86\x85\xE5\xAE\xB9\xE3\x81\xAF\xE3\x81\x93\xE3\x81\xAE\xE7\x94\xBB\xE9\x9D\xA2\xE3\x81\xAB\xE6\xAE\x8B\xE3\x81\xA3\xE3\x81\xA6\xE3\x81\x84\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "\xE3\x82\xB4\xE3\x83\x9F\xE7\xAE\xB1\xE3\x81\xB8\xE7\xA7\xBB\xE5\x8B\x95", "\xE3\x81\x93\xE3\x81\xAE\xE3\x83\x8E\xE3\x83\xBC\xE3\x83\x88\xE3\x82\x92\xE3\x82\xB4\xE3\x83\x9F\xE7\xAE\xB1\xE3\x81\xB8\xE7\xA7\xBB\xE5\x8B\x95\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99\xE3\x81\x8B\xEF\xBC\x9F TCard \xE6\x9C\xAC\xE4\xBD\x93\xE3\x81\xAE\xE3\x82\xB4\xE3\x83\x9F\xE7\xAE\xB1\xE3\x81\x8B\xE3\x82\x89\xE5\xBE\xA9\xE5\x85\x83\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "\xE3\x82\xB4\xE3\x83\x9F\xE7\xAE\xB1\xE3\x81\xB8\xE7\xA7\xBB\xE5\x8B\x95\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x81\xA7\xE3\x81\x97\xE3\x81\x9F\xE3\x80\x82TCard \xE6\x9C\xAC\xE4\xBD\x93\xE3\x81\xA7\xE7\xB7\xA8\xE9\x9B\x86\xE4\xB8\xAD\xE3\x81\xA7\xE3\x81\xAA\xE3\x81\x84\xE3\x81\x8B\xE7\xA2\xBA\xE8\xAA\x8D\xE3\x81\x97\xE3\x81\xA6\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82", "\xE3\x82\xBF\xE3\x82\xB0", "\xE3\x81\x99\xE3\x81\xB9\xE3\x81\xA6", "\xE7\xB5\x9E\xE3\x82\x8A\xE8\xBE\xBC\xE3\x82\x80", "\xE3\x81\xAA\xE3\x81\x97", "\xE3\x80\x8C\x2C\xE3\x80\x8D\xE3\x81\xA7\xE5\x8C\xBA\xE5\x88\x87\xE3\x82\x8B\xE3\x80\x82\xE3\x80\x8C\x2F\xE3\x80\x8D\xE3\x81\xA7\xE9\x9A\x8E\xE5\xB1\xA4", "\xE3\x82\xBF\xE3\x82\xB0\xE3\x82\x92\xE4\xBF\x9D\xE5\xAD\x98\xE3\x81\xA7\xE3\x81\x8D\xE3\x81\xBE\xE3\x81\x9B\xE3\x82\x93\xE3\x81\xA7\xE3\x81\x97\xE3\x81\x9F\xE3\x80\x82\xE4\xBD\xBF\xE3\x81\x88\xE3\x81\xAA\xE3\x81\x84\xE5\x90\x8D\xE5\x89\x8D\xE3\x81\x8C\xE3\x81\x82\xE3\x82\x8B\xE3\x81\x8B\xE3\x80\x81\xE3\x82\xBF\xE3\x82\xB0\xE3\x81\xAE\xE6\x95\xB0\xE3\x81\x8C\xE5\xA4\x9A\xE3\x81\x99\xE3\x81\x8E\xE3\x81\xBE\xE3\x81\x99\xE3\x80\x82", "\xE6\x9C\xAA\xE6\x95\xB4\xE7\x90\x86", "\xE6\x97\xA2\xE5\xAD\x98\xE3\x81\xAE\xE3\x82\xBF\xE3\x82\xB0\xE3\x82\x92\xE8\xBF\xBD\xE5\x8A\xA0\xEF\xBC\x9A" };
    return japanese ? native : english;
}
inline constexpr char kStyle[] =
    "*{box-sizing:border-box}html{-webkit-text-size-adjust:100%;text-size-adjust:100%}"
    "body{margin:0;font:15px/1.6 'Yu Gothic UI','Hiragino Sans','Segoe UI',system-ui,sans-serif;background:#f3f1eb;color:#252525}"
    "header{position:sticky;top:0;z-index:1;display:flex;align-items:center;gap:8px;padding:6px 10px;padding-left:max(10px,env(safe-area-inset-left));padding-right:max(10px,env(safe-area-inset-right));background:#fff;border-bottom:1px solid #ddd}"
    "header form{margin:0}"
    "header h1{font-size:16px;margin:0;flex:1}header a{color:inherit;text-decoration:none}"
    ".tag{font-size:12px;color:#666;border:1px solid #ccc;border-radius:3px;padding:0 5px}"
    "button{font:inherit;min-height:32px;padding:3px 12px;border:1px solid #999;border-radius:3px;background:#fff;color:inherit}"
    "main{max-width:1100px;margin:0 auto;padding:8px 10px;padding-left:max(10px,env(safe-area-inset-left));padding-right:max(10px,env(safe-area-inset-right));padding-bottom:max(8px,env(safe-area-inset-bottom))}"
    "p.back{margin:0 0 6px}p.back a{display:inline-block;padding:4px 8px 4px 0;color:#005fb8;text-decoration:none}"
    "nav.sort{display:flex;flex-wrap:wrap;gap:4px;margin:0 0 6px;font-size:13px}"
    "nav.sort a{padding:4px 10px;border:1px solid #bbb;border-radius:3px;background:#fff;color:#252525;text-decoration:none;white-space:nowrap}nav.sort a.on{border-color:#005fb8;color:#005fb8;font-weight:600}"
    "ul.notes{list-style:none;margin:0;padding:0;display:grid;grid-template-columns:repeat(auto-fill,minmax(min(100%,250px),1fr));gap:0}"
    "ul.notes li{padding:4px;background-image:linear-gradient(rgba(0,0,0,.08),rgba(0,0,0,.08))}"
    "ul.notes a{display:block;box-sizing:border-box;height:92px;padding:8px 12px;color:#242424;text-decoration:none;overflow:hidden}"
    "ul.notes a.dark{color:#f5f3ec}ul.notes a:focus-visible{outline:2px solid #005fb8;outline-offset:-2px}"
    "ul.notes b{display:block;font-size:15px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}"
    "ul.notes span{display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical;overflow:hidden;font-size:13px;line-height:1.5;overflow-wrap:anywhere}"
    "article{padding:8px 12px;border-radius:4px;border:1px solid rgba(0,0,0,.12);overflow-wrap:anywhere}"
    "article h2{margin:0 0 6px;font-size:1.6em;line-height:1.3}pre{white-space:pre-wrap;margin:0;font:inherit}pre code,code{font-family:Consolas,'Courier New',monospace}"
    "article pre:not(.plain){overflow-x:auto}article ul,article ol{padding-left:22px}"
    "table{display:block;max-width:100%;overflow-x:auto;border-collapse:collapse}td,th{border:1px solid #999;padding:2px 6px}blockquote{margin:4px 0;padding-left:10px;border-left:3px solid #999}"
    ".image{color:#666;font-style:italic}.error{color:#c42b1c}"
    ".rich{white-space:pre-wrap;line-height:normal}.rich p{margin:0}.rich p:empty::before{content:'\\200b'}.rich ul,.rich ol{margin:0;padding-left:1.25em}pre.plain{line-height:normal}"
    ".rule{display:flex;align-items:center;gap:6px;margin:.4em 0;white-space:nowrap}.rule::before,.rule::after{content:'';border-bottom:1px solid currentColor;opacity:.55}"
    ".rule::before{width:2em}.rule::after{flex:1}"
    "form.edit{margin:0}form.edit input[type=text],form.edit textarea{display:block;width:100%;font:inherit;padding:6px;margin:0 0 6px;border:1px solid #999;border-radius:3px;background:#fff;color:#252525}"
    "form.edit textarea{min-height:60vh;line-height:1.5;resize:vertical}p.back a.act{margin-left:14px}p.fixed{margin:0 0 6px;font-size:13px;color:#666}div.tools{position:sticky;top:0;z-index:2;display:flex;flex-wrap:wrap;gap:2px;margin:0 -10px 4px;padding:2px 10px;background:#f3f1eb;border-bottom:1px solid #ddd}div.tools[hidden],div.tools div.menu[hidden]{display:none}form.edit div.tools button{box-sizing:border-box;width:auto;min-width:32px;min-height:0;height:32px;padding:0 8px;margin:0;border:0;border-radius:6px;background:transparent;color:#252525;font:inherit;font-size:15px;font-weight:600;line-height:1;cursor:pointer}form.edit div.tools button:hover{background:rgba(0,0,0,.09)}form.edit div.tools button:active{background:rgba(0,0,0,.16)}form.edit div.tools button[data-k=b]{font-weight:700}form.edit div.tools button[data-k=i]{font-family:Georgia,serif;font-style:italic}form.edit div.tools button[data-k=u]{text-decoration:underline}form.edit div.tools button[data-k=s]{text-decoration:line-through}form.edit div.tools button[data-k=l],form.edit div.tools button[data-k=p]{font-size:13px;font-weight:400}form.edit div.tools button[data-k=c]{position:relative;padding-bottom:6px}form.edit div.tools button[data-k=c]::after{content:\"\";position:absolute;left:50%;bottom:5px;width:12px;height:3px;margin-left:-6px;background:#D63027}div.tools div.menu{position:absolute;z-index:5;display:flex;flex-direction:column;min-width:150px;padding:4px 0;background:#fff;border:1px solid #bbb;border-radius:6px;box-shadow:0 4px 14px rgba(0,0,0,.18)}form.edit div.tools div.menu button{height:34px;padding:0 14px 0 28px;border-radius:0;position:relative;text-align:left;font-size:14px;font-weight:400}div.tools div.menu button i{position:absolute;left:9px;top:11px;width:12px;height:12px;border-radius:2px}div.tools div.menu button i.any{background:linear-gradient(90deg,#D03030,#E0B020,#1B7D41,#1969B4,#8B46A6)}div.tools div.menu button.on::before{content:\"\\2713\";position:absolute;left:9px}div.tools div.menu hr{width:100%;margin:4px 0;border:0;border-top:1px solid #ddd}div.tools input[type=color]{position:absolute;left:0;top:32px;width:1px;height:1px;padding:0;border:0;opacity:0;pointer-events:none}div.rich{min-height:60vh;padding:6px;margin:0 0 6px;border:1px solid #999;border-radius:3px;background:#fff;color:#252525;line-height:1.5;white-space:pre-wrap;overflow-wrap:anywhere;outline:none}div.rich:focus{border-color:#005fb8}div.rich div[data-l]{position:relative;padding-left:1.5em}div.rich div[data-l]::before{position:absolute;left:.3em;content:\"\\2022\"}div.rich div[data-l=\"2\"]::before{left:0;content:attr(data-n) \".\"}div.rich div.lock{color:#777;background:#f1f1f1;border-radius:3px;-webkit-user-select:none;user-select:none}p.del{margin:28px 0 0;text-align:right;font-size:13px}p.del a{color:#b3261e}form.ask button{margin-right:14px}nav.sort a.new{border-color:#005fb8;color:#005fb8}"
    "details.tagbox{margin:0 0 6px;font-size:13px;color:#666}details.tagbox summary{cursor:pointer;padding:2px 0}details.tagbox form{display:flex;gap:4px;margin:4px 0 0}"
    "details.tagbox input[type=text]{flex:1;min-width:0;font:inherit;padding:4px 6px;border:1px solid #999;border-radius:3px;background:#fff;color:#252525}"
    "details.tagbox form{flex-wrap:wrap}details.tagbox .more{order:1;flex:1 0 100%;max-height:9.5em;overflow:auto;margin:2px 0 0}details.tagbox .more label{display:inline-block;margin:3px 12px 3px 0;white-space:nowrap}"
    "form.pick{display:flex;gap:4px;margin:0}form.pick select{font:inherit;min-height:30px;max-width:18em;border:1px solid #bbb;border-radius:3px;background:#fff;color:#252525}form.pick button{min-height:30px;padding:2px 10px}"
    "ul.notes i{display:block;font-style:normal;font-size:12px;opacity:.72;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}ul.notes a.t span{-webkit-line-clamp:1}"
    "[hidden]{display:none!important}"
    "form.login{max-width:320px;margin:40px auto;padding:12px;background:#fff;border:1px solid #ddd;border-radius:4px}"
    "form.login input{width:100%;font:inherit;padding:6px;margin:4px 0 8px}form.login button{width:100%;min-height:40px}"
    // Phones: full-width tiles, thumb-sized controls, and 16px inputs so the page is not zoomed on focus.
    "@media (max-width:600px){body{font-size:16px}main{padding-top:6px}header h1{font-size:17px}"
    "nav.sort a{flex:1;text-align:center;padding:8px 6px}button{min-height:40px}"
    "details.tagbox{font-size:14px}details.tagbox summary{padding:6px 0}details.tagbox input[type=text]{font-size:16px;padding:8px}form.pick{flex:1 0 100%}form.pick select{flex:1;max-width:none;min-height:40px;font-size:16px}form.pick button{min-height:40px}ul.notes a.t span{-webkit-line-clamp:2}"
    "ul.notes a{height:auto;min-height:84px;padding:10px 12px}ul.notes b{font-size:16px}ul.notes span{font-size:14px;-webkit-line-clamp:3}"
    "article{padding:10px 12px}form.login{margin:24px 12px;max-width:none}form.login input{font-size:16px;padding:8px}"
    "form.edit input[type=text],form.edit textarea{font-size:16px;padding:8px}form.edit button{width:100%}}";

// The only script the site serves. It replaces the body of a live note with the server-rendered, already sanitized
// fragment once a second, pauses while the tab is hidden, and reloads when the session has ended.
inline constexpr char kScript[] =
    "(function(){'use strict';var a=document.querySelector('article[data-live]');if(!a||!window.fetch)return;"
    "var b=a.querySelector('.body'),u=a.getAttribute('data-live'),busy=false,last=b.innerHTML,t=setInterval(tick,1000);"
    "function tick(){if(document.hidden||busy)return;busy=true;"
    "fetch(u,{credentials:'same-origin',cache:'no-store',redirect:'manual'}).then(function(r){"
    "if(r.status!==200){clearInterval(t);if(r.type==='opaqueredirect'||r.status===303)location.reload();return null}return r.text()})"
    ".then(function(h){if(h!==null&&h!==last){last=h;b.innerHTML=h}}).catch(function(){}).then(function(){busy=false})}})();";

// Builds the real entrance button at run time; the form in the markup of the top page is a decoy.
inline constexpr char kGate[] =
    "(function(){'use strict';var g=document.getElementById('g');if(!g)return;var f=document.createElement('form');"
    "f.method='post';f.action='/enter';f.className='login';var i=document.createElement('input');i.type='hidden';i.name='t';"
    "i.value=g.getAttribute('data-t');var b=document.createElement('button');b.type='submit';b.textContent=g.getAttribute('data-l');"
    "f.appendChild(i);f.appendChild(b);g.appendChild(f)})();";

inline std::string Stamp(uint64_t ticks)
{
    FILETIME utc{ static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32) }, local{};
    SYSTEMTIME time{};
    if (!ticks || !FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &time)) return {};
    char text[32]{};
    sprintf_s(text, "%04u-%02u-%02u %02u:%02u", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute);
    return text;
}
inline std::string Page(const Words& words, bool japanese, std::string_view title, std::string_view header, std::string_view main)
{
    std::string out = "<!doctype html><html lang=\"";
    out += japanese ? "ja" : "en";
    out += "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1,viewport-fit=cover\"><meta name=\"format-detection\" content=\"telephone=no\"><meta name=\"robots\" content=\"noindex\"><title>";
    Escape(out, title);
    out += "</title><link rel=\"stylesheet\" href=\"/style.css\"></head><body><header><h1><a href=\"/\">";
    out += words.title;
    out += "</a></h1>";
    out.append(header);
    out += "</header><main>";
    out.append(main);
    out += "</main></body></html>";
    return out;
}
// Pages shown before sign-in do not name the product.
inline std::string Bare(bool japanese, std::string_view main)
{
    std::string out = "<!doctype html><html lang=\"";
    out += japanese ? "ja" : "en";
    out += "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1,viewport-fit=cover\"><meta name=\"robots\" content=\"noindex,nofollow\"><title>";
    out += japanese ? "\xE3\x82\x88\xE3\x81\x86\xE3\x81\x93\xE3\x81\x9D" : "Welcome";
    out += "</title><link rel=\"stylesheet\" href=\"/style.css\"></head><body><main>";
    out.append(main);
    out += "</main></body></html>";
    return out;
}
// The visible way in is the button gate.js builds. The sign-in form and link in the markup are never shown;
// only a client that reads the markup instead of the page submits or follows them.
inline std::string TopPage(bool japanese, std::string_view ticket)
{
    std::string main = "<form id=\"s\" method=\"post\" action=\"/signin\" hidden inert aria-hidden=\"true\" autocomplete=\"off\">"
        "<label>User<input type=\"text\" name=\"user\" tabindex=\"-1\" autocomplete=\"off\"></label>"
        "<label>Password<input type=\"password\" name=\"password\" tabindex=\"-1\" autocomplete=\"off\"></label>"
        "<button type=\"submit\" tabindex=\"-1\">Sign in</button><a href=\"/account/recover\" tabindex=\"-1\" rel=\"nofollow\">Forgot password</a></form>"
        "<div id=\"g\" data-t=\"";
    Escape(main, ticket);
    main += "\" data-l=\"";
    main += japanese ? "\xE7\xB6\x9A\xE3\x81\x91\xE3\x82\x8B" : "Continue";
    main += "\"></div><noscript><p>";
    main += japanese ? "JavaScript \xE3\x82\x92\xE6\x9C\x89\xE5\x8A\xB9\xE3\x81\xAB\xE3\x81\x97\xE3\x81\xA6\xE3\x81\x8F\xE3\x81\xA0\xE3\x81\x95\xE3\x81\x84\xE3\x80\x82" : "Enable JavaScript to continue.";
    main += "</p></noscript><script src=\"/gate.js\" defer></script>";
    return Bare(japanese, main);
}
inline std::string LoginPage(const Words& words, bool japanese, const char* error)
{
    std::string main = "<form class=\"login\" method=\"post\" action=\"/login\"><label>";
    main += words.password;
    main += "<input type=\"password\" name=\"password\" autocomplete=\"current-password\" autofocus required maxlength=\"256\"></label>";
    if (error) { main += "<p class=\"error\">"; main += error; main += "</p>"; }
    main += "<button type=\"submit\">"; main += words.signIn; main += "</button></form>";
    return Bare(japanese, main);
}
inline std::string HeaderTools(const Words& words, bool viewOnly, std::string_view csrf)
{
    std::string out;
    if (viewOnly) { out += "<span class=\"tag\">"; out += words.viewOnly; out += "</span>"; }
    out += "<form method=\"post\" action=\"/logout\"><input type=\"hidden\" name=\"csrf\" value=\"";
    Escape(out, csrf);
    out += "\"><button type=\"submit\">"; out += words.signOut; out += "</button></form>";
    return out;
}
// Same rule as the app's tile: light ink on dark paper.
inline bool DarkPaper(const std::string& color)
{
    if (!SafeColor(color)) return false;
    const auto part = [&](size_t at) { return static_cast<int>(strtol(color.substr(at, 2).c_str(), nullptr, 16)); };
    return (299 * part(1) + 587 * part(3) + 114 * part(5)) / 1000 < 150;
}
// Display-only order chosen in the browser: field c(reated), m(odified) or t(itle); direction a(scending) or d(escending).
struct Order { char field = 'm', direction = 'd'; };
inline bool ParseOrder(std::string_view text, Order& order)
{
    if (text.size() != 2 || (text[0] != 'c' && text[0] != 'm' && text[0] != 't') || (text[1] != 'a' && text[1] != 'd')) return false;
    order.field = text[0]; order.direction = text[1]; return true;
}
inline void Arrange(std::vector<Summary>& notes, Order order)
{
    std::vector<std::wstring> titles;
    std::vector<size_t> rows(notes.size());
    for (size_t i = 0; i < rows.size(); ++i) rows[i] = i;
    if (order.field == 't') for (const auto& note : notes) titles.push_back(Wide(note.title));
    std::stable_sort(rows.begin(), rows.end(), [&](size_t left, size_t right) {
        int compared = 0;
        if (order.field == 't') compared = CompareStringOrdinal(titles[left].c_str(), -1, titles[right].c_str(), -1, TRUE) - CSTR_EQUAL;
        else { const auto a = order.field == 'c' ? notes[left].created : notes[left].updated, b = order.field == 'c' ? notes[right].created : notes[right].updated; compared = a < b ? -1 : a > b ? 1 : 0; }
        return order.direction == 'd' ? compared > 0 : compared < 0;
    });
    std::vector<Summary> sorted;
    for (const auto row : rows) sorted.push_back(std::move(notes[row]));
    notes = std::move(sorted);
}
// What an edit form carries: the note id (empty for a new note), the title and text it started from, and the edited ones.
// mbase / mtext: the note's lines in the marked form (with formatting), for the tool bar; rich: the note is a formatted note.
struct Draft { std::string id, title0, title, base, text, mbase, mtext; bool rich = false; };
inline void Field(std::string& out, const char* name, std::string_view value)
{
    out += "<input type=\"hidden\" name=\""; out += name; out += "\" value=\"";
    // Line ends inside an attribute are written as references so that the value returns exactly as sent.
    for (const char c : value) { if (c == '\n') out += "&#10;"; else if (c == '\r') out += "&#13;"; else Escape(out, std::string_view(&c, 1)); }
    out += "\">";
}
// An attribute value that returns exactly as written, line ends included.
inline void Attr(std::string& out, std::string_view value)
{
    for (const char c : value) { if (c == '\n') out += "&#10;"; else if (c == '\r') out += "&#13;"; else Escape(out, std::string_view(&c, 1)); }
}
inline std::string EditPage(const Words& words, bool japanese, std::string_view csrf, const Draft& draft, const char* message)
{
    const bool creating = draft.id.empty(), tools = creating || draft.rich;
    std::string main = "<p class=\"back\"><a href=\"";
    if (creating) main += "/"; else { main += "/note/"; Escape(main, draft.id); }
    main += "\">&larr; "; main += creating ? words.back : words.cancel; main += "</a></p><form class=\"edit\" method=\"post\" action=\"";
    if (creating) main += "/new"; else { main += "/note/"; Escape(main, draft.id); main += "/edit"; }
    main += "\">";
    Field(main, "csrf", csrf);
    if (!creating) { Field(main, "title0", draft.title0); Field(main, "base", draft.base); }
    if (message) { main += "<p class=\"error\">"; main += message; main += "</p>"; }
    main += "<input type=\"text\" name=\"title\" maxlength=\"200\" autocomplete=\"off\" placeholder=\""; main += words.titleHint; main += "\" value=\""; Escape(main, draft.title);
    main += "\">";
    if (tools) {
        // Shown by /edit.js, which also builds the editing surface from data-m; without the script the text area below is the editor.
        // Same order, labels and menus as the tool row of the TCard editor (no image tool: a browser cannot hand TCard a file).
        const auto tool = [&](const char* key, const char* tip, std::string_view label) {
            main += "<button type=\"button\" data-k=\""; main += key; main += "\" title=\""; main += tip; main += "\">"; main += label; main += "</button>";
        };
        main += "<div class=\"tools\" hidden data-m=\""; Attr(main, draft.mtext); main += "\" data-b=\""; Attr(main, draft.mbase); main += "\">";
        tool("b", words.bold, "B"); tool("i", words.italic, "I"); tool("u", words.underline, "U"); tool("s", words.strike, "ab");
        tool("l", words.listTip, words.list); tool("c", words.color, "A"); tool("p", words.size, "100%"); tool("=", words.stop, "&#128204;");
        main += "<div class=\"menu\" data-for=\"c\" hidden><button type=\"button\" data-c=\"\"><i></i>"; main += words.inkDefault; main += "</button>";
        // The inks of the text colour menu of the TCard editor.
        const std::pair<const char*, const char*> inks[] = { { "D03030", words.red }, { "1969B4", words.blue }, { "1B7D41", words.green }, { "8B46A6", words.purple } };
        for (const auto& [ink, name] : inks) { main += "<button type=\"button\" data-c=\""; main += ink; main += "\"><i style=\"background-color:#"; main += ink; main += "\"></i>"; main += name; main += "</button>"; }
        main += "<button type=\"button\" data-c=\"?\"><i class=\"any\"></i>"; main += words.other; main += "</button></div><div class=\"menu\" data-for=\"p\" hidden>";
        for (const char* percent : { "90", "100", "110", "125", "150" }) { main += "<button type=\"button\" data-p=\""; main += percent; main += "\">"; main += percent; main += "%</button>"; }
        main += "<hr><button type=\"button\" data-p=\"?\" data-q=\""; main += words.size; main += " 50-200\">"; main += words.custom; main += "</button></div><input type=\"color\" tabindex=\"-1\" aria-hidden=\"true\"></div>";
    }
    // The parser drops one line end directly after the opening tag, so one is always written.
    main += "<textarea name=\"text\" autocomplete=\"off\" spellcheck=\"false\">\n"; Escape(main, draft.text);
    main += "</textarea><button type=\"submit\">"; main += words.save; main += "</button></form>";
    if (tools) main += "<script src=\"/edit.js\" defer></script>";
    return Page(words, japanese, creating ? std::string_view(words.create) : draft.title.empty() ? std::string_view(words.untitled) : std::string_view(draft.title), HeaderTools(words, false, csrf), main);
}
// What TCard said about tags for one page; known is false when it gave no answer (an older TCard, or tags not readable).
struct TagView {
    bool known = false;
    std::string active;                                    // The tag the list is narrowed to, as TCard accepted it.
    std::vector<std::pair<std::string, uint64_t>> rows;    // Tags in use with their note counts, parents first.
    std::map<std::string, std::string> notes;              // Note id -> its tag names, one per line.
    std::set<std::string> hits;                            // Notes the active tag covers.
};
inline std::string TagLine(std::string_view names)
{
    std::string line;
    for (const char c : names) { if (c == '\n') line += " \xC2\xB7 "; else line.push_back(c); }
    return line;
}
inline std::string ListPage(const Words& words, bool japanese, bool viewOnly, std::string_view csrf, const std::vector<Summary>& notes, Order order, const TagView& tags = {})
{
    std::string main = "<nav class=\"sort\">";
    if (!viewOnly) { main += "<a class=\"new\" href=\"/new\">+ "; main += words.create; main += "</a>"; }
    const std::pair<char, const char*> fields[] = { { 'c', words.byCreated }, { 'm', words.byModified }, { 't', words.byTitle } };
    for (const auto& [field, label] : fields) {
        // The active field toggles its direction; another field starts with the app's default for it.
        const bool active = field == order.field;
        const char direction = active ? (order.direction == 'd' ? 'a' : 'd') : (field == 't' ? 'a' : 'd');
        main += "<a href=\"/?sort="; main += field; main += direction;
        if (!tags.active.empty()) { main += "&amp;tag="; Query(main, tags.active); }
        main += "\"";
        if (active) main += " class=\"on\"";
        main += ">"; main += label;
        if (active) main += order.direction == 'd' ? " &#9660;" : " &#9650;";
        main += "</a>";
    }
    if (tags.known && (!tags.rows.empty() || !tags.active.empty())) {
        // A plain form: the choice travels in the address, so it needs no script and is not remembered.
        main += "<form class=\"pick\" method=\"get\" action=\"/\"><select name=\"tag\" aria-label=\""; main += words.tags; main += "\"><option value=\"\">"; main += words.tags; main += ": "; main += words.allTags; main += "</option>";
        main += tags.active == "/" ? "<option value=\"/\" selected>" : "<option value=\"/\">"; main += words.untagged; main += "</option>";
        bool listed = tags.active == "/";
        const auto option = [&](std::string_view name, uint64_t count) {
            const bool on = name == tags.active; listed = listed || on;
            main += "<option value=\""; Escape(main, name); main += on ? "\" selected>" : "\">"; Escape(main, name);
            if (count) { main += " ("; main += std::to_string(count); main += ")"; }
            main += "</option>";
        };
        for (const auto& [name, count] : tags.rows) option(name, count);
        if (!tags.active.empty() && !listed) option(tags.active, 0);
        main += "</select><button type=\"submit\">"; main += words.narrow; main += "</button></form>";
    }
    main += "</nav>";
    if (notes.empty()) { main += "<p>"; main += words.empty; main += "</p>"; }
    else {
        main += "<ul class=\"notes\">";
        for (const auto& note : notes) {
            const bool colored = SafeColor(note.color);
            main += "<li";
            if (colored) main += " style=\"background-color:" + note.color + "\"";
            main += "><a href=\"/note/"; Escape(main, note.id); main += "\"";
            const auto tagged = tags.notes.find(note.id); const bool hasTags = tagged != tags.notes.end() && !tagged->second.empty();
            const bool dark = DarkPaper(note.color);
            if (dark || hasTags) { main += " class=\""; main += dark ? (hasTags ? "dark t" : "dark") : "t"; main += "\""; }
            if (colored) main += " style=\"background-color:" + note.color + "\"";
            main += "><b>"; Escape(main, note.title.empty() ? std::string_view(words.untitled) : std::string_view(note.title));
            main += "</b><span>"; Escape(main, note.excerpt); main += "</span>";
            if (hasTags) { main += "<i>"; Escape(main, TagLine(tagged->second)); main += "</i>"; }
            main += "</a></li>";
        }
        main += "</ul>";
    }
    return Page(words, japanese, words.title, HeaderTools(words, viewOnly, csrf), main);
}
inline std::string NotePage(const Words& words, bool japanese, bool viewOnly, std::string_view csrf, const Note& note, std::string_view tagNames = {}, bool tagEdit = false, const std::vector<std::pair<std::string, uint64_t>>* known = nullptr)
{
    const bool live = (note.summary.flags & kFlagLive) != 0;
    std::string main = "<p class=\"back\"><a href=\"/\">&larr; "; main += words.back; main += "</a>";
    if (!viewOnly && (note.summary.flags & kFlagEditable)) { main += "<a class=\"act\" href=\"/note/"; Escape(main, note.summary.id); main += "/edit\">"; main += words.edit; main += "</a>"; }
    main += "</p>";
    if (!viewOnly && !(note.summary.flags & kFlagEditable)) { main += "<p class=\"fixed\">"; main += words.fixed; main += "</p>"; }
    if (tagEdit) {
        // Closed it reads like the plain line; open it is one text field. The end field proves the form arrived whole.
        std::string typed; for (const char c : tagNames) { if (c == '\n') typed += ", "; else typed.push_back(c); }
        main += "<details class=\"tagbox\"><summary>"; main += words.tags; main += ": ";
        if (tagNames.empty()) main += words.noTags; else Escape(main, TagLine(tagNames));
        main += "</summary><form method=\"post\" action=\"/note/"; Escape(main, note.summary.id); main += "/tags\">";
        Field(main, "csrf", csrf); Field(main, "base", tagNames);
        main += "<input type=\"text\" name=\"tags\" autocomplete=\"off\" placeholder=\""; main += words.tagsHint; main += "\" value=\""; Escape(main, typed); main += "\">";
        // Tags other notes use, as check boxes (no script needed): a checked one is added to what is typed. They stand
        // before the end field in the form, so a cut-off request is still refused; the style sheet shows them last.
        if (known) {
            std::set<std::string_view> have; for (size_t from = 0; from <= tagNames.size();) { const auto stop = (std::min)(tagNames.find('\n', from), tagNames.size()); have.insert(tagNames.substr(from, stop - from)); from = stop + 1; }
            std::string more; size_t shown = 0;
            for (const auto& [name, count] : *known) {
                if (!count || have.contains(name) || shown >= 200) continue;
                more += "<label><input type=\"checkbox\" name=\"add\" value=\""; Escape(more, name); more += "\"> "; Escape(more, name); more += "</label>"; ++shown;
            }
            if (shown) { main += "<div class=\"more\">"; main += words.tagsPick; main += " "; main += more; main += "</div>"; }
        }
        Field(main, "end", "1");
        main += "<button type=\"submit\">"; main += words.save; main += "</button></form></details>";
    }
    else if (!tagNames.empty()) { main += "<p class=\"fixed\">"; main += words.tags; main += ": "; Escape(main, TagLine(tagNames)); main += "</p>"; }
    main += "<article";
    if (live) { main += " data-live=\"/note/"; Escape(main, note.summary.id); main += "/body\""; }
    // TCard's font for this note; the device falls back to its own fonts when the family is not installed.
    std::string style, family;
    for (const char c : note.font) if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7f && !strchr("'\"\\;:<>{}()&,", c)) family.push_back(c);
    if (SafeColor(note.summary.color)) style += "background-color:" + note.summary.color + ";";
    if (!family.empty() && family.size() <= 64) { style += "font-family:'"; style += family; style += "','Yu Gothic UI','Hiragino Sans','Segoe UI',system-ui,sans-serif;"; }
    if (note.size >= 40 && note.size <= 960) style += "font-size:" + std::to_string(note.size / 10) + "." + std::to_string(note.size % 10) + "pt;";
    if (!style.empty()) { main += " style=\""; Escape(main, style); main += "\""; }
    main += "><h2>"; Escape(main, note.summary.title.empty() ? std::string_view(words.untitled) : std::string_view(note.summary.title)); main += "</h2>";
    main += "<div class=\"body\">"; main += Body(note); main += "</div></article>";
    // Far from the edit link and behind a second page, so that one stray tap moves nothing.
    if (!viewOnly) { main += "<p class=\"del\"><a href=\"/note/"; Escape(main, note.summary.id); main += "/delete\">"; main += words.trash; main += "</a></p>"; }
    if (live) main += "<script src=\"/app.js\" defer></script>";
    return Page(words, japanese, note.summary.title.empty() ? std::string_view(words.untitled) : std::string_view(note.summary.title), HeaderTools(words, viewOnly, csrf), main);
}
// The question before a note goes to the trash; only its button changes anything.
inline std::string TrashPage(const Words& words, bool japanese, std::string_view csrf, std::string_view id)
{
    std::string main = "<form class=\"ask\" method=\"post\" action=\"/note/"; Escape(main, id); main += "/delete\">";
    Field(main, "csrf", csrf);
    main += "<p>"; main += words.trashAsk; main += "</p><p><button type=\"submit\">"; main += words.trash; main += "</button><a href=\"/note/"; Escape(main, id); main += "\">"; main += words.cancel; main += "</a></p></form>";
    return Page(words, japanese, words.trash, HeaderTools(words, false, csrf), main);
}
inline std::string MessagePage(const Words& words, bool japanese, const char* message)
{
    std::string main = "<p>"; main += message; main += "</p><p><a href=\"/\">&larr; "; main += words.back; main += "</a></p>";
    return Page(words, japanese, words.title, {}, main);
}
}
