#pragma once
// Find in a shown note. Marks every place a term occurs in a RichEdit control and steps through them, with a small
// bar (text field, count, previous/next, close) laid over the control's bottom right corner.
// Display only: a read view gets background colours on its shown document, an editor gets the place selected.
// The note itself is never changed by any of this.
#include <windows.h>
#include <richedit.h>
#include <commctrl.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace tcard_find {
inline constexpr COLORREF kHit = RGB(255, 208, 92), kCurrent = RGB(255, 150, 50);
// Colouring costs a layout pass per place in a long document: it stops after this many places or this much time.
// Places beyond that are still counted and stepped through (the current one is always coloured).
inline constexpr size_t kPaintLimit = 300;
inline constexpr ULONGLONG kPaintBudgetMs = 250;
inline constexpr UINT_PTR kStateId = 0x54434644, kFieldId = 0x54434645;
inline constexpr int kField = 1, kCount = 2, kPrevious = 3, kNext = 4, kClose = 5;
inline const wchar_t* const kBarClass = L"TCardFindBar";

struct State { std::wstring term; std::vector<CHARRANGE> hits; int current = -1; bool paint = false; size_t painted = 0; };
// Sent to the bar's parent: the bar was closed (wParam: the control it searched) / the control was scrolled by a step.
inline UINT closed_message() { static const UINT value = RegisterWindowMessageW(L"TCardFindClosed"); return value; }
inline UINT moved_message() { static const UINT value = RegisterWindowMessageW(L"TCardFindMoved"); return value; }

