#pragma once
// Optional master password (included in the host translation unit). Off by default; while off nothing here runs.
// The password opens a random master key kept in tcard\master.bin; that key wraps the stored key controls.
// A forgotten password is answered by removing the record and unlocking with the recovery words, as after a lost key control.

inline constexpr size_t kMasterMinimum = 8;
inline constexpr uint32_t kMasterIterations = 600000;
inline constexpr char kMasterPurpose[] = "TCard.Master.Record.v1";

bool card_master_read(const std::wstring& path, std::string& bytes, DWORD limit)
{
    bytes.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{}; DWORD got = 0;
    bool okay = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= limit;
    if (okay) { bytes.resize(static_cast<size_t>(size.QuadPart)); okay = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) && got == bytes.size(); }
    CloseHandle(file);
    return okay;
}
// Written beside the target and moved into place, so a reader sees the old or the new bytes and never a part.
bool card_master_write(const std::wstring& path, std::string_view bytes)
{
    const auto temporary = path + L".new";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const bool written = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &put, nullptr) && put == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!written || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(temporary.c_str()); return false; }
    return true;
}
std::wstring card_master_path() { return module_dir() + L"\\tcard\\master.bin"; }
bool card_master_enabled() { return card_web_file(card_master_path()); }
std::wstring card_master_short() { return card_master_enabled() ? tcard_text(L"master.on", L"On") : tcard_text(L"master.off", L"Off"); }

// magic(4) | iterations(4, LE) | salt(16) | master key wrapped by PBKDF2-HMAC-SHA256(password)
bool card_master_open(const std::wstring& password, std::array<uint8_t, 32>& key)
{
    std::string record;
    if (!card_master_read(card_master_path(), record, 4096) || record.size() < 24 + 32 || memcmp(record.data(), "TCMR", 4) != 0) return false;
    uint32_t iterations = 0;
    for (int i = 0; i < 4; ++i) iterations |= static_cast<uint32_t>(static_cast<unsigned char>(record[4 + i])) << (8 * i);
    if (iterations < 100000 || iterations > 5000000) return false;
    std::string bytes = tcard_portal::Utf8(password);
    unsigned char wrapping[32]{};
    std::vector<BYTE> plain;
    const bool okay = !bytes.empty() && tcard_crypto::Stretch(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), reinterpret_cast<const uint8_t*>(record.data()) + 8, iterations, wrapping) &&
        tcard_master::Wrap(wrapping, true, reinterpret_cast<const BYTE*>(record.data()) + 24, record.size() - 24,
            reinterpret_cast<const BYTE*>(kMasterPurpose), sizeof(kMasterPurpose) - 1, plain) && plain.size() == 32;
    if (okay) memcpy(key.data(), plain.data(), 32);
    SecureZeroMemory(wrapping, sizeof(wrapping)); SecureZeroMemory(bytes.data(), bytes.size());
    if (!plain.empty()) SecureZeroMemory(plain.data(), plain.size());
    return okay;
}
bool card_master_save(const std::wstring& password, const uint8_t* key)
{
    std::string bytes = tcard_portal::Utf8(password);
    unsigned char salt[16]{}, wrapping[32]{};
    std::vector<BYTE> wrapped;
    const bool made = !bytes.empty() && tcard_crypto::Fill(salt, sizeof(salt)) && tcard_crypto::Stretch(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), salt, kMasterIterations, wrapping) &&
        tcard_master::Wrap(wrapping, false, key, 32, reinterpret_cast<const BYTE*>(kMasterPurpose), sizeof(kMasterPurpose) - 1, wrapped);
    SecureZeroMemory(wrapping, sizeof(wrapping)); SecureZeroMemory(bytes.data(), bytes.size());
    if (!made) return false;
    std::string record("TCMR", 4);
    for (int i = 0; i < 4; ++i) record.push_back(static_cast<char>((kMasterIterations >> (8 * i)) & 0xff));
    record.append(reinterpret_cast<const char*>(salt), sizeof(salt));
    record.append(reinterpret_cast<const char*>(wrapped.data()), wrapped.size());
    CreateDirectoryW((module_dir() + L"\\tcard").c_str(), nullptr);
    if (!card_master_write(card_master_path(), record)) return false;
    // The record is only trusted once it opens again to the same key.
    std::array<uint8_t, 32> check{};
    const bool same = card_master_open(password, check) && memcmp(check.data(), key, 32) == 0;
    SecureZeroMemory(check.data(), check.size());
    return same;
}

