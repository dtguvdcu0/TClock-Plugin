#pragma once
#include "../core/card_tags.h"
#include "../core/card_tag_wire.h"
#include <set>

// Tags in the list window. The store is kept beside the notes (see card_tags.h); this file only offers it:
// a "Tags" entry in the note's context menu, one dialog to choose or type tags, and a filter for the list.
// The menu never lists every tag: at most ten, the note's own first, the rest through the dialog.
constexpr int kTagStrip = 1047, kStripRestored = 0x7f01; // The row of active filter tags; the code tells the window a stored filter was read.
constexpr int kTagFilter = 1046, kTagFirst = 1150, kTagLast = 1159, kTagPick = 1160, kTagNew = 1161;
constexpr int kPickSearch = 2001, kPickList = 2002, kPickNew = 2003, kPickAny = 2004, kPickClear = 2005, kPickOrganize = 2006;
constexpr int kTagOrganize = 1162, kAskEdit = 2201;
constexpr int kOrgTags = 2101, kOrgNew = 2102, kOrgRename = 2103, kOrgDelete = 2104, kOrgSearch = 2105, kOrgNotes = 2106, kOrgAll = 2107, kOrgNone = 2108, kOrgMerge = 2109, kChooseList = 2301;
tcard_tags::Store g_tags;
bool g_tags_ready = false; // False while the store could not be read: nothing is offered and nothing is written.
std::vector<std::wstring> g_tag_filter; // Keys; a parent covers its children.
bool g_tag_any = false;
std::vector<std::wstring> g_tag_recent;
bool g_recent_read = false;
// Recently used tags are remembered beside the tag store, not in the settings file: tag names are note content,
// and this way they are encrypted whenever the notes are. The list is local to this PC and losing it is harmless.
constexpr wchar_t kTagRecent[] = L"recent.json";
void card_recall_filter();
void card_recall_tags()
{
    if (g_recent_read) return;
    g_recent_read = true; g_tag_recent.clear(); std::vector<BYTE> bytes;
    try {
        card_recall_filter();
        if (!tcard_asset::read(tcard_tags::Folder(g_file_path), kTagRecent, bytes, 16384)) return;
        for (const auto& value : winrt::Windows::Data::Json::JsonArray::Parse(tcard_asset::decode(bytes))) {
            const std::wstring name(value.GetString()); const auto key = tcard_tags::Key(tcard_tags::Normalize(name));
            if (!key.empty() && key == name && g_tag_recent.size() < 10 && std::find(g_tag_recent.begin(), g_tag_recent.end(), key) == g_tag_recent.end()) g_tag_recent.push_back(key);
        }
    } catch (...) { g_tag_recent.clear(); }
}
// The tag filter is remembered the same way and for the same reason (its keys are tag names).
constexpr wchar_t kTagFilterFile[] = L"filter.json";
extern const std::wstring kTagNone;
void card_keep_filter()
{
    if (!g_tags_ready) return;
    try {
        using namespace winrt::Windows::Data::Json;
        JsonArray list; bool none = false;
        for (const auto& key : g_tag_filter) { if (key == kTagNone) none = true; else list.Append(JsonValue::CreateStringValue(key)); }
        JsonObject root; root.Insert(L"Any", JsonValue::CreateBooleanValue(g_tag_any)); root.Insert(L"None", JsonValue::CreateBooleanValue(none)); root.Insert(L"Tags", list);
        tcard_asset::publish(tcard_tags::Folder(g_file_path), kTagFilterFile, tcard_asset::encode(std::wstring(root.Stringify())));
    } catch (...) {}
}
void card_recall_filter()
{
    std::vector<BYTE> bytes;
    try {
        if (!g_tag_filter.empty() || !tcard_asset::read(tcard_tags::Folder(g_file_path), kTagFilterFile, bytes, 65536)) return;
        const auto root = winrt::Windows::Data::Json::JsonObject::Parse(tcard_asset::decode(bytes));
        std::vector<std::wstring> keys;
        for (const auto& value : root.GetNamedArray(L"Tags")) {
            const std::wstring name(value.GetString()); const auto key = tcard_tags::Key(tcard_tags::Normalize(name));
            if (!key.empty() && key == name && keys.size() < 64 && std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        }
        if (root.GetNamedBoolean(L"None", false)) keys.insert(keys.begin(), kTagNone);
        if (keys.empty()) return;
        g_tag_filter = std::move(keys); g_tag_any = root.GetNamedBoolean(L"Any", false);
        if (g_main) PostMessageW(g_main, WM_COMMAND, MAKEWPARAM(kTagStrip, kStripRestored), 0);
    } catch (...) {}
}
void card_remember_tags()
{
    try {
        winrt::Windows::Data::Json::JsonArray list;
        for (const auto& key : g_tag_recent) list.Append(winrt::Windows::Data::Json::JsonValue::CreateStringValue(key));
        tcard_asset::publish(tcard_tags::Folder(g_file_path), kTagRecent, tcard_asset::encode(std::wstring(list.Stringify())));
    } catch (...) {}
}
void fill_list();
void refresh_preview();
void card_organize_tags(HWND owner);
INT_PTR card_open_dialog(HWND owner, short width, short height, DLGPROC proc, LPARAM param)
{
    DLGTEMPLATE dialog{}; dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER; dialog.cx = width; dialog.cy = height;
    std::vector<WORD> data(sizeof(dialog) / sizeof(WORD)); memcpy(data.data(), &dialog, sizeof(dialog)); data.insert(data.end(), { 0, 0, 0, 9 });
    const wchar_t face[] = L"Segoe UI"; data.insert(data.end(), face, face + ARRAYSIZE(face));
    SettingsTheme theme; // The tag dialogs look like the settings dialogs: same controls, buttons and colours.
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE*>(data.data()), owner, proc, param);
}
// A list in a tag dialog gets the thin themed frame the edit fields have.
HWND card_edge(HWND list)
{
    SetWindowLongPtrW(list, GWL_EXSTYLE, GetWindowLongPtrW(list, GWL_EXSTYLE) | WS_EX_CLIENTEDGE);
    SetWindowPos(list, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return list;
}

// Brings the stored tags and the ones held here together. An incoming synchronized copy of the note folder is
// prepared before it is shown, so a tag set in between can be missing from it; merging is order-independent,
// which makes writing the union back safe.
bool card_settle_tags()
{
    tcard_tags::Store stored;
    if (g_storage_locked || !tcard_tags::Load(g_file_path, stored)) { g_tags_ready = false; return false; }
    if (g_tags_ready && tcard_tags::Merge(stored, g_tags) && !tcard_tags::Save(g_file_path, stored)) { g_tags_ready = false; return false; }
    g_tags = std::move(stored); g_tags_ready = true; card_recall_tags(); return true;
}
// After the notes were replaced by another source: what was held for the old notes must not follow them.
std::wstring g_tag_epoch; tcard_tags::Store g_tags_sent; bool g_tags_sent_known = false; tcard_bridge::Stamp g_tags_in_stamp{}; ULONGLONG g_tags_checked = 0;
void card_reset_tags() { g_tags = {}; g_tags_ready = false; g_tag_filter.clear(); g_tag_recent.clear(); g_recent_read = false; g_tag_epoch.clear(); g_tags_sent_known = false; }
// Called from the synchronization poll on the UI thread, at most every three seconds: takes over what peers added
// and hands the worker this device's table when it changed. Comparing tables in memory costs no I/O while idle.
void card_exchange_tags()
{
    const auto now = GetTickCount64(); if (now - g_tags_checked < 3000) return; g_tags_checked = now;
    if (!g_tags_ready || g_storage_locked) return;
    try {
        if (g_tag_epoch.empty()) g_tag_epoch = tcard_bridge::Token();
        tcard_bridge::Stamp stamp; std::wstring text;
        if (g_sync_client.StampTags(stamp) && !(stamp == g_tags_in_stamp) && g_sync_client.ReadTags(text)) {
            g_tags_in_stamp = stamp; std::wstring epoch; tcard_tags::Store incoming;
            if (tcard_tagwire::Unpack(text, epoch, incoming) && epoch == g_tag_epoch && card_settle_tags()) {
                auto next = g_tags;
                const bool merged = tcard_tags::Merge(next, incoming), saved = merged && tcard_tags::Save(g_file_path, next);
                if (saved) { g_tags = std::move(next); fill_list(); refresh_preview(); }
            }
        }
        tcard_bridge::Stamp published;
        if (!g_tags_sent_known || !(g_tags_sent == g_tags) || !g_sync_client.StampTags(published, true)) {
            const bool sent = g_sync_client.PublishTags(tcard_tagwire::Pack(g_tag_epoch, g_tags));
            if (sent) { g_tags_sent = g_tags; g_tags_sent_known = true; }
        }
    } catch (...) {}
}

// Filter key for "notes without any tag". It starts with a control character, which no tag name can contain.
extern const std::wstring kTagNone = L"\x01none";
bool card_match_tags(const std::wstring& id)
{
    if (g_tag_filter.empty()) return true;
    const auto has = [&](const std::wstring& key) { return key == kTagNone ? tcard_tags::Names(g_tags, id).empty() : tcard_tags::Has(g_tags, id, key); };
    return g_tag_any ? std::any_of(g_tag_filter.begin(), g_tag_filter.end(), has) : std::all_of(g_tag_filter.begin(), g_tag_filter.end(), has);
}
std::wstring card_describe_tags(const std::wstring& id)
{
    std::wstring line;
    for (const auto& name : tcard_tags::Names(g_tags, id)) { if (!line.empty()) line += L" \u00b7 "; line += name; }
    return line;
}
std::vector<std::wstring> card_tile_tags(const std::wstring& id) { return tcard_tags::Names(g_tags, id); }
// The active filter tags are shown beside the button, so the button keeps its plain name.
std::wstring card_label_tags() { return tcard_text(L"tags.filter", L"Tags"); }
std::vector<ChipSpot> g_strip_spots;
void card_draw_strip(const DRAWITEMSTRUCT& item)
{
    SetDCBrushColor(item.hDC, RGB(246, 245, 242)); FillRect(item.hDC, &item.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    g_strip_spots.clear();
    if (g_trash_mode || g_tag_filter.empty()) return;
    std::set<std::wstring> live; for (const auto& card : g_cards) live.insert(card.id);
    const auto catalog = tcard_tags::Catalog(g_tags, &live);
    std::vector<std::wstring> names;
    for (const auto& key : g_tag_filter) {
        if (key == kTagNone) { names.push_back(tcard_text(L"tags.none", L"Untagged")); continue; }
        std::wstring name = key;
        // A parent chosen as filter may exist only as the start of longer names.
        for (const auto& [used, entry] : catalog) if (tcard_tags::Under(used, key)) { name = entry.name.substr(0, key.size()); break; }
        names.push_back(std::move(name));
    }
    const HGDIOBJ font = SelectObject(item.hDC, g_chip_font ? g_chip_font : g_ui_font);
    RECT area = item.rcItem; area.top += 2; area.bottom -= 2;
    card_draw_chips(item.hDC, area, names, RGB(0, 95, 184), true, &g_strip_spots);
    SelectObject(item.hDC, font);
}
void card_show_filter();
void card_filter_tags(HWND owner);
// A click on a tag takes it out of the filter; the counter opens the full choice.
void card_click_strip(HWND owner, UINT code)
{
    if (code == static_cast<UINT>(kStripRestored)) { card_show_filter(); return; }
    if (code != STN_CLICKED || g_trash_mode || g_storage_locked) return;
    const DWORD at = GetMessagePos(); POINT point{ static_cast<short>(LOWORD(at)), static_cast<short>(HIWORD(at)) }; ScreenToClient(GetDlgItem(owner, kTagStrip), &point);
    for (const auto& spot : g_strip_spots) {
        if (!PtInRect(&spot.box, point)) continue;
        if (spot.index < 0 || static_cast<size_t>(spot.index) >= g_tag_filter.size()) { card_filter_tags(owner); return; }
        g_tag_filter.erase(g_tag_filter.begin() + spot.index); if (g_tag_filter.size() < 2) g_tag_any = false;
        card_show_filter(); return;
    }
}
void card_show_filter()
{
    const HWND button = GetDlgItem(g_main, kTagFilter);
    SetWindowTextW(button, card_label_tags().c_str()); InvalidateRect(button, nullptr, FALSE);
    InvalidateRect(GetDlgItem(g_main, kTagStrip), nullptr, FALSE); card_keep_filter();
    fill_list(); refresh_preview();
}

struct TagRow { std::wstring key, name; size_t count = 0; };
// Tags of the notes that exist, with the parents of hierarchical names as rows of their own, parents first.
std::vector<TagRow> card_collect_tags(const tcard_tags::Store& store = g_tags, const std::vector<std::wstring>& extra = {})
{
    std::set<std::wstring> live; for (const auto& card : g_cards) live.insert(card.id);
    std::map<std::wstring, TagRow> found;
    const auto place = [&](const std::wstring& name) -> TagRow& {
        for (auto slash = name.find(L'/'); slash != std::wstring::npos; slash = name.find(L'/', slash + 1)) {
            const auto parent = name.substr(0, slash); auto& row = found[tcard_tags::Key(parent)];
            if (row.key.empty()) { row.key = tcard_tags::Key(parent); row.name = parent; }
        }
        auto& row = found[tcard_tags::Key(name)]; if (row.key.empty()) { row.key = tcard_tags::Key(name); row.name = name; }
        return row;
    };
    for (const auto& [key, used] : tcard_tags::Catalog(store, &live)) { auto& row = place(used.name); row.name = used.name; row.count = used.count; }
    for (const auto& name : extra) place(name);
    std::vector<TagRow> rows; for (auto& [key, row] : found) rows.push_back(std::move(row));
    const auto order = [](std::wstring key) { std::replace(key.begin(), key.end(), L'/', L'\x01'); return key; };
    std::sort(rows.begin(), rows.end(), [&](const TagRow& a, const TagRow& b) { return order(a.key) < order(b.key); });
    return rows;
}
// Every name typed between separators must be usable; blank pieces are ignored.
bool card_check_tags(const std::wstring& text)
{
    size_t start = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i < text.size() && !tcard_tags::Separator(text[i])) continue;
        const auto piece = text.substr(start, i - start); start = i + 1;
        if (!tcard_tags::Trim(piece).empty() && tcard_tags::Normalize(piece).empty()) return false;
    }
    return true;
}

