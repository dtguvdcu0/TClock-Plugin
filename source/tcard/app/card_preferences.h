#pragma once

constexpr int kSortField = 1201;
constexpr int kGlobalSettings = 1202;
int g_sort_field = 1;
bool g_sort_descending = true;

void fill_list();
void refresh_preview();
void update_open_card();

std::wstring preferences_path() { return module_dir() + L"\\TCard.ini"; }

// Settings dialogs use the v6 common-control look only while they are open; other TCard windows keep their classes.
// Resource 3 (RT_MANIFEST) in tcard.rc declares the Common Controls 6 dependency.
struct SettingsTheme {
    HANDLE context=INVALID_HANDLE_VALUE;ULONG_PTR cookie=0;bool active=false;
    SettingsTheme()
    {
        std::vector<wchar_t> path(32768);
        const auto length=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        if(!length||length>=path.size())return;
        ACTCTXW request{};request.cbSize=sizeof(request);request.dwFlags=ACTCTX_FLAG_HMODULE_VALID|ACTCTX_FLAG_RESOURCE_NAME_VALID;
        request.lpSource=path.data();request.hModule=GetModuleHandleW(nullptr);request.lpResourceName=MAKEINTRESOURCEW(3);
        context=CreateActCtxW(&request);if(context==INVALID_HANDLE_VALUE)return;
        active=ActivateActCtx(context,&cookie)!=FALSE;
        if(active){INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);}
    }
    ~SettingsTheme(){if(active)DeactivateActCtx(0,cookie);if(context!=INVALID_HANDLE_VALUE)ReleaseActCtx(context);}
    SettingsTheme(const SettingsTheme&)=delete;SettingsTheme& operator=(const SettingsTheme&)=delete;
};
constexpr COLORREF kSettingsNote=RGB(95,95,95);
constexpr COLORREF kSettingsError=RGB(196,43,28);

#include "card_sync_settings.h"

void create_sort(HWND hwnd)
{
    const auto ini = preferences_path();
    const auto limit=GetPrivateProfileIntW(L"TCard",L"HistoryLimit",0,ini.c_str());
    g_history_limit=limit<=10000?limit:0;
    HWND settings=CreateWindowExW(0,L"BUTTON",tcard_text(L"settings.global",L"Global settings"),
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,148,32,hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kGlobalSettings)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(settings,WM_SETFONT,reinterpret_cast<WPARAM>(g_ui_font),TRUE);
    SetWindowSubclass(settings,tcard_ui::button_proc,1,0);
    g_sort_field = (std::min)(2, static_cast<int>(GetPrivateProfileIntW(L"TCard", L"SortField", 1, ini.c_str())));
    if (g_sort_field < 0) g_sort_field = 1;
    g_sort_descending = GetPrivateProfileIntW(L"TCard", L"SortDescending", 1, ini.c_str()) != 0;
    HWND sort = CreateWindowExW(0, L"BUTTON", L"Sort", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 96, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSortField)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(sort, WM_SETFONT, reinterpret_cast<WPARAM>(g_ui_font), TRUE);
    SetWindowSubclass(sort, tcard_ui::button_proc, 1, 0);
}

// The note selected last in the list, selected again at the next start. Only its id is kept, never content.
// Written when the selection changes, because the host may end TCard without a normal close.
// Contract boundary: TCard.ini is read and written with the Profile API like every other [TCard] key; only ids made of
// printable ASCII are stored, so the file's encoding cannot alter the value. Other ids are simply not remembered.
std::wstring g_last_note;
std::wstring card_recall_note()
{
    wchar_t value[128]{};GetPrivateProfileStringW(L"TCard",L"LastNote",L"",value,ARRAYSIZE(value),preferences_path().c_str());return value;
}
// Width of the list column, which the user can widen by dragging its edge; never narrower than the built-in width.
constexpr int kListWidthMin = 288;
int card_recall_split()
{
    // Contract boundary: TCard's own TCard.ini, a number written only by card_remember_split below.
    return std::clamp(static_cast<int>(GetPrivateProfileIntW(L"TCard",L"ListWidth",kListWidthMin,preferences_path().c_str())),kListWidthMin,4000);
}
void card_remember_split(int width)
{
    // Contract boundary: TCard's own TCard.ini in that file's existing encoding; the value is decimal digits.
    WritePrivateProfileStringW(L"TCard",L"ListWidth",std::to_wstring(width).c_str(),preferences_path().c_str());
}
void card_remember_note(const std::wstring& id)
{
    if(id.empty()||id==g_last_note||id.size()>120||!std::all_of(id.begin(),id.end(),[](wchar_t c){return c>0x20&&c<0x7f;}))return;
    if(WritePrivateProfileStringW(L"TCard",L"LastNote",id.c_str(),preferences_path().c_str()))g_last_note=id;
}

