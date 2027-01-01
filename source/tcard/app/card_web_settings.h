#pragma once
// Browser access owner inside TCard. The optional TCardWeb.exe handles TLS/HTTP/sessions in its own
// processes and reaches notes only through the fixed operations answered here on the UI thread.
// View-only is the default and is enforced here: every operation that changes a note first checks TCard's own
// saved mode (g_web_edit), whatever the worker was told. Edits are merged line by line and saved by TCard.
// Included inside the host's translation-unit scope; its headers are included at the top of tcard_host.cpp.

constexpr UINT kWebRequest = WM_APP + 20;
// Same minimum as the worker (tcard_portal::kPasswordMinimum); the worker refuses shorter input on its own.
constexpr size_t kWebPasswordMinimum = 8;

struct WebSettings { bool enabled = false, local = false, named = false, edit = false; unsigned port = 0, days = 30; std::wstring hosts; };
struct WebCall {
    tcard_portal::Op op{};
    std::string request, response;
    tcard_portal::Status status = tcard_portal::Status::Busy;
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~WebCall() { if (done) CloseHandle(done); }
};
tcard_portal::Host g_web_host;
std::mutex g_web_mutex;
std::deque<std::shared_ptr<WebCall>> g_web_calls;
std::atomic<bool> g_web_stopping = false;
const wchar_t* g_web_state = L"web.off";
bool g_web_edit = false; // UI thread: the saved mode. False refuses every write operation.
// Defined in tcard_host.cpp, where the editor and pop-out state is visible.
bool card_web_busy();
bool card_web_held(const std::wstring& id);
std::wstring card_web_keep();
void card_web_refresh(const std::wstring& keep, const std::wstring& id);

std::wstring card_web_exe() { return module_dir() + L"\\TCardWeb.exe"; }
std::wstring card_web_data() { return module_dir() + L"\\tcard-web"; }
bool card_web_file(const std::wstring& path)
{
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}
bool card_web_available() { return card_web_file(card_web_exe()); }
bool card_web_password() { return card_web_file(card_web_data() + L"\\auth.bin"); }
WebSettings card_web_read()
{
    const auto ini = preferences_path();
    WebSettings settings;
    // Contract boundary: TCard.ini is TCard's own settings file and is read with the Profile API throughout
    // (card_preferences.h, card_sync_client.h). This section holds ASCII numbers only, so the file's code page cannot alter them.
    const auto number = [&](const wchar_t* key, int fallback) { return GetPrivateProfileIntW(L"TCardWeb", key, fallback, ini.c_str()); };
    settings.enabled = number(L"Enabled", 0) != 0;
    // INI-only: LocalOnly=1 binds 127.0.0.1 so nothing is reachable from the network (used by local checks).
    settings.local = number(L"LocalOnly", 0) != 0;
    const auto port = number(L"Port", 0);
    const auto days = number(L"SessionDays", 30);
    settings.port = port >= 1 && port <= 65535 ? port : 0;
    settings.days = days >= 1 && days <= 365 ? days : 30;
    // Optional: refuse public addresses that have no reverse-DNS name. Off by default, because some mobile lines have none.
    settings.named = number(L"RequireHostName", 0) != 0;
    // Contract boundary: same TCard.ini convention; the value is restricted to ASCII host-name characters when written.
    const auto text = [&](const wchar_t* key) { wchar_t value[4096]{}; GetPrivateProfileStringW(L"TCardWeb", key, L"", value, ARRAYSIZE(value), ini.c_str()); return std::wstring(value); };
    settings.hosts = text(L"DenyHosts");
    // Anything but the exact word keeps the default: view only.
    settings.edit = text(L"Mode") == L"edit";
    if (!settings.port) {
        // No fixed default port: a well-known number would be swept by scanners. One number in 40000-49999 is
        // proposed per run and becomes permanent when the settings dialog is saved; access cannot be enabled before that.
        static unsigned proposed = 0;
        if (!proposed) {
            LARGE_INTEGER counter{}; QueryPerformanceCounter(&counter);
            uint64_t seed = static_cast<uint64_t>(counter.QuadPart) ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 32) ^ GetTickCount64();
            seed ^= seed >> 33; seed *= 0xff51afd7ed558ccdull; seed ^= seed >> 33;
            proposed = 40000 + static_cast<unsigned>(seed % 10000);
            if (proposed == tcard_bridge::ReadSettings(ini).listenPort) proposed = proposed == 49999 ? 40000 : proposed + 1;
        }
        settings.port = proposed;
    }
    return settings;
}
bool card_web_write(const WebSettings& settings)
{
    const auto ini = preferences_path();
    // Contract boundary: same TCard.ini convention as the reader above; ASCII keys and values only.
    const auto put = [&](const wchar_t* key, const std::wstring& value) { return WritePrivateProfileStringW(L"TCardWeb", key, value.c_str(), ini.c_str()) != FALSE; };
    return put(L"Enabled", settings.enabled ? L"1" : L"0") && put(L"Port", std::to_wstring(settings.port)) &&
        put(L"SessionDays", std::to_wstring(settings.days)) && put(L"Mode", settings.edit ? L"edit" : L"view") && put(L"DenyHosts", settings.hosts) &&
        put(L"RequireHostName", settings.named ? L"1" : L"0");
}