struct TagPick {
    bool filter = false, fresh = false, any = false, filling = false, organize = false, plain = false; // plain: no field for new names
    std::wstring title;
    std::vector<TagRow> rows; std::vector<size_t> shown; std::set<std::wstring> checked; std::vector<std::wstring> added;
};
void card_fill_pick(HWND hwnd, TagPick& pick)
{
    const HWND list = GetDlgItem(hwnd, kPickList);
    const auto query = tcard_tags::Key(tcard_tags::Trim(window_text(GetDlgItem(hwnd, kPickSearch))));
    pick.filling = true; SendMessageW(list, WM_SETREDRAW, FALSE, 0); SendMessageW(list, LVM_DELETEALLITEMS, 0, 0); pick.shown.clear();
    for (size_t i = 0; i < pick.rows.size(); ++i) {
        const auto& row = pick.rows[i];
        if (!query.empty() && row.key.find(query) == std::wstring::npos && (row.key != kTagNone || tcard_tags::Key(row.name).find(query) == std::wstring::npos)) continue;
        std::wstring text;
        // Without a search the rows read as a tree; a search result shows full names, since parents may be filtered out.
        if (query.empty()) { text.assign(static_cast<size_t>(std::count(row.name.begin(), row.name.end(), L'/')) * 4, L' '); text += row.name.substr(row.name.find_last_of(L'/') + 1); }
        else text = row.name;
        if (row.count) text += L"  (" + std::to_wstring(row.count) + L")";
        LVITEMW item{}; item.mask = LVIF_TEXT; item.iItem = static_cast<int>(pick.shown.size()); item.pszText = text.data();
        const auto at = static_cast<int>(SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item)));
        if (at < 0) continue;
        ListView_SetCheckState(list, at, pick.checked.contains(row.key) ? TRUE : FALSE);
        pick.shown.push_back(i);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0); InvalidateRect(list, nullptr, TRUE); pick.filling = false;
}
INT_PTR CALLBACK card_pick_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wParam, lParam)) return painted;
    auto* pick = reinterpret_cast<TagPick*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (message) {
    case WM_INITDIALOG: {
        pick = reinterpret_cast<TagPick*>(lParam); SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        SetWindowTextW(hwnd, pick->title.c_str());
        const HWND search = card_master_control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, kPickSearch, 6, 6, 188, 13);
        SendMessageW(search, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tcard_text(L"tags.search", L"Search tags")));
        const HWND list = card_edge(card_master_control(hwnd, WC_LISTVIEWW, L"", LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, kPickList, 6, 23, 188, 118));
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
        RECT area{}; GetClientRect(list, &area);
        LVCOLUMNW column{}; column.mask = LVCF_WIDTH; column.cx = (std::max)(40L, area.right - GetSystemMetrics(SM_CXVSCROLL));
        SendMessageW(list, LVM_INSERTCOLUMNW, 0, reinterpret_cast<LPARAM>(&column));
        HWND fresh = nullptr; int buttons = 163;
        if (pick->filter) {
            card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.any", L"Show notes that have any of them"), BS_AUTOCHECKBOX | WS_TABSTOP, kPickAny, 6, 146, 188, 11);
            CheckDlgButton(hwnd, kPickAny, pick->any ? BST_CHECKED : BST_UNCHECKED);
            card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.clear", L"Clear filter"), BS_PUSHBUTTON | WS_TABSTOP, kPickClear, 6, buttons, 70, 14);
            card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.organize", L"Organize tags..."), BS_PUSHBUTTON | WS_TABSTOP, kPickOrganize, 80, buttons, 70, 14);
            buttons = 181;
        } else if (!pick->plain) {
            card_master_control(hwnd, L"STATIC", tcard_text(L"tags.new_label", L"New tags (separate several with a comma)"), 0, 0, 6, 146, 188, 9);
            fresh = card_master_control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, kPickNew, 6, 157, 188, 13);
            SendMessageW(fresh, EM_SETLIMITTEXT, 2048, 0); buttons = 176;
        }
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.ok", L"OK"), BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, 90, buttons, 50, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.cancel", L"Cancel"), BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 144, buttons, 50, 14);
        card_fill_pick(hwnd, *pick); tcard_ui::prepare_settings(hwnd);
        SetFocus(pick->fresh && fresh ? fresh : search);
        return FALSE;
    }
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (!pick || header->idFrom != kPickList || pick->filling) break;
        if (header->code == LVN_ITEMCHANGED) {
            const auto* change = reinterpret_cast<const NMLISTVIEW*>(lParam);
            if (change->iItem < 0 || static_cast<size_t>(change->iItem) >= pick->shown.size() || !((change->uOldState ^ change->uNewState) & LVIS_STATEIMAGEMASK)) break;
            const auto& key = pick->rows[pick->shown[static_cast<size_t>(change->iItem)]].key;
            if (ListView_GetCheckState(header->hwndFrom, change->iItem)) pick->checked.insert(key); else pick->checked.erase(key);
        } else if (header->code == NM_CLICK) {
            // A click on the name toggles as well; the box itself is handled by the list.
            const auto* click = reinterpret_cast<const NMITEMACTIVATE*>(lParam);
            LVHITTESTINFO hit{}; hit.pt = click->ptAction; SendMessageW(header->hwndFrom, LVM_HITTEST, 0, reinterpret_cast<LPARAM>(&hit));
            if (hit.iItem >= 0 && !(hit.flags & LVHT_ONITEMSTATEICON))
                ListView_SetCheckState(header->hwndFrom, hit.iItem, ListView_GetCheckState(header->hwndFrom, hit.iItem) ? FALSE : TRUE);
        }
        break;
    }
    case WM_COMMAND:
        if (!pick) break;
        if (LOWORD(wParam) == kPickSearch && HIWORD(wParam) == EN_CHANGE) { card_fill_pick(hwnd, *pick); return TRUE; }
        if (LOWORD(wParam) == kPickClear) { pick->checked.clear(); pick->any = false; EndDialog(hwnd, IDOK); return TRUE; }
        if (LOWORD(wParam) == kPickOrganize) { pick->organize = true; EndDialog(hwnd, IDCANCEL); return TRUE; }
        if (LOWORD(wParam) == IDOK) {
            if (pick->filter) pick->any = IsDlgButtonChecked(hwnd, kPickAny) == BST_CHECKED;
            else {
                const auto typed = window_text(GetDlgItem(hwnd, kPickNew));
                if (!card_check_tags(typed)) {
                    MessageBoxW(hwnd, tcard_text(L"tags.invalid", L"A name cannot be used. One tag may have up to 64 characters and up to 4 levels separated by \"/\"."), L"TCard", MB_OK | MB_ICONWARNING);
                    SetFocus(GetDlgItem(hwnd, kPickNew)); return TRUE;
                }
                pick->added = tcard_tags::Split(typed);
            }
            EndDialog(hwnd, IDOK); return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}