void apply_sort(int field, bool descending)
{
    if (!WritePrivateProfileStringW(L"TCard", L"SortField", std::to_wstring(field).c_str(), preferences_path().c_str()) ||
        !WritePrivateProfileStringW(L"TCard", L"SortDescending", descending ? L"1" : L"0", preferences_path().c_str())) {
        MessageBoxW(g_main, L"Could not save sort settings.", L"TCard", MB_OK | MB_ICONERROR);
        return;
    }
    g_sort_field = field; g_sort_descending = descending;
    fill_list(); refresh_preview();
}

void show_sort()
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const std::wstring fields[] = {tcard_lang::text(L"sort.created",L"Date created"),tcard_lang::text(L"sort.modified",L"Date modified"),tcard_lang::text(L"sort.title",L"Title")};
    for (int field = 0; field < 3; ++field) {
        HMENU child = CreatePopupMenu();
        if (!child) { DestroyMenu(menu); return; }
        for (int direction = 0; direction < 2; ++direction) {
            const wchar_t* label = field == 2 ? (direction ? tcard_text(L"sort.ztoa",L"Z to A") : tcard_text(L"sort.atoz",L"A to Z")) :
                (direction ? tcard_text(L"sort.newest",L"Newest first") : tcard_text(L"sort.oldest",L"Oldest first"));
            AppendMenuW(child, MF_STRING, 1400 + field * 2 + direction, label);
        }
        if (field == g_sort_field) CheckMenuRadioItem(child, 0, 1, g_sort_descending ? 1 : 0, MF_BYPOSITION);
        if (!AppendMenuW(menu, MF_POPUP | (field == g_sort_field ? MF_CHECKED : 0), reinterpret_cast<UINT_PTR>(child), fields[field].c_str())) {
            DestroyMenu(child); DestroyMenu(menu); return;
        }
    }
    RECT anchor{};
    GetWindowRect(GetDlgItem(g_main, kSortField), &anchor);
    TPMPARAMS placement{}; placement.cbSize = sizeof(placement); placement.rcExclude = anchor;
    const UINT command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_BOTTOMALIGN,
        anchor.left, anchor.top, g_main, &placement);
    DestroyMenu(menu);
    if (command >= 1400 && command < 1406) apply_sort(static_cast<int>((command - 1400) / 2), (command - 1400) % 2 != 0);
}

// markFamily / markSize: the Markdown defaults; empty removes the key, which means the common default.
bool card_save_settings(const std::wstring& family,const std::wstring& size,const std::wstring& markFamily,const std::wstring& markSize,const std::wstring& color,unsigned history,const wchar_t* language)
{
    const auto path=preferences_path();
    std::vector<wchar_t> section(32768);
    const auto length=GetPrivateProfileSectionW(L"TCard",section.data(),static_cast<DWORD>(section.size()),path.c_str());
    if(length>=section.size()-2)return false;
    std::wstring values;
    for(const wchar_t* entry=section.data();*entry;entry+=wcslen(entry)+1){
        if(_wcsnicmp(entry,L"DefaultFontFamily=",18)==0||_wcsnicmp(entry,L"DefaultFontSize=",16)==0||_wcsnicmp(entry,L"DefaultColor=",13)==0||
            _wcsnicmp(entry,L"HistoryLimit=",13)==0||_wcsnicmp(entry,L"Language=",9)==0||
            _wcsnicmp(entry,L"MarkdownFontFamily=",19)==0||_wcsnicmp(entry,L"MarkdownFontSize=",17)==0)continue;
        values.append(entry);values.push_back(L'\0');
    }
    values+=L"DefaultFontFamily="+family;values.push_back(L'\0');
    values+=L"DefaultFontSize="+size;values.push_back(L'\0');
    if(!markFamily.empty()){values+=L"MarkdownFontFamily="+markFamily;values.push_back(L'\0');}
    if(!markSize.empty()){values+=L"MarkdownFontSize="+markSize;values.push_back(L'\0');}
    values+=L"DefaultColor="+color;values.push_back(L'\0');
    values+=L"HistoryLimit="+std::to_wstring(history);values.push_back(L'\0');
    values+=std::wstring(L"Language=")+language;values.push_back(L'\0');values.push_back(L'\0');
    return WritePrivateProfileSectionW(L"TCard",values.c_str(),path.c_str())!=FALSE;
}