inline LRESULT CALLBACK state_proc(HWND control, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    if (message == WM_NCDESTROY) { RemoveWindowSubclass(control, state_proc, id); delete reinterpret_cast<State*>(data); }
    return DefSubclassProc(control, message, wp, lp);
}
inline State* state(HWND control, bool create)
{
    DWORD_PTR value = 0;
    if (GetWindowSubclass(control, state_proc, kStateId, &value)) return reinterpret_cast<State*>(value);
    if (!create || !control) return nullptr;
    auto* made = new State;
    if (!SetWindowSubclass(control, state_proc, kStateId, reinterpret_cast<DWORD_PTR>(made))) { delete made; return nullptr; }
    return made;
}
inline std::wstring raw_text(HWND control)
{
    GETTEXTLENGTHEX length{GTL_NUMCHARS | GTL_PRECISE, 1200};
    const auto count = SendMessageW(control, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&length), 0);
    std::wstring value(static_cast<size_t>((std::max)(LRESULT(0), count)) + 1, L'\0');
    GETTEXTEX get{static_cast<DWORD>(value.size() * sizeof(wchar_t)), GT_RAWTEXT, 1200, nullptr, nullptr};
    const auto copied = SendMessageW(control, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&get), reinterpret_cast<LPARAM>(value.data()));
    value.resize(static_cast<size_t>((std::max)(LRESULT(0), copied))); return value;
}
inline void fold(std::wstring& value) { for (auto& c : value) c = static_cast<wchar_t>(towlower(c)); }
// Every place the term occurs, upper and lower case alike (the same rule as the list search).
// The target of a link is part of the control's text but is not shown: places inside one are left out.
inline std::vector<CHARRANGE> search(HWND control, const std::wstring& term)
{
    std::vector<CHARRANGE> hits;
    if (term.empty() || term.find_first_of(L"\r\n") != std::wstring::npos) return hits;
    auto text = raw_text(control); auto key = term; fold(text); fold(key);
    std::vector<std::pair<size_t, size_t>> unseen;
    const std::wstring opener = L"hyperlink \"";
    for (size_t at = 0; (at = text.find(opener, at)) != std::wstring::npos;) {
        const auto close = text.find(L'"', at + opener.size());
        const auto end = close == std::wstring::npos ? text.size() : close + 1;
        unseen.push_back({at, end}); at = end;
    }
    size_t zone = 0;
    for (size_t at = 0; (at = text.find(key, at)) != std::wstring::npos; at += key.size()) {
        while (zone < unseen.size() && unseen[zone].second <= at) ++zone;
        if (zone < unseen.size() && unseen[zone].first < at + key.size()) continue;
        hits.push_back({static_cast<LONG>(at), static_cast<LONG>(at + key.size())});
    }
    return hits;
}
// Formatting changes without a visible step, a moved selection or scroll position, or change notifications.
struct Quiet {
    HWND control; CHARRANGE selection{}; POINT scroll{}; bool readonly = false, redraw = false; LRESULT mask = 0;
    explicit Quiet(HWND target) : control(target)
    {
        SendMessageW(control, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
        SendMessageW(control, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
        const auto style = GetWindowLongPtrW(control, GWL_STYLE);
        readonly = (style & ES_READONLY) != 0; redraw = (style & WS_VISIBLE) != 0;
        mask = SendMessageW(control, EM_SETEVENTMASK, 0, 0);
        if (redraw) SendMessageW(control, WM_SETREDRAW, FALSE, 0);
        if (readonly) SendMessageW(control, EM_SETREADONLY, FALSE, 0);
    }
    ~Quiet()
    {
        SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&selection));
        SendMessageW(control, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
        if (readonly) SendMessageW(control, EM_SETREADONLY, TRUE, 0);
        SendMessageW(control, EM_SETEVENTMASK, 0, mask);
        if (redraw) { SendMessageW(control, WM_SETREDRAW, TRUE, 0); RedrawWindow(control, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME); }
    }
    Quiet(const Quiet&) = delete; Quiet& operator=(const Quiet&) = delete;
};
inline void tint(HWND control, const CHARRANGE& range, COLORREF color, bool automatic)
{
    CHARFORMAT2W format{}; format.cbSize = sizeof(format); format.dwMask = CFM_BACKCOLOR;
    format.dwEffects = automatic ? CFE_AUTOBACKCOLOR : 0; format.crBackColor = color;
    SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
    SendMessageW(control, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
}
// Sets the term for a control. fresh: the control's document was just built again, so earlier colours are already gone.
inline void mark(HWND control, const std::wstring& term, bool paint, bool fresh)
{
    auto* found = state(control, !term.empty());
    if (!found) return;
    if (!fresh && found->paint && !found->hits.empty()) {
        Quiet quiet(control);
        for (size_t i = 0; i < found->painted && i < found->hits.size(); ++i) tint(control, found->hits[i], 0, true);
        if (found->current >= 0 && static_cast<size_t>(found->current) >= found->painted) tint(control, found->hits[static_cast<size_t>(found->current)], 0, true);
    }
    found->term = term; found->paint = paint; found->current = -1; found->painted = 0; found->hits = search(control, term);
    if (paint && !found->hits.empty()) {
        Quiet quiet(control); const auto started = GetTickCount64();
        while (found->painted < found->hits.size() && found->painted < kPaintLimit && GetTickCount64() - started < kPaintBudgetMs)
            tint(control, found->hits[found->painted++], kHit, false);
    }
}
inline size_t count(HWND control) { const auto* found = state(control, false); return found ? found->hits.size() : 0; }
inline int current(HWND control) { const auto* found = state(control, false); return found ? found->current : -1; }
inline int covered(HWND control);
// Scrolls a place into view when it is outside (or under the bar), leaving it about a third down the control.
inline void reveal(HWND control, LONG at)
{
    const LONG line = static_cast<LONG>(SendMessageW(control, EM_EXLINEFROMCHAR, 0, at));
    const LONG first = static_cast<LONG>(SendMessageW(control, EM_GETFIRSTVISIBLELINE, 0, 0));
    RECT box{}; GetClientRect(control, &box); POINTL low{4, (std::max)(0L, box.bottom - 4 - covered(control))};
    const LONG last = static_cast<LONG>(SendMessageW(control, EM_EXLINEFROMCHAR, 0, SendMessageW(control, EM_CHARFROMPOS, 0, reinterpret_cast<LPARAM>(&low))));
    if (line < first || line >= last) SendMessageW(control, EM_LINESCROLL, 0, line - first - (std::max)(1L, (last - first) / 3));
}
// direction: +1 next, -1 previous, 0 the first place. Wraps around.
inline bool step(HWND control, int direction)
{
    auto* found = state(control, false);
    if (!found || found->hits.empty()) return false;
    const int total = static_cast<int>(found->hits.size()), previous = found->current;
    found->current = direction == 0 ? 0 : previous < 0 ? (direction > 0 ? 0 : total - 1) : (previous + direction + total) % total;
    const auto& hit = found->hits[static_cast<size_t>(found->current)];
    if (found->paint) {
        Quiet quiet(control);
        if (previous >= 0 && previous != found->current) tint(control, found->hits[static_cast<size_t>(previous)], kHit, static_cast<size_t>(previous) >= found->painted);
        tint(control, hit, kCurrent, false);
    } else {
        SendMessageW(control, EM_HIDESELECTION, FALSE, 0);
        SendMessageW(control, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&hit));
    }
    reveal(control, hit.cpMin);
    return true;
}

struct Bar { HWND target = nullptr, field = nullptr, label = nullptr; bool paint = true, loading = false; HFONT font = nullptr, icons = nullptr; std::wstring cue; };
inline HWND bar(HWND parent) { return parent ? FindWindowExW(parent, nullptr, kBarClass, nullptr) : nullptr; }
inline Bar* bar_data(HWND window) { return window ? reinterpret_cast<Bar*>(GetWindowLongPtrW(window, GWLP_USERDATA)) : nullptr; }
inline bool active(HWND parent) { return bar(parent) != nullptr; }
// Height of the control's bottom part that the bar lies over.
inline int covered(HWND control)
{
    HWND window = bar(GetParent(control)); const auto* data = bar_data(window);
    if (!data || data->target != control) return 0;
    RECT box{}; GetWindowRect(window, &box); return static_cast<int>(box.bottom - box.top) + 4;
}
inline int bar_px(HWND window, int value) { return MulDiv(value, static_cast<int>(GetDpiForWindow(window)), 96); }
inline std::wstring field_text(HWND field)
{
    const int length = GetWindowTextLengthW(field); if (length <= 0) return {};
    std::wstring value(static_cast<size_t>(length) + 1, L'\0'); value.resize(static_cast<size_t>(GetWindowTextW(field, value.data(), length + 1))); return value;
}
inline std::wstring term(HWND parent) { const auto* data = bar_data(bar(parent)); return data ? field_text(data->field) : std::wstring(); }
inline void bar_count(HWND window)
{
    const auto* data = bar_data(window); if (!data) return;
    const auto total = count(data->target); const auto text = field_text(data->field);
    const std::wstring shown = text.empty() ? L"" : std::to_wstring(total ? current(data->target) + 1 : 0) + L"/" + std::to_wstring(total);
    SetWindowTextW(data->label, shown.c_str());
}
inline void bar_step(HWND window, int direction)
{
    const auto* data = bar_data(window); if (!data) return;
    if (step(data->target, direction)) SendMessageW(GetParent(window), moved_message(), reinterpret_cast<WPARAM>(data->target), 0);
    bar_count(window);
}
// Applies the field's text to the control. fresh: the control's document was built again meanwhile.
inline void bar_apply(HWND window, bool fresh, bool jump)
{
    const auto* data = bar_data(window); if (!data) return;
    mark(data->target, field_text(data->field), data->paint, fresh);
    if (jump) bar_step(window, 0); else bar_count(window);
}
inline void refresh(HWND parent, bool fresh) { if (HWND window = bar(parent)) bar_apply(window, fresh, false); }
inline HWND target(HWND parent) { const auto* data = bar_data(bar(parent)); return data ? data->target : nullptr; }
inline void place(HWND parent)
{
    HWND window = bar(parent); const auto* data = bar_data(window); if (!data || !data->target) return;
    RECT area{}; GetWindowRect(data->target, &area); MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&area), 2);
    const int height = bar_px(window, 30), width = (std::min)(bar_px(window, 300), (std::max)(bar_px(window, 120), static_cast<int>(area.right - area.left) - bar_px(window, 28)));
    SetWindowPos(window, HWND_TOP, area.right - width - bar_px(window, 22), area.bottom - height - bar_px(window, 2), width, height, SWP_NOACTIVATE);
}
// An open bar follows the control that is shown now (a note window changes between its read view and its editor).
inline void retarget(HWND parent, HWND control, bool paint)
{
    HWND window = bar(parent); auto* data = bar_data(window); if (!data || !control) return;
    if (data->target != control || data->paint != paint) {
        mark(data->target, L"", data->paint, false); data->target = control; data->paint = paint;
        SetWindowLongPtrW(control, GWL_STYLE, GetWindowLongPtrW(control, GWL_STYLE) | WS_CLIPSIBLINGS);
        bar_apply(window, false, false);
    }
    place(parent);
}
inline void close(HWND parent)
{
    HWND window = bar(parent); const auto* data = bar_data(window); if (!data) return;
    const HWND target = data->target;
    mark(target, L"", data->paint, false);
    DestroyWindow(window);
    if (target && IsWindowVisible(target)) SetFocus(target);
    SendMessageW(parent, closed_message(), reinterpret_cast<WPARAM>(target), 0);
}
inline LRESULT CALLBACK field_proc(HWND field, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR)
{
    const HWND window = GetParent(field);
    if (message == WM_NCDESTROY) RemoveWindowSubclass(field, field_proc, id);
    // The owner's dialog key handling would otherwise take Enter and Esc.
    if (message == WM_GETDLGCODE) return DefSubclassProc(field, message, wp, lp) | DLGC_WANTALLKEYS;
    if (message == WM_KEYDOWN) {
        if (wp == VK_RETURN || wp == VK_F3) { bar_step(window, (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1); return 0; }
        if (wp == VK_ESCAPE) { close(GetParent(window)); return 0; }
    }
    if (message == WM_CHAR && (wp == L'\r' || wp == L'\n' || wp == 27 || wp == 6)) return 0;
    return DefSubclassProc(field, message, wp, lp);
}
inline LRESULT CALLBACK bar_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    auto* data = bar_data(window);
    switch (message) {
    case WM_NCCREATE:
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        break;
    case WM_CREATE: {
        data = bar_data(window); const auto instance = reinterpret_cast<CREATESTRUCTW*>(lp)->hInstance;
        const auto make = [&](const wchar_t* kind, const wchar_t* text, DWORD style, int id) {
            HWND child = CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
            if (child && data->font) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(data->font), FALSE);
            return child;
        };
        data->field = make(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, kField);
        data->label = make(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE, kCount);
        // Thin symbols drawn without a button frame (Segoe MDL2 Assets: chevron up, chevron down, cancel).
        data->icons = CreateFontW(-bar_px(window, 10), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe MDL2 Assets");
        make(L"BUTTON", L"\uE70E", BS_OWNERDRAW, kPrevious); make(L"BUTTON", L"\uE70D", BS_OWNERDRAW, kNext); make(L"BUTTON", L"\uE711", BS_OWNERDRAW, kClose);
        if (data->field) {
            SetWindowSubclass(data->field, field_proc, kFieldId, 0);
            SendMessageW(data->field, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(data->cue.c_str()));
            SendMessageW(data->field, EM_SETLIMITTEXT, 200, 0);
        }
        return 0;
    }
    case WM_SIZE: {
        if (!data) break;
        RECT box{}; GetClientRect(window, &box); const int pad = bar_px(window, 4), button = box.bottom - pad * 2, label = bar_px(window, 52);
        SetWindowRgn(window, CreateRoundRectRgn(0, 0, box.right + 1, box.bottom + 1, bar_px(window, 10), bar_px(window, 10)), TRUE);
        int right = box.right - pad;
        for (const int id : {kClose, kNext, kPrevious}) { right -= button; SetWindowPos(GetDlgItem(window, id), nullptr, right, pad, button, button, SWP_NOZORDER | SWP_NOACTIVATE); right -= bar_px(window, 2); }
        right -= label; SetWindowPos(data->label, nullptr, right, pad, label, button, SWP_NOZORDER | SWP_NOACTIVATE);
        SetWindowPos(data->field, nullptr, pad + bar_px(window, 6), pad + bar_px(window, 3), (std::max)(20, right - pad * 2 - bar_px(window, 6)), button - bar_px(window, 5), SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_COMMAND:
        if (!data) break;
        if (LOWORD(wp) == kField && HIWORD(wp) == EN_CHANGE) { if (!data->loading) bar_apply(window, false, true); }
        else if (LOWORD(wp) == kPrevious) bar_step(window, -1);
        else if (LOWORD(wp) == kNext) bar_step(window, 1);
        else if (LOWORD(wp) == kClose) close(GetParent(window));
        return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT:
        SetBkColor(reinterpret_cast<HDC>(wp), RGB(255, 255, 255)); SetTextColor(reinterpret_cast<HDC>(wp), message == WM_CTLCOLORSTATIC ? RGB(120, 120, 120) : RGB(37, 37, 37));
        return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        if (item.CtlType != ODT_BUTTON || !data) break;
        SetDCBrushColor(item.hDC, (item.itemState & ODS_SELECTED) ? RGB(225, 225, 225) : RGB(255, 255, 255));
        FillRect(item.hDC, &item.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        wchar_t glyph[4]{}; GetWindowTextW(item.hwndItem, glyph, 4);
        const HGDIOBJ old = SelectObject(item.hDC, data->icons ? data->icons : data->font);
        SetBkMode(item.hDC, TRANSPARENT); SetTextColor(item.hDC, RGB(30, 30, 30));
        RECT box = item.rcItem; DrawTextW(item.hDC, glyph, -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item.hDC, old);
        return TRUE;
    }
    case WM_ERASEBKGND: {
        RECT box{}; GetClientRect(window, &box); const HDC dc = reinterpret_cast<HDC>(wp);
        FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(176, 173, 164));
        const HGDIOBJ oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, 0, 0, box.right, box.bottom, bar_px(window, 10), bar_px(window, 10));
        SelectObject(dc, oldBrush); SelectObject(dc, oldPen); DeleteObject(pen);
        return 1;
    }
    case WM_NCDESTROY:
        SetWindowLongPtrW(window, GWLP_USERDATA, 0); if (data && data->icons) DeleteObject(data->icons); delete data;
        break;
    }
    return DefWindowProcW(window, message, wp, lp);
}
// Shows the bar for a control (or moves an open bar to it) with the text field focused.
// paint: colour the places (read views); otherwise the current place is selected (editors).
inline HWND open(HWND parent, HWND target, const std::wstring& initial, bool paint, HFONT font, const wchar_t* cue)
{
    if (!parent || !target) return nullptr;
    HWND window = bar(parent); auto* data = bar_data(window);
    if (!window) {
        const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE));
        WNDCLASSEXW kind{}; kind.cbSize = sizeof(kind); kind.lpfnWndProc = bar_proc; kind.hInstance = instance; kind.lpszClassName = kBarClass;
        kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&kind); // Already registered on a second use: the existing class is the same one.
        data = new Bar; data->target = target; data->paint = paint; data->font = font; data->cue = cue ? cue : L"";
        window = CreateWindowExW(0, kBarClass, L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 10, 10, parent, nullptr, instance, data);
        if (!window) { delete data; return nullptr; }
    } else if (data->target != target || data->paint != paint) {
        mark(data->target, L"", data->paint, false); data->target = target; data->paint = paint;
    }
    // The control must not draw over the bar lying on top of it.
    SetWindowLongPtrW(target, GWL_STYLE, GetWindowLongPtrW(target, GWL_STYLE) | WS_CLIPSIBLINGS);
    place(parent); ShowWindow(window, SW_SHOWNA);
    if (!initial.empty()) { data->loading = true; SetWindowTextW(data->field, initial.c_str()); data->loading = false; }
    bar_apply(window, false, true);
    SetFocus(data->field); SendMessageW(data->field, EM_SETSEL, 0, -1);
    return window;
}
}