bool card_pick_tags(HWND owner, TagPick& pick)
{
    return card_open_dialog(owner, 200, pick.filter ? 201 : 196, card_pick_proc, reinterpret_cast<LPARAM>(&pick)) == IDOK;
}

bool card_apply_tags(HWND owner, const std::wstring& id, const std::vector<std::wstring>& add, const std::vector<std::wstring>& remove)
{
    if (id.empty() || !card_settle_tags()) {
        MessageBoxW(owner, tcard_text(L"tags.unavailable", L"Tags could not be read. Nothing was changed."), L"TCard", MB_OK | MB_ICONERROR); return false;
    }
    auto next = g_tags; const auto stamp = tcard_tags::Stamp(next); bool full = false;
    for (const auto& name : remove) tcard_tags::Set(next, id, name, false, stamp);
    for (const auto& name : add) if (!tcard_tags::Set(next, id, name, true, stamp)) full = true;
    if (!(next == g_tags)) {
        if (!tcard_tags::Save(g_file_path, next)) {
            MessageBoxW(owner, tcard_text(L"tags.save_failed", L"Tags could not be saved. Nothing was changed."), L"TCard", MB_OK | MB_ICONERROR); return false;
        }
        g_tags = std::move(next);
    }
    const auto recentBefore = g_tag_recent;
    for (const auto& name : add) {
        const auto key = tcard_tags::Key(tcard_tags::Normalize(name)); if (key.empty()) continue;
        g_tag_recent.erase(std::remove(g_tag_recent.begin(), g_tag_recent.end(), key), g_tag_recent.end());
        g_tag_recent.insert(g_tag_recent.begin(), key); if (g_tag_recent.size() > 10) g_tag_recent.resize(10);
    }
    if (g_tag_recent != recentBefore) card_remember_tags();
    if (full) MessageBoxW(owner, tcard_text(L"tags.full", L"A note can have up to 32 tags. Some tags were not added."), L"TCard", MB_OK | MB_ICONWARNING);
    fill_list(); refresh_preview();
    return true;
}
bool card_edit_tags(HWND owner, const std::wstring& id, bool fresh)
{
    if (id.empty() || !card_settle_tags()) return card_apply_tags(owner, L"", {}, {});
    TagPick pick; pick.fresh = fresh; pick.title = tcard_text(L"tags.title", L"Tags for this note"); pick.rows = card_collect_tags();
    std::set<std::wstring> before; for (const auto& name : tcard_tags::Names(g_tags, id)) before.insert(tcard_tags::Key(name));
    pick.checked = before;
    if (!card_pick_tags(owner, pick)) return false;
    std::vector<std::wstring> add = pick.added, remove;
    for (const auto& row : pick.rows) {
        if (pick.checked.contains(row.key) && !before.contains(row.key)) add.push_back(row.name);
        else if (!pick.checked.contains(row.key) && before.contains(row.key)) remove.push_back(row.name);
    }
    return card_apply_tags(owner, id, add, remove);
}
void card_filter_tags(HWND owner)
{
    if (!card_settle_tags()) { card_apply_tags(owner, L"", {}, {}); return; }
    TagPick pick; pick.filter = true; pick.any = g_tag_any; pick.title = tcard_text(L"tags.filter_title", L"Show notes by tag"); pick.rows = card_collect_tags();
    // First row: the notes that have no tag yet.
    TagRow none{ kTagNone, tcard_text(L"tags.none", L"Untagged"), 0 };
    for (const auto& card : g_cards) if (tcard_tags::Names(g_tags, card.id).empty()) ++none.count;
    pick.rows.insert(pick.rows.begin(), std::move(none));
    pick.checked.insert(g_tag_filter.begin(), g_tag_filter.end());
    if (!card_pick_tags(owner, pick)) { if (pick.organize) { card_organize_tags(owner); card_filter_tags(owner); } return; }
    g_tag_filter.assign(pick.checked.begin(), pick.checked.end()); g_tag_any = pick.any;
    card_show_filter();
}
// ---- Several notes at once. Ctrl+click marks or unmarks a row (the shown note joins the first time), Shift+click
// marks the range from the shown note. An ordinary click or key selects as before and drops the marks.
constexpr int kBulkAdd = 1170, kBulkRemove = 1171, kBulkClear = 1172, kBulkDelete = 1173, kBulkColor = 1180;
size_t card_remove_notes(const std::vector<std::wstring>& ids); // tcard_host.cpp
void card_bulk_refresh(const std::wstring& keep, const std::vector<std::wstring>& ids); // tcard_host.cpp
bool card_select_id(const std::wstring& id); // tcard_host.cpp
LRESULT CALLBACK card_list_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR)
{
    if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) && !g_trash_mode && (wParam & (MK_CONTROL | MK_SHIFT))) {
        const LRESULT hit = SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, lParam);
        if (!HIWORD(hit) && LOWORD(hit) < g_visible_indices.size()) {
            const auto id = [](size_t row) { return g_cards[g_visible_indices[row]].id; };
            const LRESULT current = SendMessageW(hwnd, LB_GETCURSEL, 0, 0); const size_t row = LOWORD(hit);
            const bool shown = current >= 0 && static_cast<size_t>(current) < g_visible_indices.size();
            if (shown && (wParam & MK_SHIFT)) { for (size_t i = (std::min)(static_cast<size_t>(current), row); i <= (std::max)(static_cast<size_t>(current), row); ++i) g_marked.insert(id(i)); }
            else { if (shown && g_marked.empty()) g_marked.insert(id(static_cast<size_t>(current))); if (!g_marked.erase(id(row))) g_marked.insert(id(row)); }
            SetFocus(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}
std::wstring card_bulk_text(const wchar_t* key, const wchar_t* fallback, size_t count)
{
    std::wstring text = tcard_text(key, fallback);
    if (const auto at = text.find(L"%1"); at != std::wstring::npos) text.replace(at, 2, std::to_wstring(count));
    return text;
}
void card_bulk_tags(HWND owner, bool add)
{
    if (!card_settle_tags()) { card_apply_tags(owner, L"", {}, {}); return; }
    TagPick pick; pick.plain = !add; pick.title = add ? tcard_text(L"tags.bulk_add_title", L"Add tags to the marked notes") : tcard_text(L"tags.bulk_remove_title", L"Remove tags from the marked notes");
    if (add) pick.rows = card_collect_tags();
    else for (const auto& [key, used] : tcard_tags::Catalog(g_tags, &g_marked)) pick.rows.push_back({ key, used.name, used.count }); // Only tags the marked notes have.
    if (!card_pick_tags(owner, pick)) return;
    std::vector<std::wstring> names = pick.added;
    for (const auto& row : pick.rows) if (pick.checked.contains(row.key)) names.push_back(row.name);
    if (names.empty()) return;
    auto next = g_tags; const auto stamp = tcard_tags::Stamp(next); bool full = false;
    for (const auto& id : g_marked) for (const auto& name : names) if (!tcard_tags::Set(next, id, name, add, stamp) && add) full = true;
    if (!(next == g_tags)) {
        if (!tcard_tags::Save(g_file_path, next)) { MessageBoxW(owner, tcard_text(L"tags.save_failed", L"Tags could not be saved. Nothing was changed."), L"TCard", MB_OK | MB_ICONERROR); return; }
        g_tags = std::move(next);
    }
    if (add) {
        for (const auto& name : names) {
            const auto key = tcard_tags::Key(tcard_tags::Normalize(name)); if (key.empty()) continue;
            g_tag_recent.erase(std::remove(g_tag_recent.begin(), g_tag_recent.end(), key), g_tag_recent.end());
            g_tag_recent.insert(g_tag_recent.begin(), key); if (g_tag_recent.size() > 10) g_tag_recent.resize(10);
        }
        card_remember_tags();
    }
    if (full) MessageBoxW(owner, tcard_text(L"tags.full", L"A note can have up to 32 tags. Some tags were not added."), L"TCard", MB_OK | MB_ICONWARNING);
    const auto keep = card_web_keep(); fill_list(); if (!keep.empty()) card_select_id(keep); refresh_preview();
}
void card_bulk_color(HWND owner, const wchar_t* value)
{
    // A note open in an editor keeps its draft: it is left out and counted.
    std::vector<tcard::CardRecord> changed; size_t held = 0;
    for (const auto& card : g_cards) {
        if (!g_marked.contains(card.id) || _wcsicmp(card.color.c_str(), value) == 0) continue;
        if (card_web_held(card.id)) { ++held; continue; }
        changed.push_back(card); changed.back().color = value;
    }
    if (!changed.empty()) {
        const auto keep = card_web_keep();
        if (!card_save_records(changed)) { MessageBoxW(owner, tcard_text(L"message.save_failed", L"Could not save the note."), L"TCard", MB_OK | MB_ICONERROR); return; }
        std::vector<std::wstring> ids;
        for (const auto& saved : changed) { ids.push_back(saved.id); for (auto& card : g_cards) if (card.id == saved.id) { card = saved; break; } }
        card_bulk_refresh(keep, ids);
    }
    if (held) MessageBoxW(owner, card_bulk_text(L"tags.bulk_held", L"%1 notes are being edited and were not changed.", held).c_str(), L"TCard", MB_OK | MB_ICONINFORMATION);
}
// The marked notes go to the trash after one question. A note open in an editor keeps its draft: it stays and is counted.
void card_bulk_delete(HWND owner)
{
    std::vector<std::wstring> ids; size_t held = 0;
    for (const auto& card : g_cards) { if (!g_marked.contains(card.id)) continue; if (card_web_held(card.id)) ++held; else ids.push_back(card.id); }
    if (!ids.empty()) {
        if (MessageBoxW(owner, card_bulk_text(L"tags.bulk_delete_confirm", L"Move %1 notes to the trash? They can be restored from the trash.", ids.size()).c_str(), L"TCard", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        const size_t moved = card_remove_notes(ids);
        if (moved != ids.size()) MessageBoxW(owner, card_bulk_text(L"tags.bulk_delete_failed", L"%1 notes could not be moved to the trash and were kept.", ids.size() - moved).c_str(), L"TCard", MB_OK | MB_ICONERROR);
    }
    g_marked.clear(); InvalidateRect(g_list, nullptr, FALSE);
    if (held) MessageBoxW(owner, card_bulk_text(L"tags.bulk_held", L"%1 notes are being edited and were not changed.", held).c_str(), L"TCard", MB_OK | MB_ICONINFORMATION);
}
// The colour submenu of the list menus; `current` gets the check mark.
void card_append_colors(HMENU menu, const std::wstring& current)
{
    HMENU colors = CreatePopupMenu(); if (!colors) return;
    for (size_t i = 0; i < std::size(kColorChoices); ++i)
        AppendMenuW(colors, MF_STRING | (!current.empty() && _wcsicmp(current.c_str(), kColorChoices[i].value) == 0 ? MF_CHECKED : 0), static_cast<UINT_PTR>(kBulkColor) + i, tcard_color_name(kColorChoices[i].id));
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(colors), tcard_text(L"tags.bulk_color", L"Color"));
}
// The same command for the one note the list menu was opened on.
bool card_pick_color(HWND owner, UINT command, const std::wstring& id)
{
    if (command < static_cast<UINT>(kBulkColor) || command >= static_cast<UINT>(kBulkColor) + std::size(kColorChoices) || id.empty()) return false;
    g_marked = { id }; card_bulk_color(owner, kColorChoices[command - kBulkColor].value);
    g_marked.clear(); InvalidateRect(g_list, nullptr, FALSE); return true;
}
// True when the click was on one of several marked notes and their menu was shown; otherwise the marks are dropped.
bool card_bulk_menu(HWND owner, POINT point, const std::wstring& id)
{
    if (g_marked.size() < 2 || !g_marked.contains(id)) { if (!g_marked.empty()) { g_marked.clear(); InvalidateRect(g_list, nullptr, FALSE); } return false; }
    HMENU menu = CreatePopupMenu(); if (!menu) return true;
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, card_bulk_text(L"tags.bulk_count", L"%1 notes marked", g_marked.size()).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g_tags_ready ? 0 : MF_GRAYED), kBulkAdd, tcard_text(L"tags.bulk_add", L"Add tags..."));
    AppendMenuW(menu, MF_STRING | (g_tags_ready ? 0 : MF_GRAYED), kBulkRemove, tcard_text(L"tags.bulk_remove", L"Remove tags..."));
    card_append_colors(menu, L"");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kBulkDelete, tcard_text(L"tags.bulk_delete", L"Move to trash..."));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kBulkClear, tcard_text(L"tags.bulk_clear", L"Clear marks"));
    const UINT command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, point.x, point.y, owner, nullptr);
    DestroyMenu(menu);
    if (command == static_cast<UINT>(kBulkAdd) || command == static_cast<UINT>(kBulkRemove)) card_bulk_tags(owner, command == static_cast<UINT>(kBulkAdd));
    else if (command >= static_cast<UINT>(kBulkColor) && command < static_cast<UINT>(kBulkColor) + std::size(kColorChoices)) card_bulk_color(owner, kColorChoices[command - kBulkColor].value);
    else if (command == static_cast<UINT>(kBulkDelete)) card_bulk_delete(owner);
    else if (command == static_cast<UINT>(kBulkClear)) { g_marked.clear(); InvalidateRect(g_list, nullptr, FALSE); }
    return true;
}
void card_clear_filter() { if (g_tag_filter.empty()) return; g_tag_filter.clear(); g_tag_any = false; InvalidateRect(GetDlgItem(g_main, kTagStrip), nullptr, FALSE); card_keep_filter(); }
// A note made while a tag filter is on takes the filter's tags, so it stays in the shown list. That is done only
// when the filter says plainly which tags are meant: every chosen tag ("all of them"), or the single chosen one.
// "Untagged" and "any of several" name no tags to give; the caller then drops the filter as before.
// Returns true when the note passes the filter afterwards.
bool card_tag_fresh(const std::wstring& id)
{
    if (card_match_tags(id)) return true;
    if (id.empty() || (g_tag_any && g_tag_filter.size() > 1) || std::find(g_tag_filter.begin(), g_tag_filter.end(), std::wstring(kTagNone)) != g_tag_filter.end() || !card_settle_tags()) return false;
    std::set<std::wstring> live; for (const auto& card : g_cards) live.insert(card.id);
    const auto catalog = tcard_tags::Catalog(g_tags, &live);
    auto next = g_tags; const auto stamp = tcard_tags::Stamp(next);
    for (const auto& key : g_tag_filter) {
        std::wstring name;
        // A parent chosen as filter may exist only as the start of longer names.
        for (const auto& [used, entry] : catalog) if (tcard_tags::Under(used, key)) { name = entry.name.substr(0, key.size()); break; }
        if (name.empty() || !tcard_tags::Set(next, id, name, true, stamp)) return false;
    }
    if (!tcard_tags::Save(g_file_path, next)) return false;
    g_tags = std::move(next);
    return card_match_tags(id);
}