void card_draw_color(const DRAWITEMSTRUCT& item)
{
    if(item.itemID==static_cast<UINT>(-1)||item.itemData>=std::size(kColorChoices))return;
    const auto& choice=kColorChoices[item.itemData];const HDC dc=item.hDC;const UINT dpi=GetDpiForWindow(item.hwndItem);
    const bool selected=(item.itemState&ODS_SELECTED)!=0;
    SetDCBrushColor(dc,GetSysColor(selected?COLOR_HIGHLIGHT:COLOR_WINDOW));FillRect(dc,&item.rcItem,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const int pad=tcard_ui::dip_to_px(4,dpi),inset=tcard_ui::dip_to_px(3,dpi),width=tcard_ui::dip_to_px(20,dpi);
    RECT swatch{item.rcItem.left+pad,item.rcItem.top+inset,item.rcItem.left+pad+width,item.rcItem.bottom-inset};
    SetDCBrushColor(dc,choice.color);FillRect(dc,&swatch,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc,RGB(150,150,150));FrameRect(dc,&swatch,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    RECT text=item.rcItem;text.left=swatch.right+pad*2;
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT));
    DrawTextW(dc,tcard_color_name(choice.id),-1,&text,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    if((item.itemState&ODS_FOCUS)&&!(item.itemState&ODS_NOFOCUSRECT))DrawFocusRect(dc,&item.rcItem);
}
INT_PTR CALLBACK card_settings_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(message==WM_MEASUREITEM&&lp&&reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->CtlID==1616){
        auto& measure=*reinterpret_cast<MEASUREITEMSTRUCT*>(lp);HDC dc=GetDC(hwnd);TEXTMETRICW metrics{};
        const auto font=reinterpret_cast<HFONT>(SendMessageW(hwnd,WM_GETFONT,0,0));const auto old=dc&&font?SelectObject(dc,font):nullptr;
        if(dc&&GetTextMetricsW(dc,&metrics))measure.itemHeight=static_cast<UINT>(metrics.tmHeight+2);
        if(old)SelectObject(dc,old);if(dc)ReleaseDC(hwnd,dc);SetWindowLongPtrW(hwnd,DWLP_MSGRESULT,TRUE);return TRUE;
    }
    if(message==WM_DRAWITEM&&lp&&reinterpret_cast<const DRAWITEMSTRUCT*>(lp)->CtlID==1616){card_draw_color(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));return TRUE;}
    if(message==WM_CTLCOLORSTATIC){
        const INT_PTR brush=tcard_ui::paint_settings(hwnd,message,wp,lp);const int id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));
        if(id==1611||id==1612)SetTextColor(reinterpret_cast<HDC>(wp),kSettingsNote);
        else if(id==1607)SetTextColor(reinterpret_cast<HDC>(wp),kSettingsError);
        return brush;
    }
    if(const INT_PTR painted=tcard_ui::paint_settings(hwnd,message,wp,lp))return painted;
    if(message==WM_INITDIALOG){
        SetWindowTextW(hwnd,tcard_text(L"settings.global",L"Global settings"));
        const auto font=SendMessageW(hwnd,WM_GETFONT,0,0);
        auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int id,int x,int y,int width,int height){
            RECT rect{x,y,x+width,y+height};MapDialogRect(hwnd,&rect);
            HWND child=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,text,
                WS_CHILD|WS_VISIBLE|style,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,font,TRUE);return child;
        };
        // One label column (x 8) and one control column (x 92 to 262); rows keep a 16 DLU pitch.
        const HWND heading=control(L"STATIC",tcard_text(L"settings.card_defaults",L"Card defaults"),SS_NOPREFIX,1600,8,8,82,12);
        LOGFONTW face{};
        if(GetObjectW(reinterpret_cast<HFONT>(font),sizeof(face),&face)){
            face.lfWeight=FW_SEMIBOLD;if(HFONT bold=CreateFontIndirectW(&face)){SetPropW(hwnd,L"TCard.Heading",bold);SendMessageW(heading,WM_SETFONT,reinterpret_cast<WPARAM>(bold),TRUE);}
        }
        control(L"STATIC",tcard_text(L"settings.font_scope",L"Fonts also apply to notes following global settings"),SS_NOPREFIX|SS_ENDELLIPSIS,1611,92,8,170,12);
        control(L"STATIC",tcard_text(L"label.font",L"Font"),SS_CENTERIMAGE,1601,8,24,80,14);
        HWND family=control(L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_SORT,1602,92,24,116,160);
        control(L"STATIC",tcard_text(L"label.size",L"Size"),SS_CENTERIMAGE|SS_RIGHT,1603,210,24,26,14);
        HWND size=control(L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,1604,240,25,22,12);
        control(L"STATIC",tcard_text(L"settings.markdown_font",L"Markdown font"),SS_CENTERIMAGE,1623,8,40,80,14);
        HWND markFamily=control(L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_SORT,1624,92,40,116,160);
        control(L"STATIC",tcard_text(L"label.size",L"Size"),SS_CENTERIMAGE|SS_RIGHT,1625,210,40,26,14);
        HWND markSize=control(L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,1626,240,41,22,12);
        control(L"STATIC",tcard_text(L"settings.new_color",L"New note color"),SS_CENTERIMAGE,1615,8,56,80,14);
        HWND color=control(L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,1616,92,56,116,160);
        {
            const auto current=tcard_default_color();
            for(size_t i=0;i<std::size(kColorChoices);++i){
                const auto index=SendMessageW(color,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(tcard_color_name(kColorChoices[i].id)));
                if(index<0)continue;SendMessageW(color,CB_SETITEMDATA,index,static_cast<LPARAM>(i));
                if(current==kColorChoices[i].value)SendMessageW(color,CB_SETCURSEL,index,0);
            }
        }
        control(L"STATIC",tcard_text(L"settings.language",L"Language"),SS_CENTERIMAGE,1608,8,72,80,14);
        HWND language=control(L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST,1609,92,72,170,120);
        SendMessageW(language,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"\u65e5\u672c\u8a9e"));
        SendMessageW(language,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"English"));
        SendMessageW(language,CB_SETCURSEL,tcard_lang::g_code==L"ja"?0:1,0);
        control(L"STATIC",tcard_text(L"settings.history",L"History limit per note"),SS_CENTERIMAGE,1605,8,88,80,14);
        HWND history=control(L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST,1606,92,88,60,120);
        control(L"STATIC",tcard_text(L"settings.next_checkpoint",L"Applies at the next history save"),SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,1612,158,88,104,14);
        const auto stored=GetPrivateProfileIntW(L"TCard",L"HistoryLimit",0,preferences_path().c_str());
        const unsigned limit=stored<=10000?stored:0;
        const unsigned limits[]={10,20,50,100,200,500,1000,0};
        bool selected=false;
        auto addHistory=[&](unsigned value){
            const auto label=value?std::to_wstring(value)+L" "+tcard_text(L"settings.entries",L"entries"):
                std::wstring(tcard_text(L"settings.unlimited",L"Unlimited"));
            const auto index=SendMessageW(history,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if(index>=0){
                SendMessageW(history,CB_SETITEMDATA,index,value);
                if(value==limit){SendMessageW(history,CB_SETCURSEL,index,0);selected=true;}
            }
        };
        for(const auto value:limits)addHistory(value);
        if(!selected)addHistory(limit);
        const bool sync=g_sync_client.Available();
        if(sync){
            try{g_sync_client.Ready();}catch(...){/* The status line keeps the last known state. */}
            control(L"STATIC",tcard_text(L"settings.sync",L"Sync"),SS_CENTERIMAGE,1614,8,112,80,16);
            control(L"STATIC",card_sync_short().c_str(),SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,1613,92,112,104,16);
            control(L"BUTTON",(std::wstring(tcard_text(L"sync.settings",L"Sync settings"))+L"\u2026").c_str(),WS_TABSTOP|BS_PUSHBUTTON,1610,200,113,62,14);
        }
        int row=sync?136:112;
        if(card_web_available()){
            control(L"STATIC",tcard_text(L"settings.web",L"Browser"),SS_CENTERIMAGE,1617,8,row,80,16);
            control(L"STATIC",card_web_short().c_str(),SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,1618,92,row,104,16);
            control(L"BUTTON",(std::wstring(tcard_text(L"web.settings_button",L"Browser settings"))+L"\u2026").c_str(),WS_TABSTOP|BS_PUSHBUTTON,1619,200,row+1,62,14);
            row+=24;
        }
        control(L"STATIC",tcard_text(L"settings.master",L"Master password"),SS_CENTERIMAGE,1620,8,row,80,16);
        control(L"STATIC",card_master_short().c_str(),SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,1621,92,row,104,16);
        control(L"BUTTON",(std::wstring(tcard_text(L"master.settings_button",L"Set"))+L"\u2026").c_str(),WS_TABSTOP|BS_PUSHBUTTON,1622,200,row+1,62,14);
        row+=24;
        const int buttons=row;
        control(L"STATIC",L"",SS_NOPREFIX,1607,8,buttons,140,16);
        control(L"BUTTON",tcard_text(L"button.save",L"Save"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,154,buttons,52,16);
        control(L"BUTTON",tcard_text(L"button.cancel",L"Cancel"),WS_TABSTOP|BS_PUSHBUTTON,IDCANCEL,210,buttons,52,16);
        tcard::CardRecord defaults;tcard_apply_defaults(defaults);
        tcard_fonts::populate(family,hwnd);tcard_fonts::select(family,defaults.fontFamily);
        wchar_t points[32]{};swprintf_s(points,L"%g",defaults.fontSize);SetWindowTextW(size,points);
        SendMessageW(size,EM_SETLIMITTEXT,16,0);
        {   // Markdown defaults: the first entry and an empty size mean the common default above.
            // Contract boundary: read the way tcard_fonts::defaults() reads them (Profile API, TCard.ini in its own
            // encoding), so the dialog shows exactly the values the notes use.
            wchar_t name[256]{},value[64]{};
            GetPrivateProfileStringW(L"TCard",L"MarkdownFontFamily",L"",name,ARRAYSIZE(name),preferences_path().c_str());
            GetPrivateProfileStringW(L"TCard",L"MarkdownFontSize",L"",value,ARRAYSIZE(value),preferences_path().c_str());
            tcard_fonts::populate(markFamily,hwnd);
            const bool named=name[0]&&wcslen(name)<LF_FACESIZE;if(named)tcard_fonts::select(markFamily,name);
            const auto same=SendMessageW(markFamily,CB_INSERTSTRING,0,reinterpret_cast<LPARAM>(tcard_text(L"settings.same_font",L"Same as above")));
            if(same>=0){SendMessageW(markFamily,CB_SETITEMDATA,same,0x5443);if(!named)SendMessageW(markFamily,CB_SETCURSEL,same,0);}
            double parsed=0;if(tcard_ui::valid_size(value,parsed)){swprintf_s(value,L"%g",parsed);SetWindowTextW(markSize,value);}
            SendMessageW(markSize,EM_SETLIMITTEXT,16,0);
        }
        RECT owner{},rect{};GetWindowRect(g_main,&owner);GetWindowRect(hwnd,&rect);
        SetWindowPos(hwnd,nullptr,owner.left+(owner.right-owner.left-(rect.right-rect.left))/2,
            owner.top+(owner.bottom-owner.top-(rect.bottom-rect.top))/2,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        tcard_ui::prepare_settings(hwnd);
        return TRUE;
    }
    if(message==WM_DESTROY){if(auto bold=reinterpret_cast<HFONT>(RemovePropW(hwnd,L"TCard.Heading")))DeleteObject(bold);return FALSE;}
    if(message==WM_COMMAND){
        if(LOWORD(wp)==1610){card_show_sync(hwnd);SetDlgItemTextW(hwnd,1613,card_sync_short().c_str());return TRUE;}
        if(LOWORD(wp)==1619){card_show_web(hwnd);SetDlgItemTextW(hwnd,1618,card_web_short().c_str());return TRUE;}
        if(LOWORD(wp)==1622){card_show_master(hwnd);SetDlgItemTextW(hwnd,1621,card_master_short().c_str());return TRUE;}
        if(((LOWORD(wp)==1604||LOWORD(wp)==1626)&&HIWORD(wp)==EN_CHANGE)||
            ((LOWORD(wp)==1602||LOWORD(wp)==1606||LOWORD(wp)==1609||LOWORD(wp)==1616||LOWORD(wp)==1624)&&HIWORD(wp)==CBN_SELCHANGE))
            SetDlgItemTextW(hwnd,1607,L"");
        if(LOWORD(wp)==IDCANCEL){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(LOWORD(wp)==IDOK){
            wchar_t text[32]{};GetDlgItemTextW(hwnd,1604,text,ARRAYSIZE(text));double points=0;
            if(!tcard_ui::valid_size(text,points)){
                SetDlgItemTextW(hwnd,1607,tcard_text(L"message.font_size",L"Enter a font size from 8 to 48."));
                MessageBeep(MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd,1604));return TRUE;
            }
            const auto family=tcard_fonts::read(GetDlgItem(hwnd,1602));
            if(family.empty()||family.size()>=LF_FACESIZE)return TRUE;
            swprintf_s(text,L"%g",points);
            wchar_t markText[32]{};GetDlgItemTextW(hwnd,1626,markText,ARRAYSIZE(markText));
            std::wstring markSize(markText);
            if(markSize.find_first_not_of(L" \t")==markSize.npos)markSize.clear();
            else{
                double markPoints=0;
                if(!tcard_ui::valid_size(markText,markPoints)){
                    SetDlgItemTextW(hwnd,1607,tcard_text(L"message.font_size",L"Enter a font size from 8 to 48."));
                    MessageBeep(MB_ICONWARNING);SetFocus(GetDlgItem(hwnd,1626));return TRUE;
                }
                swprintf_s(markText,L"%g",markPoints);markSize=markText;
            }
            const HWND markCombo=GetDlgItem(hwnd,1624);const auto markIndex=SendMessageW(markCombo,CB_GETCURSEL,0,0);
            std::wstring markFamily;
            if(markIndex!=CB_ERR&&SendMessageW(markCombo,CB_GETITEMDATA,markIndex,0)!=0x5443)markFamily=tcard_fonts::read(markCombo);
            if(markFamily.size()>=LF_FACESIZE)return TRUE;
            const HWND history=GetDlgItem(hwnd,1606);
            const auto selected=SendMessageW(history,CB_GETCURSEL,0,0);
            if(selected==CB_ERR)return TRUE;
            const auto limit=SendMessageW(history,CB_GETITEMDATA,selected,0);
            if(limit<0||limit>10000)return TRUE;
            const auto languageIndex=SendDlgItemMessageW(hwnd,1609,CB_GETCURSEL,0,0);
            if(languageIndex!=0&&languageIndex!=1)return TRUE;
            const wchar_t* language=languageIndex==0?L"ja":L"en";
            const auto colorIndex=SendDlgItemMessageW(hwnd,1616,CB_GETCURSEL,0,0);
            const auto colorChoice=colorIndex==CB_ERR?CB_ERR:SendDlgItemMessageW(hwnd,1616,CB_GETITEMDATA,colorIndex,0);
            if(colorChoice<0||static_cast<size_t>(colorChoice)>=std::size(kColorChoices))return TRUE;
            if(tcard_lang::read_catalog(tcard_lang::language_file(language)).empty()||
                !card_save_settings(family,text,markFamily,markSize,kColorChoices[colorChoice].value,static_cast<unsigned>(limit),language)){
                SetDlgItemTextW(hwnd,1607,tcard_text(L"settings.save_failed",L"Could not save settings."));
                MessageBeep(MB_ICONERROR);return TRUE;
            }
            g_history_limit=static_cast<unsigned>(limit);
            EndDialog(hwnd,IDOK);return TRUE;
        }
    }
    return FALSE;
}

bool card_show_settings()
{
    SettingsTheme theme;
    DLGTEMPLATE dialog{};dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT;
    dialog.cx=270;dialog.cy=static_cast<short>((g_sync_client.Available()?158:134)+(card_web_available()?24:0)+24);
    std::vector<WORD> data(sizeof(dialog)/sizeof(WORD));memcpy(data.data(),&dialog,sizeof(dialog));
    data.insert(data.end(),{0,0,0,9});
    const wchar_t face[]=L"Segoe UI";data.insert(data.end(),face,face+ARRAYSIZE(face));
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(data.data()),g_main,card_settings_proc,0)==IDOK;
}