// Brings one stored value to the wanted form (wrapped by the master key, or the form used without one) and verifies it.
// stale: a value in the earlier form that this installation can no longer open (left from before a reinstall); it is not touched.
bool card_master_blob(std::vector<BYTE>& blob, const BYTE* purpose, DWORD purposeSize, bool wrap, bool& changed, bool& stale)
{
    changed = false; stale = false;
    if (blob.empty()) return false;
    if (tcard_master::Wrapped(blob.data(), blob.size()) == wrap) return true;
    DATA_BLOB in{ static_cast<DWORD>(blob.size()), blob.data() }, bound{ purposeSize, const_cast<BYTE*>(purpose) }, plain{};
    if (!tcard_master::UnprotectData(&in, nullptr, &bound, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain)) { stale = wrap; return false; }
    struct Free { DATA_BLOB& value; ~Free() { if (value.pbData) { SecureZeroMemory(value.pbData, value.cbData); LocalFree(value.pbData); } } } freePlain{ plain };
    std::vector<BYTE> next;
    if (wrap) {
        if (!tcard_master::Wrap(tcard_master::state().key.data(), false, plain.pbData, plain.cbData, purpose, purposeSize, next)) return false;
    } else {
        // Turning the option off returns the value to the form every installation without a master password keeps.
        DATA_BLOB sealed{};
        if (!CryptProtectData(&plain, L"TCard", &bound, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &sealed)) return false;
        next.assign(sealed.pbData, sealed.pbData + sealed.cbData); LocalFree(sealed.pbData);
    }
    DATA_BLOB check{ static_cast<DWORD>(next.size()), next.data() }, again{};
    if (!tcard_master::UnprotectData(&check, nullptr, &bound, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &again)) return false;
    Free freeAgain{ again };
    if (again.cbData != plain.cbData || memcmp(again.pbData, plain.pbData, plain.cbData) != 0) return false;
    blob = std::move(next); changed = true;
    return true;
}
struct MasterPass { unsigned changed = 0, failed = 0, stale = 0; };
// Key controls live in a handful of small files under tcard\: each storage root's key, each synchronization
// space's transport key, and a seed per key generation while one is being prepared.
void card_master_walk(const std::wstring& directory, bool wrap, MasterPass& pass, int depth = 0)
{
    if (depth > 6) return;
    WIN32_FIND_DATAW item{};
    HANDLE find = FindFirstFileW((directory + L"\\*").c_str(), &item);
    if (find == INVALID_HANDLE_VALUE) return;
    const auto leaf = [](const std::wstring& path) { const auto slash = path.find_last_of(L'\\'); return slash == std::wstring::npos ? path : path.substr(slash + 1); };
    do {
        const std::wstring name = item.cFileName;
        if (name == L"." || name == L".." || (item.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const auto path = directory + L"\\" + name;
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { card_master_walk(path, wrap, pass, depth + 1); continue; }
        bool changed = false, okay = true, stale = false;
        try {
            if (name == L".tcard-vault.key") {
                std::string raw;
                const wchar_t domain[] = L"TCard.NativeStorage.v1";
                okay = card_master_read(path, raw, 65536);
                std::vector<BYTE> blob(raw.begin(), raw.end());
                okay = okay && card_master_blob(blob, reinterpret_cast<const BYTE*>(domain), sizeof(domain), wrap, changed, stale);
                if (okay && changed) okay = card_master_write(path, std::string_view(reinterpret_cast<const char*>(blob.data()), blob.size()));
            } else if (name == L"credentials.json" && leaf(directory) == L"_sync") {
                std::vector<BYTE> bytes;
                okay = tcard_asset::read(directory, name, bytes);
                if (!okay) stale = wrap; // Unreadable with the current storage key: not in use by this installation.
                if (okay) {
                    auto object = winrt::Windows::Data::Json::JsonObject::Parse(tcard_asset::decode(bytes));
                    const std::wstring space(object.GetNamedString(L"Space")), hex(object.GetNamedString(L"ProtectedKey"));
                    std::vector<BYTE> blob;
                    okay = !hex.empty() && hex.size() % 2 == 0 && hex.size() <= 65536;
                    for (size_t i = 0; okay && i < hex.size(); i += 2) {
                        const auto digit = [](wchar_t c) { return c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1; };
                        const int high = digit(hex[i]), low = digit(hex[i + 1]);
                        if (high < 0 || low < 0) okay = false; else blob.push_back(static_cast<BYTE>((high << 4) | low));
                    }
                    okay = okay && card_master_blob(blob, reinterpret_cast<const BYTE*>(space.data()), static_cast<DWORD>(space.size() * sizeof(wchar_t)), wrap, changed, stale);
                    if (okay && changed) {
                        std::wstring text;
                        for (const auto byte : blob) { text += L"0123456789abcdef"[byte >> 4]; text += L"0123456789abcdef"[byte & 15]; }
                        object.Insert(L"ProtectedKey", winrt::Windows::Data::Json::JsonValue::CreateStringValue(text));
                        const auto next = tcard_asset::encode(std::wstring(object.Stringify()));
                        std::vector<BYTE> verified;
                        okay = tcard_asset::publish(directory, name, next, false) && tcard_asset::read(directory, name, verified) && verified == next;
                    }
                }
            } else if (name == L"seed.bin" && leaf(directory.substr(0, directory.find_last_of(L'\\'))) == L"generations") {
                std::vector<BYTE> blob, verified;
                const auto purpose = tcard_asset::encode(L"TCard.CipherSeed.v2:" + leaf(directory));
                okay = tcard_asset::read(directory, name, blob, 65536) && card_master_blob(blob, purpose.data(), static_cast<DWORD>(purpose.size()), wrap, changed, stale);
                if (okay && changed) okay = tcard_asset::publish(directory, name, blob, false) && tcard_asset::read(directory, name, verified, 65536) && verified == blob;
            } else continue;
        } catch (...) { okay = false; }
        if (stale) ++pass.stale; else if (!okay) ++pass.failed; else if (changed) ++pass.changed;
    } while (FindNextFileW(find, &item));
    FindClose(find);
}
// Workers hold the key from their start, so they are stopped while stored values change form and started again after.
MasterPass card_master_apply(HWND owner, bool wrap)
{
    MasterPass pass;
    g_sync_client.Stop(); card_web_stop();
    card_master_walk(module_dir() + L"\\tcard", wrap, pass);
    const auto settings = tcard_bridge::ReadSettings(preferences_path());
    if (settings.enabled && !g_storage_locked) card_sync_start(owner, settings);
    card_web_apply();
    return pass;
}

HWND card_master_control(HWND hwnd, const wchar_t* cls, const wchar_t* text, DWORD style, int id, int x, int y, int width, int height)
{
    RECT rect{ x, y, x + width, y + height }; MapDialogRect(hwnd, &rect);
    HWND child = CreateWindowExW(wcscmp(cls, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style,
        rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(child, WM_SETFONT, SendMessageW(hwnd, WM_GETFONT, 0, 0), TRUE);
    return child;
}
INT_PTR card_master_dialog(HWND owner, short height, DLGPROC proc)
{
    DLGTEMPLATE dialog{}; dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER; dialog.cx = 230; dialog.cy = height;
    std::vector<WORD> data(sizeof(dialog) / sizeof(WORD)); memcpy(data.data(), &dialog, sizeof(dialog)); data.insert(data.end(), { 0, 0, 0, 9 });
    const wchar_t face[] = L"Segoe UI"; data.insert(data.end(), face, face + ARRAYSIZE(face));
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE*>(data.data()), owner, proc, 0);
}
struct MasterWipe { std::wstring& value; ~MasterWipe() { SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t)); } };

// Startup prompt. IDOK: unlocked. IDCANCEL: leave TCard. IDRETRY: forgotten, continue with the recovery words.
INT_PTR CALLBACK card_master_prompt(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wp, lp)) return painted;
    if (message == WM_INITDIALOG) {
        SetWindowTextW(hwnd, L"TCard");
        card_master_control(hwnd, L"STATIC", tcard_text(L"master.enter", L"Enter the master password."), SS_NOPREFIX, 1950, 8, 8, 214, 10);
        card_master_control(hwnd, L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 1951, 8, 22, 214, 12);
        card_master_control(hwnd, L"STATIC", L"", SS_NOPREFIX, 1952, 8, 38, 214, 10);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"master.forgot", L"Forgot\u2026"), WS_TABSTOP | BS_PUSHBUTTON, 1953, 8, 52, 70, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.ok", L"OK"), WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 114, 52, 52, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"master.quit", L"Quit"), WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, 170, 52, 52, 14);
        SendDlgItemMessageW(hwnd, 1951, EM_SETLIMITTEXT, 128, 0);
        tcard_ui::prepare_settings(hwnd);
        SetForegroundWindow(hwnd); SetFocus(GetDlgItem(hwnd, 1951));
        return FALSE;
    }
    if (message == WM_DESTROY) { SetDlgItemTextW(hwnd, 1951, L""); return FALSE; }
    if (message == WM_COMMAND) {
        const int id = LOWORD(wp);
        if (id == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        if (id == 1953) {
            if (MessageBoxW(hwnd, tcard_text(L"master.forgot_confirm", L"Remove the master password and unlock with the 21 recovery words instead? You will be asked for the words next."),
                L"TCard", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) EndDialog(hwnd, IDRETRY);
            return TRUE;
        }
        if (id == IDOK) {
            auto password = window_text(GetDlgItem(hwnd, 1951)); MasterWipe wipe{ password };
            std::array<uint8_t, 32> key{};
            HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
            const bool okay = card_master_open(password, key);
            SetCursor(previous);
            if (!okay) {
                SetDlgItemTextW(hwnd, 1952, tcard_text(L"master.wrong", L"The password is incorrect.")); MessageBeep(MB_ICONWARNING);
                SendDlgItemMessageW(hwnd, 1951, EM_SETSEL, 0, -1); SetFocus(GetDlgItem(hwnd, 1951));
                return TRUE;
            }
            tcard_master::Set(key.data()); SecureZeroMemory(key.data(), key.size());
            EndDialog(hwnd, IDOK); return TRUE;
        }
    }
    return FALSE;
}
// Called once at startup before any key material is touched. False means TCard must not continue.
bool card_master_unlock(HWND owner)
{
    if (!card_master_enabled()) return true;
    const INT_PTR result = card_master_dialog(owner, 72, card_master_prompt);
    if (result == IDOK) {
        // Finish a change of form that an earlier run could not complete; nothing is running yet that holds these files.
        MasterPass pass; card_master_walk(module_dir() + L"\\tcard", true, pass);
        return true;
    }
    if (result != IDRETRY) return false;
    // Forgotten: the record is set aside, the wrapped key controls stay closed, and the recovery words rebuild them.
    const auto path = card_master_path();
    return MoveFileExW(path.c_str(), (path + L".forgotten").c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

// Settings: set, change or remove the master password.
INT_PTR CALLBACK card_master_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wp, lp)) return painted;
    const bool enabled = card_master_enabled();
    if (message == WM_INITDIALOG) {
        SetWindowTextW(hwnd, tcard_text(L"settings.master", L"Master password"));
        card_master_control(hwnd, L"STATIC", tcard_text(enabled ? L"master.note_on" : L"master.note_off",
            enabled ? L"On. TCard asks for it at startup." : L"Off. When set, TCard asks for it at startup and the keys open only with it."), SS_NOPREFIX, 1960, 8, 8, 214, 18);
        card_master_control(hwnd, L"STATIC", tcard_text(L"master.current", L"Current"), SS_CENTERIMAGE, 1961, 8, 30, 70, 14);
        EnableWindow(card_master_control(hwnd, L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 1962, 82, 31, 140, 12), enabled);
        card_master_control(hwnd, L"STATIC", tcard_text(L"web.password_new", L"New password"), SS_CENTERIMAGE, 1963, 8, 46, 70, 14);
        card_master_control(hwnd, L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 1964, 82, 47, 140, 12);
        card_master_control(hwnd, L"STATIC", tcard_text(L"web.password_again", L"Confirm"), SS_CENTERIMAGE, 1965, 8, 62, 70, 14);
        card_master_control(hwnd, L"EDIT", L"", WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 1966, 82, 63, 140, 12);
        for (const int id : { 1962, 1964, 1966 }) SendDlgItemMessageW(hwnd, id, EM_SETLIMITTEXT, 128, 0);
        card_master_control(hwnd, L"STATIC", L"", SS_NOPREFIX, 1967, 8, 80, 214, 18);
        EnableWindow(card_master_control(hwnd, L"BUTTON", tcard_text(L"master.remove", L"Remove"), WS_TABSTOP | BS_PUSHBUTTON, 1968, 8, 102, 60, 16), enabled);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.save", L"Save"), WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 114, 102, 52, 16);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.cancel", L"Cancel"), WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL, 170, 102, 52, 16);
        tcard_ui::prepare_settings(hwnd);
        return TRUE;
    }
    if (message == WM_DESTROY) { for (const int id : { 1962, 1964, 1966 }) SetDlgItemTextW(hwnd, id, L""); return FALSE; }
    if (message == WM_COMMAND) {
        const int id = LOWORD(wp);
        if (id == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        if (id != IDOK && id != 1968) return FALSE;
        auto fail = [&](const wchar_t* key, const wchar_t* fallback, int focus) {
            SetDlgItemTextW(hwnd, 1967, tcard_text(key, fallback)); MessageBeep(MB_ICONWARNING); SetFocus(GetDlgItem(hwnd, focus)); return static_cast<INT_PTR>(TRUE); };
        auto current = window_text(GetDlgItem(hwnd, 1962)), password = window_text(GetDlgItem(hwnd, 1964)), again = window_text(GetDlgItem(hwnd, 1966));
        MasterWipe wipeCurrent{ current }, wipePassword{ password }, wipeAgain{ again };
        std::array<uint8_t, 32> key{};
        struct KeyWipe { std::array<uint8_t, 32>& value; ~KeyWipe() { SecureZeroMemory(value.data(), value.size()); } } wipeKey{ key };
        HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        struct Cursor { HCURSOR value; ~Cursor() { SetCursor(value); } } cursor{ previous };
        if (enabled && (!tcard_master::Active() || !card_master_open(current, key) || memcmp(key.data(), tcard_master::state().key.data(), 32) != 0))
            return fail(L"master.wrong", L"The password is incorrect.", 1962);
        if (id == 1968) {
            if (MessageBoxW(hwnd, tcard_text(L"master.remove_confirm", L"Remove the master password? TCard will start without asking."), L"TCard", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return TRUE;
            const auto pass = card_master_apply(hwnd, false);
            if (pass.failed) return fail(L"master.failed", L"Some keys could not be changed. Nothing was removed; try again.", 1962);
            if (!DeleteFileW(card_master_path().c_str())) return fail(L"settings.save_failed", L"Could not save settings.", 1962);
            tcard_master::Clear();
            EndDialog(hwnd, IDOK); return TRUE;
        }
        if (password != again) return fail(L"web.password_mismatch", L"The passwords do not match.", 1966);
        if (password.size() < kMasterMinimum) return fail(L"web.password_short", L"Use at least 8 characters.", 1964);
        if (enabled) {
            // Only the record changes; the master key and everything it wraps stay as they are.
            if (!card_master_save(password, key.data())) return fail(L"settings.save_failed", L"Could not save settings.", 1964);
            EndDialog(hwnd, IDOK); return TRUE;
        }
        if (g_storage_locked || !tcard_storage::Required(g_file_path)) return fail(L"master.needs_encryption", L"Available once the notes are encrypted (synchronization has been set up).", 1964);
        if (MessageBoxW(hwnd, tcard_text(L"master.set_confirm", L"If you forget this password, the notes can only be opened again with the 21 recovery words. Do you have the words written down?"),
            L"TCard", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return TRUE;
        if (!tcard_crypto::Fill(key.data(), key.size()) || !card_master_save(password, key.data())) { DeleteFileW(card_master_path().c_str()); return fail(L"settings.save_failed", L"Could not save settings.", 1964); }
        tcard_master::Set(key.data());
        const auto pass = card_master_apply(hwnd, true);
        if (pass.failed) { SetDlgItemTextW(hwnd, 1967, tcard_text(L"master.partial", L"Set. Some keys will be changed at the next start.")); EnableWindow(GetDlgItem(hwnd, IDOK), FALSE); return TRUE; }
        EndDialog(hwnd, IDOK); return TRUE;
    }
    return FALSE;
}
void card_show_master(HWND owner) { card_master_dialog(owner, 124, card_master_proc); }