// `names` receives the tag behind each listed command, in command order.
void card_append_tags(HMENU menu, const std::wstring& id, std::vector<std::wstring>& names)
{
    names.clear(); HMENU tags = CreatePopupMenu(); if (!tags) return;
    const bool usable = g_tags_ready && !id.empty();
    if (usable) {
        std::set<std::wstring> live; for (const auto& card : g_cards) live.insert(card.id);
        const auto catalog = tcard_tags::Catalog(g_tags, &live); std::set<std::wstring> seen;
        const auto offer = [&](const std::wstring& key, const std::wstring& name) { if (names.size() < static_cast<size_t>(kTagLast - kTagFirst + 1) && seen.insert(key).second) names.push_back(name); };
        for (const auto& name : tcard_tags::Names(g_tags, id)) offer(tcard_tags::Key(name), name);
        const size_t own = names.size();
        for (const auto& key : g_tag_recent) { const auto found = catalog.find(key); if (found != catalog.end()) offer(key, found->second.name); }
        std::vector<std::pair<size_t, std::wstring>> ranked; for (const auto& [key, used] : catalog) ranked.emplace_back(used.count, key);
        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (const auto& [count, key] : ranked) offer(key, catalog.at(key).name);
        for (size_t i = 0; i < names.size(); ++i) {
            std::wstring label; for (const wchar_t c : names[i]) { label += c; if (c == L'&') label += c; }
            AppendMenuW(tags, MF_STRING | (i < own ? MF_CHECKED : 0), static_cast<UINT_PTR>(kTagFirst) + i, label.c_str());
        }
        if (!names.empty()) AppendMenuW(tags, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(tags, MF_STRING | (usable ? 0 : MF_GRAYED), kTagPick, tcard_text(L"tags.pick", L"Choose tags..."));
    AppendMenuW(tags, MF_STRING | (usable ? 0 : MF_GRAYED), kTagNew, tcard_text(L"tags.new", L"New tag..."));
    AppendMenuW(tags, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(tags, MF_STRING | (g_tags_ready ? 0 : MF_GRAYED), kTagOrganize, tcard_text(L"tags.organize", L"Organize tags..."));
    AppendMenuW(menu, MF_POPUP | (g_tags_ready ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(tags), tcard_text(L"tags.menu", L"Tags"));
}
bool card_handle_tags(HWND owner, UINT command, const std::wstring& id, const std::vector<std::wstring>& names)
{
    if (command == static_cast<UINT>(kTagOrganize)) { card_organize_tags(owner); return true; }
    if (command == static_cast<UINT>(kTagPick) || command == static_cast<UINT>(kTagNew)) { card_edit_tags(owner, id, command == static_cast<UINT>(kTagNew)); return true; }
    if (command < static_cast<UINT>(kTagFirst) || command > static_cast<UINT>(kTagLast) || command - kTagFirst >= names.size()) return false;
    const auto& name = names[command - kTagFirst]; const auto current = tcard_tags::Names(g_tags, id);
    const bool on = std::any_of(current.begin(), current.end(), [&](const std::wstring& value) { return tcard_tags::Key(value) == tcard_tags::Key(name); });
    if (on) card_apply_tags(owner, id, {}, {name}); else card_apply_tags(owner, id, {name}, {});
    return true;
}

// ---- Organize tags: one tag on the left, every note as a checklist on the right. Changes are made on a working
// copy and stored together on OK, merged like any other tag decision.
struct TagAsk { std::wstring title, value; };
INT_PTR CALLBACK card_ask_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wParam, lParam)) return painted;
    auto* ask = reinterpret_cast<TagAsk*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        ask = reinterpret_cast<TagAsk*>(lParam); SetWindowLongPtrW(hwnd, DWLP_USER, lParam); SetWindowTextW(hwnd, ask->title.c_str());
        card_master_control(hwnd, L"STATIC", tcard_text(L"tags.name_label", L"Name (\"/\" makes levels)"), 0, 0, 6, 6, 188, 9);
        const HWND edit = card_master_control(hwnd, L"EDIT", ask->value.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, kAskEdit, 6, 17, 188, 13);
        SendMessageW(edit, EM_SETLIMITTEXT, 200, 0);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.ok", L"OK"), BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, 90, 36, 50, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.cancel", L"Cancel"), BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 144, 36, 50, 14);
        tcard_ui::prepare_settings(hwnd);
        SetFocus(edit); SendMessageW(edit, EM_SETSEL, 0, -1); return FALSE;
    }
    if (message == WM_COMMAND && ask) {
        if (LOWORD(wParam) == IDOK) {
            ask->value = tcard_tags::Normalize(window_text(GetDlgItem(hwnd, kAskEdit)));
            if (ask->value.empty()) {
                MessageBoxW(hwnd, tcard_text(L"tags.invalid", L"A name cannot be used. One tag may have up to 64 characters and up to 4 levels separated by \"/\"."), L"TCard", MB_OK | MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd, kAskEdit)); return TRUE;
            }
            EndDialog(hwnd, IDOK); return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
    }
    return FALSE;
}
struct TagOrganize {
    tcard_tags::Store work; std::vector<std::wstring> pending; std::vector<TagRow> rows; std::wstring current;
    std::vector<size_t> order, shown; bool filling = false, changed = false; uint64_t stamp = 0;
};
bool card_has_tag(const tcard_tags::Store& store, const std::wstring& id, const std::wstring& key)
{
    const auto note = store.notes.find(id); if (note == store.notes.end()) return false;
    const auto entry = note->second.find(key); return entry != note->second.end() && entry->second.on;
}
std::wstring card_name_tag(const TagOrganize& state)
{
    for (const auto& row : state.rows) if (row.key == state.current) return row.name;
    return {};
}
void card_fill_organize(HWND hwnd, TagOrganize& state)
{
    state.rows = card_collect_tags(state.work, state.pending);
    const HWND list = GetDlgItem(hwnd, kOrgTags); int selected = -1;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0); const auto top = SendMessageW(list, LB_GETTOPINDEX, 0, 0); SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < state.rows.size(); ++i) {
        const auto& row = state.rows[i];
        std::wstring text(static_cast<size_t>(std::count(row.name.begin(), row.name.end(), L'/')) * 4, L' '); text += row.name.substr(row.name.find_last_of(L'/') + 1);
        if (row.count) text += L"  (" + std::to_wstring(row.count) + L")";
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        if (row.key == state.current) selected = static_cast<int>(i);
    }
    if (selected < 0) state.current.clear(); else { SendMessageW(list, LB_SETTOPINDEX, top, 0); SendMessageW(list, LB_SETCURSEL, selected, 0); }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0); InvalidateRect(list, nullptr, TRUE);
    for (int id : {kOrgRename, kOrgDelete, kOrgMerge, kOrgNotes, kOrgAll, kOrgNone, kOrgSearch}) EnableWindow(GetDlgItem(hwnd, id), selected >= 0);
}
void card_fill_members(HWND hwnd, TagOrganize& state)
{
    const HWND list = GetDlgItem(hwnd, kOrgNotes); const auto query = window_text(GetDlgItem(hwnd, kOrgSearch));
    state.filling = true; SendMessageW(list, WM_SETREDRAW, FALSE, 0); SendMessageW(list, LVM_DELETEALLITEMS, 0, 0); state.shown.clear();
    if (!state.current.empty()) for (const size_t index : state.order) {
        const auto& card = g_cards[index];
        if (!query.empty() && !contains_text(card.title, query)) continue;
        std::wstring text = card.title.empty() ? std::wstring(tcard_text(L"status.untitled_note", L"Untitled note")) : card.title;
        LVITEMW item{}; item.mask = LVIF_TEXT; item.iItem = static_cast<int>(state.shown.size()); item.pszText = text.data();
        const auto at = static_cast<int>(SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item)));
        if (at < 0) continue;
        ListView_SetCheckState(list, at, card_has_tag(state.work, card.id, state.current) ? TRUE : FALSE);
        state.shown.push_back(index);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0); InvalidateRect(list, nullptr, TRUE); state.filling = false;
}
// Returns false when the note is full.
bool card_mark_member(TagOrganize& state, size_t index, bool on)
{
    const auto& id = g_cards[index].id;
    if (card_has_tag(state.work, id, state.current) == on) return true;
    if (!tcard_tags::Set(state.work, id, card_name_tag(state), on, state.stamp)) return false;
    state.changed = true; return true;
}
void card_warn_full(HWND hwnd) { MessageBoxW(hwnd, tcard_text(L"tags.full", L"A note can have up to 32 tags. Some tags were not added."), L"TCard", MB_OK | MB_ICONWARNING); }
// Gives the current tag, and the tags below it, the name `name` (rename, merge into another tag).
// A child whose new name would be too long or too deep would otherwise be dropped by the move: the whole change is refused.
bool card_retarget_tag(HWND hwnd, TagOrganize& state, const std::wstring& name)
{
    bool fits = true;
    for (const auto& [note, entries] : state.work.notes) for (const auto& [key, entry] : entries)
        if (entry.on && tcard_tags::Under(key, state.current) && tcard_tags::Normalize(name + entry.name.substr(state.current.size())).empty()) fits = false;
    for (const auto& waiting : state.pending)
        if (tcard_tags::Under(tcard_tags::Key(waiting), state.current) && tcard_tags::Normalize(name + waiting.substr(state.current.size())).empty()) fits = false;
    if (!fits) { MessageBoxW(hwnd, tcard_text(L"tags.rename_long", L"A tag below it would become too long or too deep. Nothing was changed."), L"TCard", MB_OK | MB_ICONWARNING); return false; }
    if (tcard_tags::Rename(state.work, state.current, name, state.stamp)) state.changed = true;
    for (auto& waiting : state.pending) if (tcard_tags::Under(tcard_tags::Key(waiting), state.current)) waiting = name + waiting.substr(state.current.size());
    state.current = tcard_tags::Key(name); card_fill_organize(hwnd, state); card_fill_members(hwnd, state); return true;
}
// One tag chosen from a list: the tag the current one is merged into.
struct TagChoose { std::wstring title; std::vector<std::wstring> names; int chosen = -1; };
INT_PTR CALLBACK card_choose_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wParam, lParam)) return painted;
    auto* choose = reinterpret_cast<TagChoose*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        choose = reinterpret_cast<TagChoose*>(lParam); SetWindowLongPtrW(hwnd, DWLP_USER, lParam); SetWindowTextW(hwnd, choose->title.c_str());
        const HWND list = card_edge(card_master_control(hwnd, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, kChooseList, 6, 6, 188, 120));
        for (const auto& name : choose->names) SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        EnableWindow(card_master_control(hwnd, L"BUTTON", tcard_text(L"button.ok", L"OK"), BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, 90, 132, 50, 14), FALSE);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.cancel", L"Cancel"), BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 144, 132, 50, 14);
        tcard_ui::prepare_settings(hwnd);
        SetFocus(list); return FALSE;
    }
    if (message == WM_COMMAND && choose) {
        const auto picked = static_cast<int>(SendMessageW(GetDlgItem(hwnd, kChooseList), LB_GETCURSEL, 0, 0));
        if (LOWORD(wParam) == kChooseList && HIWORD(wParam) == LBN_SELCHANGE) { EnableWindow(GetDlgItem(hwnd, IDOK), picked >= 0); return TRUE; }
        if (LOWORD(wParam) == IDOK || (LOWORD(wParam) == kChooseList && HIWORD(wParam) == LBN_DBLCLK)) { if (picked < 0) return TRUE; choose->chosen = picked; EndDialog(hwnd, IDOK); return TRUE; }
        if (LOWORD(wParam) == IDCANCEL) { EndDialog(hwnd, IDCANCEL); return TRUE; }
    }
    return FALSE;
}
INT_PTR CALLBACK card_organize_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (const INT_PTR painted = tcard_ui::paint_settings(hwnd, message, wParam, lParam)) return painted;
    auto* state = reinterpret_cast<TagOrganize*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    switch (message) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<TagOrganize*>(lParam); SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        SetWindowTextW(hwnd, tcard_text(L"tags.organize_title", L"Organize tags"));
        // Left: the tags. Right: the notes, with their search and the two "all" buttons above. One row below: what can
        // be done with the chosen tag (also offered on a right click), then OK and Cancel.
        card_edge(card_master_control(hwnd, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, kOrgTags, 6, 6, 112, 170));
        card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.add", L"New..."), BS_PUSHBUTTON | WS_TABSTOP, kOrgNew, 6, 182, 30, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.rename", L"Rename..."), BS_PUSHBUTTON | WS_TABSTOP, kOrgRename, 38, 182, 56, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.merge", L"Merge into..."), BS_PUSHBUTTON | WS_TABSTOP, kOrgMerge, 96, 182, 50, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.delete", L"Delete"), BS_PUSHBUTTON | WS_TABSTOP, kOrgDelete, 148, 182, 30, 14);
        const HWND search = card_master_control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, kOrgSearch, 124, 6, 114, 13);
        SendMessageW(search, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tcard_text(L"tags.note_search", L"Search notes by title")));
        const HWND notes = card_edge(card_master_control(hwnd, WC_LISTVIEWW, L"", LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, kOrgNotes, 124, 23, 222, 153));
        SendMessageW(notes, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
        RECT area{}; GetClientRect(notes, &area);
        LVCOLUMNW column{}; column.mask = LVCF_WIDTH; column.cx = (std::max)(40L, area.right - GetSystemMetrics(SM_CXVSCROLL));
        SendMessageW(notes, LVM_INSERTCOLUMNW, 0, reinterpret_cast<LPARAM>(&column));
        card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.check_all", L"Check all"), BS_PUSHBUTTON | WS_TABSTOP, kOrgAll, 242, 5, 50, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"tags.check_none", L"Uncheck all"), BS_PUSHBUTTON | WS_TABSTOP, kOrgNone, 296, 5, 50, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.ok", L"OK"), BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, 242, 182, 50, 14);
        card_master_control(hwnd, L"BUTTON", tcard_text(L"button.cancel", L"Cancel"), BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 296, 182, 50, 14);
        tcard_ui::prepare_settings(hwnd);
        card_fill_organize(hwnd, *state); card_fill_members(hwnd, *state);
        SetFocus(GetDlgItem(hwnd, kOrgTags)); return FALSE;
    }
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (!state || header->idFrom != kOrgNotes || state->filling) break;
        if (header->code == LVN_ITEMCHANGED) {
            const auto* change = reinterpret_cast<const NMLISTVIEW*>(lParam);
            if (change->iItem < 0 || static_cast<size_t>(change->iItem) >= state->shown.size() || !((change->uOldState ^ change->uNewState) & LVIS_STATEIMAGEMASK)) break;
            const bool on = ListView_GetCheckState(header->hwndFrom, change->iItem) != 0;
            if (!card_mark_member(*state, state->shown[static_cast<size_t>(change->iItem)], on)) {
                state->filling = true; ListView_SetCheckState(header->hwndFrom, change->iItem, FALSE); state->filling = false; card_warn_full(hwnd);
            }
            card_fill_organize(hwnd, *state);
        } else if (header->code == NM_CLICK) {
            const auto* click = reinterpret_cast<const NMITEMACTIVATE*>(lParam);
            LVHITTESTINFO hit{}; hit.pt = click->ptAction; SendMessageW(header->hwndFrom, LVM_HITTEST, 0, reinterpret_cast<LPARAM>(&hit));
            if (hit.iItem >= 0 && !(hit.flags & LVHT_ONITEMSTATEICON))
                ListView_SetCheckState(header->hwndFrom, hit.iItem, ListView_GetCheckState(header->hwndFrom, hit.iItem) ? FALSE : TRUE);
        }
        break;
    }
    case WM_CONTEXTMENU: {
        // The same commands as the row of buttons, for the tag under the pointer.
        const HWND list = GetDlgItem(hwnd, kOrgTags);
        if (!state || reinterpret_cast<HWND>(wParam) != list) break;
        POINT at{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
        if (at.x == -1 && at.y == -1) { RECT box{}; GetWindowRect(list, &box); at = { box.left + 12, box.top + 12 }; }
        else {
            POINT inside = at; ScreenToClient(list, &inside);
            const LRESULT hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, MAKELPARAM(inside.x, inside.y));
            if (!HIWORD(hit) && LOWORD(hit) < state->rows.size() && state->rows[LOWORD(hit)].key != state->current) {
                state->current = state->rows[LOWORD(hit)].key; card_fill_organize(hwnd, *state); card_fill_members(hwnd, *state);
            }
        }
        HMENU menu = CreatePopupMenu(); if (!menu) return TRUE;
        const UINT off = state->current.empty() ? MF_GRAYED : 0;
        AppendMenuW(menu, MF_STRING, kOrgNew, tcard_text(L"tags.add", L"New..."));
        AppendMenuW(menu, MF_STRING | off, kOrgRename, tcard_text(L"tags.rename", L"Rename..."));
        AppendMenuW(menu, MF_STRING | off, kOrgMerge, tcard_text(L"tags.merge", L"Merge into..."));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | off, kOrgDelete, tcard_text(L"tags.delete", L"Delete"));
        const UINT command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, hwnd, nullptr);
        DestroyMenu(menu);
        if (command) SendMessageW(hwnd, WM_COMMAND, command, 0);
        return TRUE;
    }
    case WM_COMMAND: {
        if (!state) break;
        const int id = LOWORD(wParam);
        if (id == kOrgTags && HIWORD(wParam) == LBN_SELCHANGE) {
            const auto chosen = SendMessageW(GetDlgItem(hwnd, kOrgTags), LB_GETCURSEL, 0, 0);
            state->current = chosen >= 0 && static_cast<size_t>(chosen) < state->rows.size() ? state->rows[static_cast<size_t>(chosen)].key : std::wstring();
            card_fill_organize(hwnd, *state); card_fill_members(hwnd, *state); return TRUE;
        }
        if (id == kOrgSearch && HIWORD(wParam) == EN_CHANGE) { card_fill_members(hwnd, *state); return TRUE; }
        if (id == kOrgAll || id == kOrgNone) {
            bool full = false;
            for (const size_t index : state->shown) if (!card_mark_member(*state, index, id == kOrgAll)) full = true;
            card_fill_organize(hwnd, *state); card_fill_members(hwnd, *state); if (full) card_warn_full(hwnd);
            return TRUE;
        }
        if (id == kOrgNew) {
            TagAsk ask; ask.title = tcard_text(L"tags.new_title", L"New tag");
            if (card_open_dialog(hwnd, 200, 56, card_ask_proc, reinterpret_cast<LPARAM>(&ask)) != IDOK) return TRUE;
            const auto key = tcard_tags::Key(ask.value);
            if (std::none_of(state->rows.begin(), state->rows.end(), [&](const TagRow& row) { return row.key == key; })) state->pending.push_back(ask.value);
            state->current = key; card_fill_organize(hwnd, *state); card_fill_members(hwnd, *state); return TRUE;
        }
        if (id == kOrgRename && !state->current.empty()) {
            const auto name = card_name_tag(*state);
            TagAsk ask; ask.title = tcard_text(L"tags.rename_title", L"Rename tag"); ask.value = name;
            if (card_open_dialog(hwnd, 200, 56, card_ask_proc, reinterpret_cast<LPARAM>(&ask)) != IDOK || ask.value == name) return TRUE;
            card_retarget_tag(hwnd, *state, ask.value); return TRUE;
        }
        if (id == kOrgMerge && !state->current.empty()) {
            // The notes of this tag get the chosen tag instead; tags below it go along. (A tag is put under another one
            // by renaming it with "/".)
            const auto name = card_name_tag(*state);
            TagChoose choose; std::vector<std::wstring> targets;
            std::wstring title = tcard_text(L"tags.merge_title", L"Merge \"%1\" into");
            if (const auto at = title.find(L"%1"); at != std::wstring::npos) title.replace(at, 2, name);
            choose.title = title;
            for (const auto& row : state->rows) {
                if (tcard_tags::Under(row.key, state->current)) continue; // itself and the tags below it
                choose.names.push_back(row.name); targets.push_back(row.name);
            }
            if (choose.names.empty()) { MessageBoxW(hwnd, tcard_text(L"tags.no_target", L"There is no other tag to choose."), L"TCard", MB_OK | MB_ICONINFORMATION); return TRUE; }
            if (card_open_dialog(hwnd, 200, 152, card_choose_proc, reinterpret_cast<LPARAM>(&choose)) != IDOK || choose.chosen < 0 || static_cast<size_t>(choose.chosen) >= targets.size()) return TRUE;
            card_retarget_tag(hwnd, *state, targets[static_cast<size_t>(choose.chosen)]); return TRUE;
        }
        if (id == kOrgDelete && !state->current.empty()) {
            size_t notes = 0;
            for (const auto& [note, entries] : state->work.notes)
                if (std::any_of(entries.begin(), entries.end(), [&](const auto& item) { return item.second.on && tcard_tags::Under(item.first, state->current); })) ++notes;
            std::wstring text = tcard_text(L"tags.delete_confirm", L"Remove the tag \"%1\" and the tags below it from %2 note(s)?");
            const auto put = [&](const wchar_t* mark, const std::wstring& value) { const auto at = text.find(mark); if (at != std::wstring::npos) text.replace(at, 2, value); };
            put(L"%1", card_name_tag(*state)); put(L"%2", std::to_wstring(notes));
            if (notes && MessageBoxW(hwnd, text.c_str(), L"TCard", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return TRUE;
            if (tcard_tags::Rename(state->work, state->current, L"", state->stamp)) state->changed = true;
            state->pending.erase(std::remove_if(state->pending.begin(), state->pending.end(), [&](const std::wstring& waiting) { return tcard_tags::Under(tcard_tags::Key(waiting), state->current); }), state->pending.end());
            state->current.clear(); card_fill_organize(hwnd, *state); card_fill_members(hwnd, *state); return TRUE;
        }
        if (id == IDOK || id == IDCANCEL) { EndDialog(hwnd, id); return TRUE; }
        break;
    }
    }
    return FALSE;
}
void card_organize_tags(HWND owner)
{
    const auto fail = [&](const wchar_t* key, const wchar_t* text) { MessageBoxW(owner, tcard_text(key, text), L"TCard", MB_OK | MB_ICONERROR); };
    if (!card_settle_tags()) { fail(L"tags.unavailable", L"Tags could not be read. Nothing was changed."); return; }
    TagOrganize state; state.work = g_tags; state.stamp = tcard_tags::Stamp(g_tags);
    for (size_t i = 0; i < g_cards.size(); ++i) state.order.push_back(i);
    std::stable_sort(state.order.begin(), state.order.end(), [](size_t a, size_t b) { return CompareStringOrdinal(g_cards[a].title.c_str(), -1, g_cards[b].title.c_str(), -1, TRUE) == CSTR_LESS_THAN; });
    if (card_open_dialog(owner, 352, 202, card_organize_proc, reinterpret_cast<LPARAM>(&state)) != IDOK || !state.changed) return;
    if (!card_settle_tags()) { fail(L"tags.unavailable", L"Tags could not be read. Nothing was changed."); return; }
    auto next = g_tags; tcard_tags::Merge(next, state.work);
    if (!(next == g_tags)) {
        if (!tcard_tags::Save(g_file_path, next)) { fail(L"tags.save_failed", L"Tags could not be saved. Nothing was changed."); return; }
        g_tags = std::move(next);
    }
    // A filter on a tag that no longer exists would only hide everything.
    const auto rows = card_collect_tags();
    g_tag_filter.erase(std::remove_if(g_tag_filter.begin(), g_tag_filter.end(), [&](const std::wstring& key) { return key != kTagNone && std::none_of(rows.begin(), rows.end(), [&](const TagRow& row) { return row.key == key; }); }), g_tag_filter.end());
    card_show_filter();
}
// Browser access: the tags in use, the tags of each listed note, and which notes a wanted tag covers. Nothing is changed.
tcard_portal::Status card_web_tags(std::string_view request, std::string& response)
{
    using namespace tcard_portal;
    Reader reader{ request }; std::string wanted; std::wstring wide;
    if (!reader.Text(wanted, kTagLimit) || !reader.End()) return Status::Invalid;
    if (!g_tags_ready) return Status::Missing;
    const auto filter = card_web_text(wanted, wide, true) ? tcard_tags::Normalize(wide) : std::wstring();
    const auto key = tcard_tags::Key(filter);
    // "/" can never be a tag name; it asks for the notes without tags, which are the ones this answer does not list.
    Writer writer; writer.Text(wanted == "/" ? std::string("/") : Utf8(filter));
    const auto rows = card_collect_tags();
    writer.Number(rows.size());
    for (const auto& row : rows) { writer.Text(Utf8(row.name)); writer.Number(row.count); }
    Writer notes; uint64_t count = 0;
    for (const auto& card : g_cards) {
        const auto names = tcard_tags::Names(g_tags, card.id); if (names.empty()) continue;
        Summary row; if (!card_web_summary(card, row)) continue;
        std::wstring line; for (const auto& name : names) { if (!line.empty()) line += L'\n'; line += name; }
        notes.Text(row.id); notes.Text(Utf8(line)); notes.Number(!key.empty() && tcard_tags::Has(g_tags, card.id, key) ? 1 : 0); ++count;
    }
    writer.Number(count); writer.bytes += notes.bytes;
    response = std::move(writer.bytes); return Status::Okay;
}
// Browser access, edit mode: the difference between the tags the page showed and the tags typed there, applied to one note.
tcard_portal::Status card_web_retag(std::string_view request, std::string& response)
{
    using namespace tcard_portal;
    Reader reader{ request }; std::string wanted, shownBytes, typedBytes; std::wstring shown, typed;
    if (!reader.Text(wanted, kIdLimit) || !reader.Text(shownBytes, kTagLineLimit) || !reader.Text(typedBytes, kTagLineLimit) || !reader.End() ||
        !card_web_text(shownBytes, shown, false) || !card_web_text(typedBytes, typed, true)) return Status::Invalid;
    std::wstring id;
    for (const auto& card : g_cards) { Summary row; if (card_web_summary(card, row) && row.id == wanted) { id = card.id; break; } }
    if (id.empty()) return Status::Missing;
    shown.erase(std::remove(shown.begin(), shown.end(), L'\r'), shown.end());
    if (!card_check_tags(typed)) return Status::Invalid;
    if (!card_settle_tags()) return Status::Store;
    std::map<std::wstring, std::wstring> before, after;
    for (size_t start = 0; start <= shown.size();) {
        const auto end = shown.find(L'\n', start); const auto name = tcard_tags::Normalize(tcard_tags::Trim(shown.substr(start, end == std::wstring::npos ? end : end - start)));
        if (!name.empty()) before.emplace(tcard_tags::Key(name), name);
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    for (const auto& name : tcard_tags::Split(typed)) after.emplace(tcard_tags::Key(name), name);
    auto next = g_tags; const auto stamp = tcard_tags::Stamp(next);
    for (const auto& [key, name] : before) if (!after.contains(key)) tcard_tags::Set(next, id, name, false, stamp);
    for (const auto& [key, name] : after) if (!before.contains(key) && !tcard_tags::Set(next, id, name, true, stamp)) return Status::Invalid;
    if (!(next == g_tags)) {
        if (!tcard_tags::Save(g_file_path, next)) return Status::Store;
        g_tags = std::move(next); fill_list(); refresh_preview();
    }
    Writer writer; writer.Text(wanted); response = std::move(writer.bytes); return Status::Okay;
}