// UI thread only. Ids leave TCard in a URL-safe form; anything else is simply not offered.
bool card_web_summary(const tcard::CardRecord& card, tcard_portal::Summary& summary)
{
    std::wstring id = card.id;
    if (id.size() > 2 && id.front() == L'{' && id.back() == L'}') id = id.substr(1, id.size() - 2);
    if (id.empty() || id.size() > tcard_portal::kIdLimit) return false;
    for (const wchar_t c : id) if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'-' || c == L'_')) return false;
    auto title = card.title;
    if (title.size() > 200) title.resize(200);
    summary.id = tcard_portal::Utf8(id); summary.title = tcard_portal::Utf8(title); summary.color = tcard_portal::Utf8(card.color);
    summary.updated = (static_cast<uint64_t>(card.updatedUtc.dwHighDateTime) << 32) | card.updatedUtc.dwLowDateTime;
    summary.created = (static_cast<uint64_t>(card.createdUtc.dwHighDateTime) << 32) | card.createdUtc.dwLowDateTime;
    summary.excerpt = tcard_portal::Utf8(card_excerpt(card));
    summary.flags = card.richHtml ? tcard_portal::kFlagRich : card.markdown ? tcard_portal::kFlagMarkdown : 0;
    if (card.live && card.source.find(L"<%") != std::wstring::npos) summary.flags |= tcard_portal::kFlagLive;
    return true;
}
// The text view the browser editor works on: one line per paragraph (core/card_portal_lines.h for formatted notes).
struct WebView { tcard_portal::RichLines rich; bool formatted = false; };
// False when the note cannot be read or is larger than the editor's limit; such a note is view-only in the browser.
bool card_web_view(const tcard::CardRecord& card, WebView& view)
try {
    view = {}; view.formatted = card.richHtml;
    if (card.richHtml) tcard_portal::ReadRich(card.source, tcard_text(L"web.line_image", L"[image]"), view.rich);
    else view.rich.lines = tcard_portal::SplitLines(card.source);
    return tcard_portal::Utf8(tcard_portal::JoinLines(view.rich.lines, L"\n")).size() <= tcard_portal::kEditLimit &&
        tcard_portal::Utf8(tcard_portal::JoinLines(view.rich.marked, L"\n")).size() <= 2 * tcard_portal::kEditLimit;
}
catch (...) { view = {}; return false; } // A note that cannot be read as lines is simply not offered for editing.
std::wstring card_web_date()
{
    SYSTEMTIME now{}; GetLocalTime(&now); wchar_t date[32]{};
    swprintf_s(date, L"%04u/%02u/%02u %02u:%02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    return date;
}
// The note's new source for the merged lines.
tcard_portal::Status card_web_compose(const tcard::CardRecord& card, const WebView& view, const tcard_portal::Lines& merged, std::wstring& source, bool marked)
{
    using namespace tcard_portal;
    if (view.formatted) {
        const auto composed = ComposeRich(view.rich, merged, source, marked, card_web_date());
        return composed == Composed::Okay ? Status::Okay : composed == Composed::Locked ? Status::Locked : Status::Invalid;
    }
    const auto& old = card.source;
    const wchar_t* newline = old.find(L"\r\n") != std::wstring::npos ? L"\r\n" : old.find(L'\n') != std::wstring::npos ? L"\n" : old.find(L'\r') != std::wstring::npos ? L"\r" : L"\r\n";
    source = JoinLines(merged, newline); return Status::Okay;
}
// Text from the browser: valid UTF-8 only, and no control characters except tab and line ends.
bool card_web_text(const std::string& bytes, std::wstring& text, bool line)
{
    const auto wide = tcard_portal::Wide(bytes);
    if (!bytes.empty() && wide.empty()) return false;
    text.clear();
    for (const wchar_t c : wide) {
        if (c == L'\r' || c == L'\n') { if (!line) text += c; else if (c == L'\n') text += L' '; }
        else if (c == L'\t' || (c >= 0x20 && c != 0x7f)) text += c;
    }
    return true;
}
std::wstring card_web_title(std::wstring title)
{
    while (!title.empty() && iswspace(title.back())) title.pop_back();
    size_t start = 0; while (start < title.size() && iswspace(title[start])) ++start;
    title.erase(0, start);
    if (title.size() > 200) title.resize(200);
    return title;
}
bool card_remove_note(std::wstring id); // tcard_host.cpp: the move to the trash behind Delete.
// Create and Save. Nothing here writes a file itself: the note goes through the same save as an edit made in TCard,
// so history, encryption and synchronization apply unchanged.
tcard_portal::Status card_web_write(tcard_portal::Op op, std::string_view request, std::string& response)
{
    using namespace tcard_portal;
    Reader reader{ request }; Writer writer;
    const bool marked = op == Op::SaveMarked || op == Op::CreateMarked;
    if (op == Op::Create || op == Op::CreateMarked) {
        std::string titleBytes, textBytes; std::wstring title, text;
        if (!reader.Text(titleBytes, kTitleLimit) || !reader.Text(textBytes, 2 * kEditLimit) || !reader.End() ||
            !card_web_text(titleBytes, title, true) || !card_web_text(textBytes, text, false)) return Status::Invalid;
        auto lines = SplitLines(text);
        // Marked lines: the note is written with its formatting. Without any formatting it is the same note as a plain create.
        tcard_rich::Document styled; bool decorated = false;
        if (marked) {
            const auto date = card_web_date();
            for (auto& line : lines) {
                tcard_rich::Paragraph paragraph;
                if (ParseMarked(line, date, paragraph) != Marked::Okay) return Status::Invalid;
                decorated = decorated || paragraph.list || paragraph.checkpoint || std::any_of(paragraph.runs.begin(), paragraph.runs.end(), [](const auto& run) { return !(run.style == tcard_rich::Style{}); });
                line = (paragraph.list == 1 ? L"- " : paragraph.list == 2 ? std::to_wstring(paragraph.number) + L". " : L"") + tcard_rich::paragraph_text(paragraph);
                styled.paragraphs.push_back(std::move(paragraph));
            }
        }
        title = card_web_title(title);
        if (title.empty() && BlankLines(lines)) return Status::Blank;
        if (Utf8(JoinLines(lines, L"\n")).size() > kEditLimit) return Status::Invalid;
        // Same record as the "+ New" button makes.
        tcard::CardRecord card; tcard_apply_defaults(card);
        auto serial = GetTickCount64();
        const auto taken = [&](const std::wstring& id) { return std::any_of(g_cards.begin(), g_cards.end(), [&](const auto& value) { return value.id == id; }); };
        while (taken(std::to_wstring(serial))) ++serial;
        card.id = std::to_wstring(serial);
        card.title = title.empty() ? std::wstring(tcard_text(L"status.untitled_card", L"Untitled card")) : title;
        if (decorated) card.markdown = false;
        card.richHtml = !card.markdown;
        card.source = !card.richHtml ? JoinLines(lines, L"\r\n") : marked && !styled.paragraphs.empty() ? tcard_rich::serialize(styled) : tcard_rich::serialize(tcard_rich::plain(JoinLines(lines, L"\n")));
        const auto keep = card_web_keep();
        std::vector<tcard::CardRecord> created{ card };
        if (!card_save_records(created)) return Status::Store;
        g_cards.insert(g_cards.begin(), created[0]);
        card_web_refresh(keep, card.id);
        writer.Text(Utf8(card.id)); response = std::move(writer.bytes); return Status::Okay;
    }
    std::string id;
    if (!reader.Text(id, kIdLimit)) return Status::Invalid;
    size_t index = g_cards.size(); Summary row;
    for (size_t i = 0; i < g_cards.size(); ++i) { Summary candidate; if (card_web_summary(g_cards[i], candidate) && candidate.id == id) { index = i; row = std::move(candidate); break; } }
    if (index == g_cards.size()) return Status::Missing;
    if (op == Op::Delete) {
        if (!reader.End()) return Status::Invalid;
        if (card_web_held(g_cards[index].id)) return Status::Held;
        // The same move to the trash as Delete in TCard, without its question: the browser page has asked already.
        if (!card_remove_note(std::wstring(g_cards[index].id))) return Status::Store;
        PostMessageW(g_main, WM_TIMER, kSyncTimer, 0);
        writer.Text(id); response = std::move(writer.bytes); return Status::Okay;
    }
    WebView view;
    if (!card_web_view(g_cards[index], view)) return Status::Fixed;
    if (marked && !view.formatted) return Status::Invalid;
    const Lines& current = marked ? view.rich.marked : view.rich.lines;
    if (op == Op::Open) {
        if (!reader.End()) return Status::Invalid;
        row.flags |= kFlagEditable;
        writer.Entry(row); writer.Text(Utf8(JoinLines(current, L"\n"))); writer.Text(view.formatted ? Utf8(JoinLines(view.rich.marked, L"\n")) : std::string());
        response = std::move(writer.bytes); return Status::Okay;
    }
    std::string firstBytes, titleBytes, baseBytes, textBytes; std::wstring first, title, base, text;
    if (!reader.Text(firstBytes, kTitleLimit) || !reader.Text(titleBytes, kTitleLimit) || !reader.Text(baseBytes, 2 * kEditLimit) || !reader.Text(textBytes, 2 * kEditLimit) || !reader.End() ||
        !card_web_text(firstBytes, first, true) || !card_web_text(titleBytes, title, true) || !card_web_text(baseBytes, base, false) || !card_web_text(textBytes, text, false)) return Status::Invalid;
    if (card_web_held(g_cards[index].id)) return Status::Held;
    // The browser's change (base -> text) replayed on the note as it is now.
    Lines merged;
    if (!MergeLines(SplitLines(base), SplitLines(text), current, merged)) return Status::Invalid;
    // A browser never empties a note that has text: a lost or cut-off form field must not erase anything.
    if (!marked && BlankLines(merged) && !BlankLines(current)) return Status::Blank;
    if (Utf8(JoinLines(merged, L"\n")).size() > (marked ? 2 : 1) * kEditLimit) return Status::Invalid;
    auto next = g_cards[index];
    first = card_web_title(first); title = card_web_title(title);
    if (!title.empty() && title != first) next.title = title; // An empty title field keeps the existing title.
    if (merged != current) {
        const auto composed = card_web_compose(g_cards[index], view, merged, next.source, marked);
        if (composed != Status::Okay) return composed;
        if (marked) {
            // The same two guards on what the marked lines turned into.
            next.richHtml = true; WebView after;
            if (!card_web_view(next, after)) return Status::Invalid;
            if (BlankLines(after.rich.lines) && !BlankLines(view.rich.lines)) return Status::Blank;
        }
    }
    if (merged != current || next.title != g_cards[index].title) {
        const auto keep = card_web_keep();
        std::vector<tcard::CardRecord> changed{ next };
        if (!card_save_records(changed)) return Status::Store;
        g_cards[index] = changed[0];
        card_web_refresh(keep, changed[0].id);
    }
    writer.Text(id); response = std::move(writer.bytes); return Status::Okay;
}
tcard_portal::Status card_web_tags(std::string_view request, std::string& response); // card_tag_ui.h
tcard_portal::Status card_web_retag(std::string_view request, std::string& response); // card_tag_ui.h
tcard_portal::Status card_web_answer(tcard_portal::Op op, std::string_view request, std::string& response)
{
    using namespace tcard_portal;
    if (g_storage_locked) return Status::Busy;
    Writer writer;
    if (op == Op::List) {
        if (!request.empty()) return Status::Invalid;
        std::vector<Summary> rows;
        for (const auto& card : g_cards) { Summary row; if (card_web_summary(card, row)) rows.push_back(std::move(row)); }
        writer.Number(rows.size());
        for (const auto& row : rows) writer.Entry(row);
        response = std::move(writer.bytes); return Status::Okay;
    }
    if (op == Op::Get) {
        Reader reader{ request }; std::string id;
        if (!reader.Text(id, kIdLimit) || !reader.End()) return Status::Invalid;
        for (const auto& card : g_cards) {
            Summary row;
            if (!card_web_summary(card, row) || row.id != id) continue;
            SYSTEMTIME now{}; GetLocalTime(&now);
            const auto text = Utf8(card.live ? (card.richHtml ? tcard::RenderRich(card.source, now) : tcard::Render(card.source, now)) : card.source);
            if (text.size() > kResponseLimit - 8192) return Status::Invalid;
            // The note's effective font, exactly as TCard resolves it for its own window.
            const auto font = tcard_resolve_font(card);
            const auto size = font.size >= 4 && font.size <= 96 ? static_cast<uint64_t>(font.size * 10 + 0.5) : 0;
            // Offered for editing only in the edit mode and only when the note fits the line editor.
            if (WebView view; g_web_edit && card_web_view(card, view)) row.flags |= kFlagEditable;
            writer.Entry(row); writer.Text(text); writer.Text(Utf8(font.family.substr(0, 64))); writer.Number(size);
            response = std::move(writer.bytes); return Status::Okay;
        }
        return Status::Missing;
    }
    if (op == Op::Tags) { try { return card_web_tags(request, response); } catch (...) { response.clear(); return Status::Error; } }
    if (op == Op::SetTags) {
        // The same two conditions as every other write: TCard's own setting, and nothing modal open in TCard.
        if (!g_web_edit) return Status::Denied;
        if (card_web_busy()) return Status::Modal;
        try { return card_web_retag(request, response); } catch (...) { response.clear(); return Status::Error; }
    }
    if (op == Op::Open || op == Op::Save || op == Op::Create || op == Op::Delete || op == Op::SaveMarked || op == Op::CreateMarked) {
        // Decided from TCard's own saved setting; the worker's idea of the mode is not trusted.
        if (!g_web_edit) return Status::Denied;
        if (card_web_busy()) return Status::Modal;
        try { return card_web_write(op, request, response); } catch (...) { response.clear(); return Status::Error; }
    }
    // Unknown codes are refused, not ignored.
    return Status::Denied;
}
void card_web_drain()
{
    for (;;) {
        std::shared_ptr<WebCall> call;
        { std::lock_guard lock(g_web_mutex); if (g_web_calls.empty()) return; call = std::move(g_web_calls.front()); g_web_calls.pop_front(); }
        try { call->status = card_web_answer(call->op, call->request, call->response); } catch (...) { call->status = tcard_portal::Status::Busy; call->response.clear(); }
        SetEvent(call->done);
    }
}
void card_web_stop()
{
    g_web_stopping = true; g_web_host.Stop(); g_web_stopping = false;
    std::lock_guard lock(g_web_mutex); g_web_calls.clear();
}
// Applies the saved settings: stops any worker, then starts one only when enabled with a password.
void card_web_apply()
{
    card_web_stop();
    const auto settings = card_web_read();
    g_web_edit = settings.edit;
    if (!settings.enabled || !card_web_available()) { g_web_state = L"web.off"; return; }
    if (!card_web_password()) { g_web_state = L"web.no_password"; return; }
    tcard_portal::Host::Settings host;
    host.executable = card_web_exe(); host.data = card_web_data(); host.port = settings.port; host.days = settings.days;
    host.viewOnly = !settings.edit; host.japanese = tcard_lang::g_code == L"ja"; host.local = settings.local;
    // TCard's own address lists decide who is exempt from, or shut out before, the browser-side filters.
    const auto sync = tcard_bridge::ReadSettings(preferences_path());
    host.allow = sync.whitelist; host.deny = sync.blacklist; host.hosts = settings.hosts; host.named = settings.named;
    const bool started = g_web_host.Start(host, [](tcard_portal::Op op, std::string_view request, std::string& response) {
        // Bridge thread: hand the request to the UI thread and wait a bounded time; the shared call outlives a timeout.
        auto call = std::make_shared<WebCall>();
        if (!call->done) return tcard_portal::Status::Busy;
        call->op = op; call->request.assign(request);
        { std::lock_guard lock(g_web_mutex); if (g_web_calls.size() >= 8) return tcard_portal::Status::Busy; g_web_calls.push_back(call); }
        if (!PostMessageW(g_main, kWebRequest, 0, 0)) return tcard_portal::Status::Busy;
        for (int i = 0; i < 50; ++i) {
            if (WaitForSingleObject(call->done, 100) == WAIT_OBJECT_0) { response = std::move(call->response); return call->status; }
            if (g_web_stopping) break;
        }
        return tcard_portal::Status::Busy;
    });
    g_web_state = started ? L"web.running" : L"web.failed";
}
std::wstring card_web_short()
{
    if (g_web_host.Started() && !g_web_host.Running()) {
        switch (g_web_host.ExitCode()) {
        case tcard_portal::kWorkerPortBusy: g_web_state = L"web.port_busy"; break;
        case tcard_portal::kWorkerNoPassword: g_web_state = L"web.no_password"; break;
        case tcard_portal::kWorkerIdentity: g_web_state = L"web.certificate_failed"; break;
        default: g_web_state = L"web.failed"; break;
        }
    }
    const wchar_t* fallback = L"Off";
    if (!wcscmp(g_web_state, L"web.running")) { if (g_web_edit) return tcard_text(L"web.running_edit", L"Running (editing allowed)"); fallback = L"Running (view only)"; }
    else if (!wcscmp(g_web_state, L"web.no_password")) fallback = L"Set a password";
    else if (!wcscmp(g_web_state, L"web.port_busy")) fallback = L"Port is in use";
    else if (!wcscmp(g_web_state, L"web.certificate_failed")) fallback = L"Certificate unavailable";
    else if (!wcscmp(g_web_state, L"web.failed")) fallback = L"Could not start";
    return tcard_text(g_web_state, fallback);
}
std::wstring card_web_fingerprint()
{
    tcard_asset::File file(CreateFileW((card_web_data() + L"\\certificate.der").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.value, &size) || size.QuadPart <= 0 || size.QuadPart > 65536) return {};
    std::vector<BYTE> bytes(static_cast<size_t>(size.QuadPart)); DWORD count = 0;
    if (!ReadFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) || count != bytes.size()) return {};
    const auto hex = tcard_asset::hash(bytes);
    std::wstring text;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) { if (i) text += L':'; text += static_cast<wchar_t>(towupper(hex[i])); text += static_cast<wchar_t>(towupper(hex[i + 1])); }
    return text;
}
// Host-name fragments as stored: lower-case ASCII, ';' separated.
std::wstring card_web_hosts(const std::wstring& text)
{
    std::wstring out, item;
    const auto flush = [&] { if (item.size() >= 2 && out.size() + item.size() < 2000) { if (!out.empty()) out += L';'; out += item; } item.clear(); };
    for (const wchar_t c : text) {
        if ((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || c == L'.' || c == L'-' || c == L'_') item += c;
        else if (c >= L'A' && c <= L'Z') item += static_cast<wchar_t>(c - L'A' + L'a');
        else flush();
    }
    flush();
    return out;
}
// The worker writes its journal in its own AppContainer folder, named after this installation's data path.
std::wstring card_web_journal(const wchar_t* name)
{
    std::wstring folded = card_web_data();
    CharLowerBuffW(folded.data(), static_cast<DWORD>(folded.size()));
    const auto bytes = tcard_portal::Utf8(folded);
    const auto hex = tcard_asset::hash(std::vector<BYTE>(bytes.begin(), bytes.end()));
    wchar_t local[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, ARRAYSIZE(local));
    if (!length || length >= ARRAYSIZE(local) || hex.size() < 16) return {};
    return std::wstring(local) + L"\\Packages\\TCard.Web." + std::wstring(hex.begin(), hex.begin() + 16) + L"\\AC\\" + name + L".log";
}
// The password travels only through an anonymous pipe to the worker's stdin; TCard keeps no copy.
bool card_web_store(const std::wstring& password)
{
    std::string bytes = tcard_portal::Utf8(password);
    struct Clear { std::string& value; ~Clear() { SecureZeroMemory(value.data(), value.size()); } } clear{ bytes };
    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 4096) || !SetHandleInformation(write, HANDLE_FLAG_INHERIT, 0)) { if (read) CloseHandle(read); if (write) CloseHandle(write); return false; }
    tcard_asset::File input(read), output(write);
    SIZE_T size = 0; InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> storage(size); auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return false;
    HANDLE handles[] = { read };
    STARTUPINFOEXW start{}; start.StartupInfo.cb = sizeof(start); start.StartupInfo.dwFlags = STARTF_USESTDHANDLES; start.StartupInfo.hStdInput = read; start.lpAttributeList = list;
    PROCESS_INFORMATION created{};
    std::wstring command = L"\"" + card_web_exe() + L"\" --set-password --data \"" + card_web_data() + L"\"";
    const bool launched = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) &&
        CreateProcessW(card_web_exe().c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr, &start.StartupInfo, &created);
    DeleteProcThreadAttributeList(list);
    if (!launched) return false;
    tcard_asset::File process(created.hProcess); CloseHandle(created.hThread);
    DWORD count = 0, code = 1;
    const bool sent = WriteFile(write, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) && count == bytes.size();
    CloseHandle(output.value); output.value = INVALID_HANDLE_VALUE; // End of input lets the worker finish.
    if (WaitForSingleObject(process.value, 30000) != WAIT_OBJECT_0) { TerminateProcess(process.value, 1); return false; }
    return sent && GetExitCodeProcess(process.value, &code) && code == 0;
}
INT_PTR CALLBACK card_web_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_CTLCOLORSTATIC) {
        const INT_PTR brush = tcard_ui::paint_settings(hwnd, message, wp, lp); const int id = GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        if (id == 1911 || id == 1912 || id == 1913) SetTextColor(reinterpret_cast<HDC>(wp), kSettingsNote);
        else if (id == 1909) SetTextColor(reinterpret_cast<HDC>(wp), kSettingsError);
        return brush;
    }
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wp, lp)) return painted;
    if (message == WM_INITDIALOG) {
        SetWindowTextW(hwnd, tcard_text(L"web.settings", L"Browser access"));
        const auto font = SendMessageW(hwnd, WM_GETFONT, 0, 0);
        auto control = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id, int x, int y, int width, int height) {
            RECT rect{ x, y, x + width, y + height }; MapDialogRect(hwnd, &rect);
            HWND child = CreateWindowExW(wcscmp(cls, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style,
                rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            SendMessageW(child, WM_SETFONT, font, TRUE); return child;
        };
        const auto settings = card_web_read();
        // Label column x 8, control column x 92 to 262, 16 DLU row pitch as in Global settings.
        control(L"BUTTON", tcard_text(L"web.enable", L"Allow viewing notes from a browser (HTTPS, password required)"), WS_TABSTOP | BS_AUTOCHECKBOX, 1900, 8, 8, 254, 12);
        CheckDlgButton(hwnd, 1900, settings.enabled ? BST_CHECKED : BST_UNCHECKED);
        control(L"STATIC", tcard_text(L"web.port", L"Port"), SS_CENTERIMAGE, 1920, 8, 24, 80, 14);
        control(L"EDIT", std::to_wstring(settings.port).c_str(), WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, 1901, 92, 25, 36, 12);
        control(L"STATIC", settings.edit ? tcard_text(L"web.mode_edit", L"Notes can be created and edited") : tcard_text(L"web.mode_view", L"View only; notes cannot be changed from the browser"), SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX, 1911, 134, 24, 128, 14);
        control(L"STATIC", tcard_text(L"web.days", L"Stay signed in"), SS_CENTERIMAGE, 1921, 8, 40, 80, 14);
        control(L"EDIT", std::to_wstring(settings.days).c_str(), WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, 1903, 92, 41, 36, 12);
        control(L"STATIC", tcard_text(L"web.days_unit", L"days (1 to 365)"), SS_CENTERIMAGE | SS_NOPREFIX, 1912, 134, 40, 128, 14);
        control(L"STATIC", tcard_text(L"web.password", L"Password"), SS_CENTERIMAGE, 1922, 8, 56, 80, 14);
        control(L"STATIC", tcard_text(card_web_password() ? L"web.password_set" : L"web.password_unset", card_web_password() ? L"Set. Leave the fields empty to keep it." : L"Not set. Enter at least 8 characters."),
            SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX, 1913, 92, 56, 170, 14);
        control(L"STATIC", tcard_text(L"web.password_new", L"New password"), SS_CENTERIMAGE, 1923, 8, 72, 80, 14);
        control(L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 1905, 92, 73, 170, 12);
        control(L"STATIC", tcard_text(L"web.password_again", L"Confirm"), SS_CENTERIMAGE, 1924, 8, 88, 80, 14);
        control(L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 1906, 92, 89, 170, 12);
        SendDlgItemMessageW(hwnd, 1905, EM_SETLIMITTEXT, 128, 0); SendDlgItemMessageW(hwnd, 1906, EM_SETLIMITTEXT, 128, 0);
        SendDlgItemMessageW(hwnd, 1901, EM_SETLIMITTEXT, 5, 0); SendDlgItemMessageW(hwnd, 1903, EM_SETLIMITTEXT, 3, 0);
        control(L"STATIC", tcard_text(L"web.certificate", L"Certificate (SHA-256)"), SS_NOPREFIX, 1925, 8, 106, 80, 12);
        control(L"EDIT", card_web_fingerprint().c_str(), ES_READONLY | ES_MULTILINE, 1907, 92, 105, 170, 28);
        control(L"BUTTON", tcard_text(L"web.certificate_new", L"Recreate"), WS_TABSTOP | BS_PUSHBUTTON, 1908, 8, 119, 62, 14);
        // Reverse-DNS fragments refused in addition to the built-in list, one per line.
        control(L"STATIC", tcard_text(L"web.deny_hosts", L"Refused host names"), SS_NOPREFIX, 1926, 8, 140, 80, 12);
        {
            std::wstring lines = settings.hosts;
            for (size_t at = 0; (at = lines.find(L';', at)) != std::wstring::npos; at += 2) lines.replace(at, 1, L"\r\n");
            control(L"EDIT", lines.c_str(), WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | ES_LOWERCASE, 1930, 92, 139, 170, 34);
            SendDlgItemMessageW(hwnd, 1930, EM_SETLIMITTEXT, 2000, 0);
        }
        control(L"BUTTON", tcard_text(L"web.journal", L"Visitors"), WS_TABSTOP | BS_PUSHBUTTON, 1932, 8, 157, 40, 14);
        control(L"BUTTON", tcard_text(L"web.journal_signed", L"Signed in"), WS_TABSTOP | BS_PUSHBUTTON, 1933, 50, 157, 40, 14);
        control(L"BUTTON", tcard_text(L"web.unlock", L"Clear locks"), WS_TABSTOP | BS_PUSHBUTTON, 1935, 8, 176, 62, 14);
        control(L"BUTTON", tcard_text(L"web.require_host", L"Refuse public addresses without a reverse-DNS name"), WS_TABSTOP | BS_AUTOCHECKBOX, 1934, 8, 196, 254, 12);
        CheckDlgButton(hwnd, 1934, settings.named ? BST_CHECKED : BST_UNCHECKED);
        // Off by default. On, anyone who knows the password can create notes and change plain-text notes.
        control(L"BUTTON", tcard_text(L"web.allow_edit", L"Allow creating and editing notes (anyone with the password can change them)"), WS_TABSTOP | BS_AUTOCHECKBOX, 1936, 8, 212, 254, 12);
        CheckDlgButton(hwnd, 1936, settings.edit ? BST_CHECKED : BST_UNCHECKED);
        control(L"STATIC", L"", SS_NOPREFIX, 1909, 8, 230, 140, 16);
        control(L"BUTTON", tcard_text(L"button.save", L"Save"), WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 154, 230, 52, 16);
        control(L"BUTTON", tcard_text(L"button.cancel", L"Cancel"), WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, 210, 230, 52, 16);
        tcard_ui::prepare_settings(hwnd);
        return TRUE;
    }
    if (message == WM_DESTROY) { SetDlgItemTextW(hwnd, 1905, L""); SetDlgItemTextW(hwnd, 1906, L""); return FALSE; }
    if (message == WM_COMMAND) {
        const int id = LOWORD(wp);
        if (id == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        if (id == 1936) {
            SetDlgItemTextW(hwnd, 1911, IsDlgButtonChecked(hwnd, 1936) == BST_CHECKED ? tcard_text(L"web.mode_edit", L"Notes can be created and edited") : tcard_text(L"web.mode_view", L"View only; notes cannot be changed from the browser"));
            return TRUE;
        }
        if (id == 1932 || id == 1933) {
            const auto journal = card_web_journal(id == 1932 ? L"access" : L"signed");
            if (journal.empty() || !card_web_file(journal)) { SetDlgItemTextW(hwnd, 1909, tcard_text(L"web.journal_empty", L"Nothing has been recorded yet.")); return TRUE; }
            ShellExecuteW(hwnd, L"open", L"notepad.exe", (L"\"" + journal + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            return TRUE;
        }
        if (id == 1935) {
            // Locks and traps live in the worker's own file; removing it while the worker is stopped clears them all.
            const auto locks = card_web_journal(L"locks");
            card_web_stop();
            const bool cleared = locks.empty() || !card_web_file(locks) || DeleteFileW(locks.c_str());
            card_web_apply();
            SetDlgItemTextW(hwnd, 1909, cleared ? tcard_text(L"web.unlock_done", L"Locks were cleared.") : tcard_text(L"settings.save_failed", L"Could not save settings."));
            return TRUE;
        }
        if (id == 1908) {
            if (MessageBoxW(hwnd, tcard_text(L"web.certificate_confirm", L"Create a new certificate? Browsers will show the warning again and must accept the new one."), L"TCard", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return TRUE;
            card_web_stop();
            const auto data = card_web_data();
            DeleteFileW((data + L"\\certificate.der").c_str()); DeleteFileW((data + L"\\key.bin").c_str());
            card_web_apply();
            // The worker creates the certificate while starting; show it once it exists.
            std::wstring fingerprint;
            for (int i = 0; i < 30 && fingerprint.empty() && g_web_host.Running(); ++i) { Sleep(100); fingerprint = card_web_fingerprint(); }
            SetDlgItemTextW(hwnd, 1907, fingerprint.c_str());
            return TRUE;
        }
        if (id == IDOK) {
            auto fail = [&](const wchar_t* key, const wchar_t* fallback, int focus) { SetDlgItemTextW(hwnd, 1909, tcard_text(key, fallback)); MessageBeep(MB_ICONWARNING); SetFocus(GetDlgItem(hwnd, focus)); return static_cast<INT_PTR>(TRUE); };
            WebSettings settings; settings.enabled = IsDlgButtonChecked(hwnd, 1900) == BST_CHECKED;
            BOOL okay = FALSE;
            settings.port = GetDlgItemInt(hwnd, 1901, &okay, FALSE);
            if (!okay || settings.port < 1 || settings.port > 65535) return fail(L"web.port_invalid", L"Enter a port from 1 to 65535.", 1901);
            settings.days = GetDlgItemInt(hwnd, 1903, &okay, FALSE);
            if (!okay || settings.days < 1 || settings.days > 365) return fail(L"web.days_invalid", L"Enter 1 to 365 days.", 1903);
            auto password = window_text(GetDlgItem(hwnd, 1905)), again = window_text(GetDlgItem(hwnd, 1906));
            struct Clear { std::wstring& value; ~Clear() { SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t)); } } clearPassword{ password }, clearAgain{ again };
            if (!password.empty() || !again.empty()) {
                if (password != again) return fail(L"web.password_mismatch", L"The passwords do not match.", 1906);
                if (password.size() < kWebPasswordMinimum) return fail(L"web.password_short", L"Use at least 8 characters.", 1905);
                if (!card_web_store(password)) return fail(L"web.password_failed", L"Could not save the password.", 1905);
            }
            if (settings.enabled && !card_web_password()) return fail(L"web.password_short", L"Use at least 8 characters.", 1905);
            settings.hosts = card_web_hosts(window_text(GetDlgItem(hwnd, 1930)));
            settings.named = IsDlgButtonChecked(hwnd, 1934) == BST_CHECKED;
            settings.edit = IsDlgButtonChecked(hwnd, 1936) == BST_CHECKED;
            if (!card_web_write(settings)) return fail(L"settings.save_failed", L"Could not save settings.", 1901);
            card_web_apply();
            EndDialog(hwnd, IDOK); return TRUE;
        }
    }
    return FALSE;
}
void card_show_web(HWND owner)
{
    if (!card_web_available()) return;
    DLGTEMPLATE dialog{}; dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER; dialog.cx = 270; dialog.cy = 252;
    std::vector<WORD> data(sizeof(dialog) / sizeof(WORD)); memcpy(data.data(), &dialog, sizeof(dialog)); data.insert(data.end(), { 0, 0, 0, 9 });
    const wchar_t face[] = L"Segoe UI"; data.insert(data.end(), face, face + ARRAYSIZE(face));
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE*>(data.data()), owner, card_web_proc, 0);
}
