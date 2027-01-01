#pragma once
#include "../core/card_peer_cache.h"
#include "../core/card_connection_log.h"

std::wstring card_sync_label()
{
    const auto& key=g_sync_client.status;
    const wchar_t* fallback=L"Synchronization failed. Check the settings.";
    if(key==L"sync.off")fallback=L"Synchronization is off.";
    else if(key==L"sync.starting")fallback=L"Starting synchronization...";
    else if(key==L"sync.ready")fallback=L"Synchronization is running.";
    else if(key==L"sync.waiting_edit")fallback=L"Received changes will appear after editing.";
    else if(key==L"sync.pending")fallback=L"Some changes are waiting for required data.";
    else if(key==L"sync.peer_failed")fallback=L"Cannot connect to the other app. Retrying...";
    else if(key==L"sync.unavailable")fallback=L"Place TCardSync.exe beside TCard.exe.";
    else if(key==L"sync.port_busy")fallback=L"Cannot bind the selected port. Change it or close its owner.";
    else if(key==L"sync.stopping")fallback=L"Waiting for synchronization to stop.";
    std::wstring text=tcard_text(key.c_str(),fallback);
    return text;
}
// One-line status fields drop the sentence-final period; message boxes keep card_sync_label().
std::wstring card_sync_short()
{
    auto text=card_sync_label();
    while(!text.empty()&&(text.back()==L'\u3002'||text.back()==L'.'))text.pop_back();
    return text;
}

// The status line of the sync settings: the state, and a remark while a connected device cannot take tags.
std::wstring card_sync_line()
{
    auto text=card_sync_short();
    if(g_sync_client.TagsPlain()){text+=L" \u2014 ";text+=tcard_text(L"sync.tags_plain",L"a connected device has no tag support");}
    return text;
}

#include "card_source_dialog.h"

void card_fit_scroll(HWND edit);
void card_web_apply();
// Completion-driven allow rules stay in the dialog draft until Save.
void card_sync_allow(HWND hwnd)
{
    tcard_bridge::Settings edited;edited.listenPort=GetDlgItemInt(hwnd,1703,nullptr,FALSE);edited.peerPort=0;
    edited.peers=window_text(GetDlgItem(hwnd,1715));edited.whitelist=window_text(GetDlgItem(hwnd,1717));
    if(tcard_bridge::AddPeerRules(edited)&&edited.whitelist!=window_text(GetDlgItem(hwnd,1717))){
        // Multiline WM_SETTEXT sends no EN_CHANGE; refresh the scrollbar and the row count directly.
        SetDlgItemTextW(hwnd,1717,edited.whitelist.c_str());card_fit_scroll(GetDlgItem(hwnd,1717));InvalidateRect(GetDlgItem(hwnd,1716),nullptr,FALSE);
    }
}
// Disclosure rows for the allow/block lists: chevron, caption and entry count, drawn flat on the dialog paper.
size_t card_count_lines(HWND edit)
{
    size_t count=0;bool content=false;
    for(const wchar_t ch:window_text(edit)){
        if(ch==L'\n'){count+=content;content=false;}
        else if(ch!=L'\r'&&ch!=L' '&&ch!=L'\t')content=true;
    }
    return count+content;
}
void card_draw_toggle(HWND hwnd,const DRAWITEMSTRUCT& item)
{
    const HDC dc=item.hDC;const RECT area=item.rcItem;const UINT dpi=GetDpiForWindow(item.hwndItem);
    SetDCBrushColor(dc,tcard_ui::settings_paper);FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    RECT line{area.left,area.bottom-1,area.right,area.bottom};SetDCBrushColor(dc,RGB(222,220,215));FillRect(dc,&line,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const bool white=item.CtlID==1716;const bool open=GetPropW(hwnd,white?L"TCardSync.WhiteOpen":L"TCardSync.BlackOpen")!=nullptr;
    const COLORREF ink=(item.itemState&ODS_DISABLED)?GetSysColor(COLOR_GRAYTEXT):tcard_ui::settings_ink;
    const int unit=tcard_ui::dip_to_px(4,dpi),centerX=area.left+tcard_ui::dip_to_px(9,dpi),centerY=(area.top+area.bottom)/2;
    HPEN pen=CreatePen(PS_SOLID,(std::max)(2,tcard_ui::dip_to_px(2,dpi)),ink);const auto oldPen=SelectObject(dc,pen);
    if(open){POINT points[]{{centerX-unit,centerY-unit/2},{centerX,centerY+unit/2},{centerX+unit,centerY-unit/2}};Polyline(dc,points,3);}
    else{POINT points[]{{centerX-unit/2,centerY-unit},{centerX+unit/2,centerY},{centerX-unit/2,centerY+unit}};Polyline(dc,points,3);}
    SelectObject(dc,oldPen);DeleteObject(pen);
    const auto font=reinterpret_cast<HFONT>(SendMessageW(item.hwndItem,WM_GETFONT,0,0));const auto oldFont=font?SelectObject(dc,font):nullptr;
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);
    const size_t entries=card_count_lines(GetDlgItem(hwnd,white?1717:1719));
    const std::wstring count=entries?std::to_wstring(entries)+L" "+tcard_text(L"settings.entries",L"entries"):std::wstring(tcard_text(L"sync.list_none",L"None"));
    RECT text{area.left+tcard_ui::dip_to_px(20,dpi),area.top,area.right-tcard_ui::dip_to_px(6,dpi),area.bottom-1};
    SetTextColor(dc,(item.itemState&ODS_DISABLED)?ink:kSettingsNote);
    DrawTextW(dc,count.c_str(),-1,&text,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    SetTextColor(dc,ink);
    DrawTextW(dc,tcard_text(white?L"sync.whitelist":L"sync.blacklist",white?L"Allow list (IPv4 / CIDR)":L"Block list (overrides the allow list)"),-1,&text,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
    if(oldFont)SelectObject(dc,oldFont);
    if(item.itemState&ODS_FOCUS){RECT focus=area;InflateRect(&focus,-1,-1);focus.bottom-=1;DrawFocusRect(dc,&focus);}
}
void card_fit_scroll(HWND edit)
{
    if(!edit)return;RECT area{};SendMessageW(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&area));
    HDC dc=GetDC(edit);if(!dc)return;const auto font=reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0));
    const auto old=font?SelectObject(dc,font):nullptr;TEXTMETRICW metrics{};const bool measured=GetTextMetricsW(dc,&metrics)!=FALSE;
    if(old)SelectObject(dc,old);ReleaseDC(edit,dc);if(!measured||metrics.tmHeight<=0)return;
    const LRESULT lines=SendMessageW(edit,EM_GETLINECOUNT,0,0);const LONG visible=(std::max)(1L,(area.bottom-area.top)/metrics.tmHeight);
    ShowScrollBar(edit,SB_VERT,lines>visible);
}
void card_sync_layout(HWND hwnd)
{
    const auto move=[&](int id,int x,int top,int width,int height){
        RECT rect{x,top,x+width,top+height};MapDialogRect(hwnd,&rect);
        SetWindowPos(GetDlgItem(hwnd,id),nullptr,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,SWP_NOZORDER|SWP_NOACTIVATE);
    };
    // Label column x 8 (76 wide), control column x 88 to 312.
    int y=84;
    for(const auto& row:{std::pair<int,int>{1716,1717},{1718,1719}}){
        const bool open=GetPropW(hwnd,row.first==1716?L"TCardSync.WhiteOpen":L"TCardSync.BlackOpen")!=nullptr;
        move(row.first,8,y,304,16);InvalidateRect(GetDlgItem(hwnd,row.first),nullptr,TRUE);y+=16;
        ShowWindow(GetDlgItem(hwnd,row.second),open?SW_SHOWNA:SW_HIDE);if(open){move(row.second,88,y+3,224,32);card_fit_scroll(GetDlgItem(hwnd,row.second));y+=39;}
    }
    y+=6;move(1733,8,y,304,14);y+=22;
    // Secondary commands are 14 DLU tall, matching the edit and combo fields; Save/Cancel stay 16 DLU.
    move(1730,8,y,96,14);move(1731,112,y,96,14);move(1732,216,y,96,14);y+=22;
    move(1710,8,y,76,14);move(1711,88,y,224,14);y+=24;
    move(IDOK,204,y,52,16);move(IDCANCEL,260,y,52,16);
    RECT desired{0,0,320,y+24},client{},window{};MapDialogRect(hwnd,&desired);GetClientRect(hwnd,&client);GetWindowRect(hwnd,&window);
    SetWindowPos(hwnd,nullptr,0,0,window.right-window.left,desired.bottom+window.bottom-window.top-client.bottom,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    InvalidateRect(hwnd,nullptr,TRUE);
}
bool card_sync_save(HWND hwnd)
{
    if(!g_sync_client.Available()){
        MessageBoxW(hwnd,tcard_text(L"sync.unavailable",L"Place TCardSync.exe beside TCard.exe."),L"TCard",MB_OK|MB_ICONERROR);return false;
    }
    tcard_bridge::Settings settings=tcard_bridge::ReadSettings(preferences_path());
    settings.enabled=IsDlgButtonChecked(hwnd,1701)==BST_CHECKED;
    card_sync_allow(hwnd);
    BOOL listen=FALSE;settings.listenPort=GetDlgItemInt(hwnd,1703,&listen,FALSE);settings.peerPort=0;
    // The hidden legacy provisioning value is retained; synchronization owns its listener.
    settings.hasPolicy=true;settings.server=true;
    settings.sharePeers=IsDlgButtonChecked(hwnd,1733)==BST_CHECKED;
    settings.peers=tcard_net::Flatten(window_text(GetDlgItem(hwnd,1715)));
    settings.whitelist=tcard_net::Flatten(window_text(GetDlgItem(hwnd,1717)));
    settings.blacklist=tcard_net::Flatten(window_text(GetDlgItem(hwnd,1719)));
    if(!listen||!tcard_bridge::AddPeerRules(settings)||!tcard_bridge::ValidSettings(settings)){
        MessageBoxW(hwnd,tcard_text(L"sync.invalid",L"Check IPv4/CIDR lists and ports (1-65535). Avoid a loopback target using this app's port."),L"TCard",MB_OK|MB_ICONWARNING);return false;
    }
    const auto previous=tcard_bridge::ReadSettings(preferences_path());
    const bool changed=previous.enabled!=settings.enabled||previous.listenPort!=settings.listenPort||previous.peerPort!=settings.peerPort||previous.joinProfile!=settings.joinProfile||previous.server!=settings.server||previous.peers!=settings.peers||
        previous.sharePeers!=settings.sharePeers||previous.whitelist!=settings.whitelist||previous.blacklist!=settings.blacklist||!previous.hasPolicy;
    if(changed&&!g_sync_client.Stop()){
        MessageBoxW(hwnd,card_sync_label().c_str(),L"TCard",MB_OK|MB_ICONWARNING);return false;
    }
    if(!tcard_bridge::SaveSettings(preferences_path(),settings)){
        if(changed)card_sync_start(hwnd,previous);
        MessageBoxW(hwnd,tcard_text(L"settings.save_failed",L"Could not save settings."),L"TCard",MB_OK|MB_ICONERROR);return false;
    }
    if(changed||(settings.enabled&&!g_sync_client.Running()))card_sync_start(hwnd,settings);
    // Browser access shares these address lists; restart its worker so a change applies at once.
    if(previous.whitelist!=settings.whitelist||previous.blacklist!=settings.blacklist||!previous.hasPolicy)card_web_apply();
    return true;

}
INT_PTR CALLBACK card_join_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(const INT_PTR painted=tcard_ui::paint_settings(hwnd,message,wp,lp))return painted;
    if(message==WM_INITDIALOG){
        SetWindowTextW(hwnd,tcard_text(L"sync.join_title",L"Join another group"));const auto font=SendMessageW(hwnd,WM_GETFONT,0,0);
        auto control=[&](const wchar_t* cls,const wchar_t* value,DWORD style,int id,int x,int y,int width,int height){
            RECT rect{x,y,x+width,y+height};MapDialogRect(hwnd,&rect);
            HWND child=CreateWindowExW(0,cls,value,WS_CHILD|WS_VISIBLE|style,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,
                hwnd,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,font,TRUE);
        };
        control(L"STATIC",tcard_text(L"sync.join_choice",L"Merge adds this device's saved notes/history. Replacement uses a verified source and keeps encrypted recovery of the old data."),0,1810,8,8,344,34);
        control(L"BUTTON",tcard_text(L"sync.join_merge",L"Merge and join"),WS_TABSTOP|BS_PUSHBUTTON,1811,8,48,104,16);
        control(L"BUTTON",tcard_text(L"sync.join_replace",L"Replace from source"),WS_TABSTOP|BS_PUSHBUTTON,1812,128,48,104,16);
        control(L"BUTTON",tcard_text(L"button.cancel",L"Cancel"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDCANCEL,248,48,104,16);
        tcard_ui::prepare_settings(hwnd);SetFocus(GetDlgItem(hwnd,IDCANCEL));return FALSE;
    }
    if(message==WM_COMMAND){const int id=LOWORD(wp);
        if(id==1811){EndDialog(hwnd,IDYES);return TRUE;}
        if(id==IDCANCEL){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(id==1812){EndDialog(hwnd,IDNO);return TRUE;}
    }
    return FALSE;
}
int card_choose_join(HWND owner)
{
    DLGTEMPLATE dialog{};dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT;dialog.cx=360;dialog.cy=72;
    std::vector<WORD> data(sizeof(dialog)/sizeof(WORD));memcpy(data.data(),&dialog,sizeof(dialog));data.insert(data.end(),{0,0,0,9});
    const wchar_t face[]=L"Segoe UI";data.insert(data.end(),face,face+ARRAYSIZE(face));
    return static_cast<int>(DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(data.data()),owner,card_join_proc,0));
}
INT_PTR CALLBACK card_key_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(g_key_active&&(message==WM_COMMAND||message==WM_CLOSE||(message==WM_SYSCOMMAND&&(wp&0xfff0)==SC_CLOSE)))return TRUE;
    if(const INT_PTR painted=tcard_ui::paint_settings(hwnd,message,wp,lp))return painted;
    if(message==WM_INITDIALOG){
        SetWindowTextW(hwnd,tcard_text(L"sync.keys",L"Sync key"));const auto font=SendMessageW(hwnd,WM_GETFONT,0,0);
        auto control=[&](const wchar_t* cls,const wchar_t* value,DWORD style,int id,int x,int y,int width,int height){
            RECT rect{x,y,x+width,y+height};MapDialogRect(hwnd,&rect);HWND child=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,value,WS_CHILD|WS_VISIBLE|style,
                rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,hwnd,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,font,TRUE);
        };
        control(L"STATIC",tcard_text(L"sync.key_scope",L"New keys re-encrypt saved data. Joining another group requires Merge or Replace."),0,1720,8,8,344,24);
        control(L"STATIC",tcard_text(L"sync.key_current",L"Current words (21 words)"),0,1721,8,40,344,12);
        const auto display=reinterpret_cast<const std::wstring*>(lp);
        control(L"EDIT",display?display->c_str():L"",WS_TABSTOP|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,1722,8,56,344,48);
        control(L"STATIC",tcard_text(L"sync.key_input",L"Paste the other PC's words to update the key"),0,1723,8,112,344,12);
        control(L"EDIT",L"",WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,1724,8,128,344,48);SendDlgItemMessageW(hwnd,1724,EM_SETLIMITTEXT,1024,0);
        control(L"STATIC",tcard_text(L"sync.key_keep",L"Local notes/history remain. Keep these words to restore the group."),0,1725,8,184,344,24);
        control(L"BUTTON",tcard_text(L"sync.key_update",L"Update key"),WS_TABSTOP|BS_DEFPUSHBUTTON,1726,8,216,100,16);
        control(L"BUTTON",tcard_text(L"sync.key_new",L"Create new key"),WS_TABSTOP|BS_PUSHBUTTON,1727,116,216,112,16);
        control(L"BUTTON",tcard_text(L"button.close",L"Close"),WS_TABSTOP|BS_PUSHBUTTON,IDCANCEL,252,216,100,16);
        tcard_ui::prepare_settings(hwnd);return TRUE;
    }
    if(message==WM_COMMAND){
        const int id=LOWORD(wp);if(id==IDCANCEL){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(g_source_dialog)return TRUE;
        if(id==1726||id==1727){
            auto words=window_text(GetDlgItem(hwnd,1724));std::wstring display;const auto settings=tcard_bridge::ReadSettings(preferences_path());
            bool okay=false;std::wstring failure;
            try{okay=id==1727?card_rotate_key(hwnd,display):card_join_key(hwnd,words,display);failure=g_sync_client.status;}
            catch(...){failure=L"sync.key_failed";}
            SecureZeroMemory(words.data(),words.size()*sizeof(wchar_t));
            if(failure==L"sync.key_cancelled"){
                // Match stops the previous worker; cancelling a join must restore its remembered group.
                if(id==1726&&settings.enabled){try{card_sync_start(hwnd,tcard_bridge::ReadSettings(preferences_path()));}catch(...){g_sync_client.status=L"sync.failed";}}
                return TRUE;
            }
            if(!okay&&failure!=L"sync.key_invalid"){
                // A lost response can follow a committed key pointer. Refresh rather than display stale words.
                try{if(!g_storage_locked&&g_sync_client.Key(L"show",L"",display,settings.joinProfile))SetDlgItemTextW(hwnd,1722,display.c_str());else SetDlgItemTextW(hwnd,1722,L"");}
                catch(...){SetDlgItemTextW(hwnd,1722,L"");}
            }
            if(settings.enabled)card_sync_start(hwnd,settings);
            if(okay){SetDlgItemTextW(hwnd,1722,display.c_str());SetDlgItemTextW(hwnd,1724,L"");}
            else MessageBoxW(hwnd,tcard_text(failure.c_str(),L"Cannot update the key. Existing data is preserved."),L"TCard",MB_OK|MB_ICONERROR);
            SecureZeroMemory(display.data(),display.size()*sizeof(wchar_t));return TRUE;
        }
    }
    if(message==WM_DESTROY){SetDlgItemTextW(hwnd,1722,L"");SetDlgItemTextW(hwnd,1724,L"");return TRUE;}
    return FALSE;
}
void card_show_keys(HWND owner)
{
    const auto settings=tcard_bridge::ReadSettings(preferences_path());std::wstring display,failure;bool okay=false;
    try{okay=g_sync_client.Key(L"show",L"",display,settings.joinProfile);failure=g_sync_client.status;}catch(...){failure=L"sync.key_failed";}
    if(settings.enabled)card_sync_start(owner,settings);
    if(!okay){MessageBoxW(owner,tcard_text(failure.c_str(),L"Cannot read the key."),L"TCard",MB_OK|MB_ICONERROR);return;}
    DLGTEMPLATE dialog{};dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT;dialog.cx=360;dialog.cy=240;
    std::vector<WORD> data(sizeof(dialog)/sizeof(WORD));memcpy(data.data(),&dialog,sizeof(dialog));data.insert(data.end(),{0,0,0,9});
    const wchar_t face[]=L"Segoe UI";data.insert(data.end(),face,face+ARRAYSIZE(face));
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(data.data()),owner,card_key_proc,reinterpret_cast<LPARAM>(&display));
    SecureZeroMemory(display.data(),display.size()*sizeof(wchar_t));
}
// The saved key controls cannot be opened by this Windows account while the encrypted notes are intact.
INT_PTR CALLBACK card_recover_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(const INT_PTR painted=tcard_ui::paint_settings(hwnd,message,wp,lp))return painted;
    if(message==WM_INITDIALOG){
        SetWindowTextW(hwnd,tcard_text(L"storage.recover_title",L"Unlock encrypted notes"));const auto font=SendMessageW(hwnd,WM_GETFONT,0,0);
        auto control=[&](const wchar_t* cls,const wchar_t* value,DWORD style,int id,int x,int y,int width,int height){
            RECT rect{x,y,x+width,y+height};MapDialogRect(hwnd,&rect);HWND child=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,value,WS_CHILD|WS_VISIBLE|style,
                rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,hwnd,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,font,TRUE);
        };
        control(L"STATIC",tcard_text(L"storage.recover_scope",L"This Windows account can no longer open the saved encryption key, for example after reinstalling Windows or moving the folder. The notes are intact. Enter the 21 recovery words to unlock them on this PC."),0,1820,8,8,344,36);
        control(L"STATIC",tcard_text(L"storage.recover_input",L"Recovery words (21 words)"),0,1821,8,48,344,12);
        control(L"EDIT",L"",WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,1822,8,64,344,48);SendDlgItemMessageW(hwnd,1822,EM_SETLIMITTEXT,1024,0);
        control(L"BUTTON",tcard_text(L"storage.recover_unlock",L"Unlock"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,144,120,100,16);
        control(L"BUTTON",tcard_text(L"button.cancel",L"Cancel"),WS_TABSTOP|BS_PUSHBUTTON,IDCANCEL,252,120,100,16);
        tcard_ui::prepare_settings(hwnd);SetFocus(GetDlgItem(hwnd,1822));return FALSE;
    }
    if(message==WM_COMMAND){
        const int id=LOWORD(wp);if(id==IDCANCEL){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(id==IDOK){
            auto words=window_text(GetDlgItem(hwnd,1822));bool okay=false;std::wstring failure=L"sync.key_failed";
            const HCURSOR previous=SetCursor(LoadCursorW(nullptr,IDC_WAIT));
            try{okay=g_sync_client.Rebind(words);failure=g_sync_client.status;}catch(...){failure=L"sync.key_failed";}
            SetCursor(previous);SecureZeroMemory(words.data(),words.size()*sizeof(wchar_t));
            if(okay){SetDlgItemTextW(hwnd,1822,L"");EndDialog(hwnd,IDOK);}
            else MessageBoxW(hwnd,tcard_text(failure.c_str(),L"Cannot unlock. Existing data is preserved."),L"TCard",MB_OK|MB_ICONERROR);
            return TRUE;
        }
    }
    if(message==WM_DESTROY){SetDlgItemTextW(hwnd,1822,L"");return TRUE;}
    return FALSE;
}
bool card_recover_store(HWND owner)
{
    if(!g_sync_client.Available()){
        MessageBoxW(owner,tcard_text(L"storage.recover_worker",L"The saved encryption key cannot be opened by this Windows account. Place TCardSync.exe beside TCard.exe and restart to unlock the notes with the 21 recovery words. Existing data is preserved."),L"TCard",MB_OK|MB_ICONWARNING);
        return false;
    }
    DLGTEMPLATE dialog{};dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT|DS_CENTER;dialog.cx=360;dialog.cy=144;
    std::vector<WORD> data(sizeof(dialog)/sizeof(WORD));memcpy(data.data(),&dialog,sizeof(dialog));data.insert(data.end(),{0,0,0,9});
    const wchar_t face[]=L"Segoe UI";data.insert(data.end(),face,face+ARRAYSIZE(face));
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(data.data()),owner,card_recover_proc,0)==IDOK;
}
std::wstring card_sync_result(const winrt::Windows::Data::Json::JsonObject& result)
{
    std::wstring text=tcard_text(result.GetNamedBoolean(L"Listening",false)?L"sync.check_listening":L"sync.check_client",L"LAN sync check");
    const auto peers=result.GetNamedArray(L"Peers");
    if(!peers.Size())text+=L"\r\n"+std::wstring(tcard_text(L"sync.check_no_targets",L"No outgoing targets; data exchange has not been checked."));
    bool reached=false;for(const auto& value:peers)if(value.GetObject().GetNamedBoolean(L"Exchanged",false))reached=true;
    for(const auto& value:peers){const auto peer=value.GetObject();text+=L"\r\n\r\n"+std::wstring(peer.GetNamedString(L"Peer").c_str())+L"\r\n";
        // An absent host is not a fault while another device is exchanging; keep the troubleshooting text for real isolation.
        if(reached&&!peer.GetNamedBoolean(L"Connected",false)&&!peer.GetNamedBoolean(L"Exchanged",false)){
            text+=tcard_text(L"sync.check_absent",L"No response (off or away). Synchronization is working with another device, so no action is needed.");continue;}
        const wchar_t* key=peer.GetNamedBoolean(L"Exchanged",false)?(peer.GetNamedBoolean(L"Converged",false)?L"sync.check_ok":L"sync.pending"):peer.GetNamedBoolean(L"Authenticated",false)?L"sync.check_exchange_failed":
            peer.GetNamedBoolean(L"Connected",false)?L"sync.check_auth_failed":L"sync.check_connect_failed";
        text+=tcard_text(key,L"Check failed.");const auto pending=peer.GetNamedNumber(L"Pending",0);
        if(pending)text+=L"\r\n"+std::wstring(tcard_text(L"sync.pending",L"Changes pending:"))+L" "+std::to_wstring(static_cast<unsigned long long>(pending));
        if(!tcard_sync::sync_string(peer,L"PeerNode").empty()){
            const auto applicationPending=peer.GetNamedNumber(L"PeerApplicationPending",0);
            const bool applied=peer.GetNamedBoolean(L"PeerApplicationKnown",false)&&applicationPending==0;
            text+=L"\r\n"+std::wstring(tcard_text(applied?L"sync.check_applied":L"sync.check_apply_pending",
                applied?L"Peer TCard application confirmed.":L"Waiting for peer TCard application confirmation:"));
            if(!applied)text+=L" "+std::to_wstring(static_cast<unsigned long long>(applicationPending));
        }
        for(const auto& field:{std::pair{L"MissingLocal",L"sync.check_missing_local"},std::pair{L"MissingPeer",L"sync.check_missing_peer"}}){
            const auto count=peer.GetNamedNumber(field.first,0);if(count>0)text+=L"\r\n"+std::wstring(tcard_text(field.second,L"Missing changes:"))+L" "+std::to_wstring(static_cast<unsigned long long>(count));}
    }
    text+=L"\r\n\r\n"+std::wstring(tcard_text(L"sync.check_apply",L"Received changes appear after settings and active editing close."));return text;
}

std::wstring card_format_peers()
{
    std::vector<tcard_log::Event> events;
    if(!tcard_log::Read(g_sync_client.Profile(),events))return tcard_text(L"sync.cache_unavailable",L"Connection log unavailable. Encrypted synchronization storage is required.");
    if(events.empty())return tcard_text(L"sync.cache_empty",L"No connection events recorded.");
    std::wstring text;
    for(auto it=events.rbegin();it!=events.rend();++it){ULARGE_INTEGER ticks{};ticks.QuadPart=it->time*10000000;FILETIME stamp{ticks.LowPart,ticks.HighPart};SYSTEMTIME local{};wchar_t date[64]{};
        if(tcard_ui::convert_time(stamp,local))swprintf_s(date,L"%04u-%02u-%02u %02u:%02u:%02u",local.wYear,local.wMonth,local.wDay,local.wHour,local.wMinute,local.wSecond);
        const std::wstring outcome=tcard_text((L"sync.log_"+it->outcome).c_str(),it->outcome.c_str());
        const std::wstring direction=tcard_text(it->inbound?L"sync.log_inbound":L"sync.log_outbound",it->inbound?L"Incoming":L"Outgoing");
        const std::wstring stage=tcard_text((L"sync.log_"+it->stage).c_str(),it->stage.c_str());
        text+=std::wstring(date)+L"  "+outcome+L"  "+direction+L"  "+it->peer.ip+L":"+std::to_wstring(it->peer.port)+L"  "+stage+L"\r\n";
    }return text;
}
INT_PTR CALLBACK card_handle_peers(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(const INT_PTR painted=tcard_ui::paint_settings(hwnd,message,wp,lp))return painted;
    if(message==WM_INITDIALOG){
        SetWindowTextW(hwnd,tcard_text(L"sync.cache",L"Connection log"));const auto font=SendMessageW(hwnd,WM_GETFONT,0,0);
        auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int id,int x,int y,int width,int height){
            RECT r{x,y,x+width,y+height};MapDialogRect(hwnd,&r);
            HWND child=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,text,WS_CHILD|WS_VISIBLE|style,
                r.left,r.top,r.right-r.left,r.bottom-r.top,hwnd,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,font,TRUE);
        };
        control(L"STATIC",tcard_text(L"sync.cache_scope",L"Connection success, failure and disconnection (latest 256 events)."),0,1740,8,8,344,28);
        control(L"EDIT",card_format_peers().c_str(),WS_TABSTOP|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,1741,8,40,344,160);
        control(L"BUTTON",tcard_text(L"sync.cache_refresh",L"Refresh"),WS_TABSTOP|BS_PUSHBUTTON,1742,8,216,80,16);
        control(L"BUTTON",tcard_text(L"sync.cache_clear",L"Clear log"),WS_TABSTOP|BS_PUSHBUTTON,1743,96,216,96,16);
        control(L"BUTTON",tcard_text(L"button.close",L"Close"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,280,216,72,16);
        tcard_ui::prepare_settings(hwnd);return TRUE;
    }
    if(message==WM_COMMAND){
        if(LOWORD(wp)==IDOK||LOWORD(wp)==IDCANCEL){EndDialog(hwnd,IDOK);return TRUE;}
        if(LOWORD(wp)==1742){SetDlgItemTextW(hwnd,1741,card_format_peers().c_str());return TRUE;}
        if(LOWORD(wp)==1743){
            if(MessageBoxW(hwnd,tcard_text(L"sync.cache_confirm",L"Clear the connection log? Endpoint candidates, IP settings, notes and keys are kept."),L"TCard",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES)return TRUE;
            const auto settings=tcard_bridge::ReadSettings(preferences_path());const bool running=g_sync_client.Running();std::wstring unused;
            const bool okay=g_sync_client.Key(L"log-clear",L"",unused);
            if(running)card_sync_start(hwnd,settings);
            if(!okay)MessageBoxW(hwnd,tcard_text(L"sync.cache_clear_failed",L"Could not clear the connection log. Existing data is preserved."),L"TCard",MB_OK|MB_ICONWARNING);
            SetDlgItemTextW(hwnd,1741,card_format_peers().c_str());return TRUE;
        }
    }
    return FALSE;
}
void card_show_peers(HWND owner)
{
    DLGTEMPLATE dialog{};dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT;dialog.cx=360;dialog.cy=240;
    std::vector<WORD> data(sizeof(dialog)/sizeof(WORD));memcpy(data.data(),&dialog,sizeof(dialog));data.insert(data.end(),{0,0,0,9});
    const wchar_t face[]=L"Segoe UI";data.insert(data.end(),face,face+ARRAYSIZE(face));
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(data.data()),owner,card_handle_peers,0);
}

// Multiline EDIT controls have no native cue banner; paint examples without changing their text.
void card_paint_cue(HWND hwnd,HDC dc)
{
    if(!dc||GetWindowTextLengthW(hwnd))return;
    RECT rect{};SendMessageW(hwnd,EM_GETRECT,0,reinterpret_cast<LPARAM>(&rect));
    const auto font=reinterpret_cast<HFONT>(SendMessageW(hwnd,WM_GETFONT,0,0));
    const auto previous=font?SelectObject(dc,font):nullptr;
    const auto color=SetTextColor(dc,GetSysColor(COLOR_GRAYTEXT));const auto mode=SetBkMode(dc,TRANSPARENT);
    std::wstring example=tcard_text(L"sync.peers_example",L"e.g. 192.168.1.10\ne.g. 192.168.1.20:49022");
    for(size_t at=example.find(L"\\n");at!=std::wstring::npos;at=example.find(L"\\n",at+2))example.replace(at,2,L"\r\n");
    DrawTextW(dc,example.c_str(),-1,&rect,DT_LEFT|DT_TOP|DT_NOPREFIX);
    SetBkMode(dc,mode);SetTextColor(dc,color);if(previous)SelectObject(dc,previous);
}
LRESULT CALLBACK card_handle_cue(HWND hwnd,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR)
{
    if(message==WM_NCDESTROY)RemoveWindowSubclass(hwnd,card_handle_cue,id);
    const auto result=DefSubclassProc(hwnd,message,wp,lp);
    if(message==WM_PAINT){HDC dc=GetDC(hwnd);card_paint_cue(hwnd,dc);if(dc)ReleaseDC(hwnd,dc);}
    else if(message==WM_PRINTCLIENT||(message==WM_PRINT&&(lp&PRF_CLIENT)))card_paint_cue(hwnd,reinterpret_cast<HDC>(wp));
    return result;
}

void card_refresh_status(HWND hwnd)
{
    const auto text=card_sync_line();if(window_text(GetDlgItem(hwnd,1712))==text)return;
    SetDlgItemTextW(hwnd,1712,text.c_str());
}
INT_PTR CALLBACK card_sync_proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp)
{
    if(message==WM_DESTROY){RemovePropW(hwnd,L"TCardSync.WhiteOpen");RemovePropW(hwnd,L"TCardSync.BlackOpen");}
    if(message==WM_DRAWITEM&&lp){
        const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        if(item.CtlType==ODT_BUTTON&&(item.CtlID==1716||item.CtlID==1718)){card_draw_toggle(hwnd,item);return TRUE;}
    }
    if(message==WM_CTLCOLORSTATIC&&GetDlgCtrlID(reinterpret_cast<HWND>(lp))==1712){
        const INT_PTR brush=tcard_ui::paint_settings(hwnd,message,wp,lp);const auto& key=g_sync_client.status;
        SetTextColor(reinterpret_cast<HDC>(wp),key==L"sync.ready"?RGB(31,95,34):key==L"sync.off"||key==L"sync.starting"||key==L"sync.stopping"?kSettingsNote:
            key==L"sync.pending"||key==L"sync.waiting_edit"?tcard_ui::settings_ink:kSettingsError);
        return brush;
    }
    if(const INT_PTR painted=tcard_ui::paint_settings(hwnd,message,wp,lp))return painted;
    if(message==WM_INITDIALOG){
        SetWindowTextW(hwnd,tcard_text(L"sync.settings",L"Sync settings"));const auto font=SendMessageW(hwnd,WM_GETFONT,0,0);
        auto control=[&](const wchar_t* cls,const wchar_t* text,DWORD style,int id,int x,int y,int width,int height){
            RECT rect{x,y,x+width,y+height};MapDialogRect(hwnd,&rect);
            HWND child=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,text,WS_CHILD|WS_VISIBLE|style,
                rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,hwnd,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(child,WM_SETFONT,font,TRUE);return child;
        };
        auto settings=tcard_bridge::ReadSettings(preferences_path());
        if(!settings.hasPolicy)settings.whitelist=g_sync_client.DefaultWhitelist();
        settings.peers=tcard_bridge::EditPeers(settings);settings.peerPort=0;
        // Enable switch and live status share the first row; explanatory captions are intentionally omitted.
        control(L"BUTTON",tcard_text(L"sync.enable",L"Enable synchronization"),WS_TABSTOP|BS_AUTOCHECKBOX,1701,8,8,96,14);
        CheckDlgButton(hwnd,1701,settings.enabled?BST_CHECKED:BST_UNCHECKED);
        control(L"STATIC",card_sync_line().c_str(),SS_RIGHT|SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,1712,108,8,204,14);
        control(L"STATIC",tcard_text(L"sync.listen_port",L"Listening port"),SS_CENTERIMAGE,1702,8,28,76,14);
        control(L"EDIT",std::to_wstring(settings.listenPort).c_str(),WS_TABSTOP|ES_NUMBER|ES_AUTOHSCROLL,1703,88,28,44,14);
        control(L"STATIC",tcard_text(L"sync.peers",L"Priority destinations"),SS_CENTERIMAGE,1714,8,46,76,14);
        const DWORD listStyle=WS_TABSTOP|ES_MULTILINE|ES_WANTRETURN|ES_AUTOVSCROLL|WS_VSCROLL;
        const auto peers=control(L"EDIT",tcard_bridge::EditLines(settings.peers).c_str(),listStyle,1715,88,46,224,32);
        SetWindowSubclass(peers,card_handle_cue,1,0);
        control(L"EDIT",tcard_bridge::EditLines(settings.whitelist).c_str(),listStyle,1717,88,104,224,32);
        control(L"EDIT",tcard_bridge::EditLines(settings.blacklist).c_str(),listStyle,1719,88,160,224,32);
        control(L"BUTTON",tcard_text(L"sync.whitelist",L"Allow list (IPv4 / CIDR)"),WS_TABSTOP|BS_OWNERDRAW,1716,8,84,304,16);
        control(L"BUTTON",tcard_text(L"sync.blacklist",L"Block list (overrides the allow list)"),WS_TABSTOP|BS_OWNERDRAW,1718,8,140,304,16);
        control(L"BUTTON",tcard_text(L"sync.share_peers",L"Share and use endpoints with authenticated sync partners"),WS_TABSTOP|BS_AUTOCHECKBOX,1733,8,200,304,14);
        CheckDlgButton(hwnd,1733,settings.sharePeers?BST_CHECKED:BST_UNCHECKED);
        control(L"BUTTON",tcard_text(L"sync.key_button",L"Key display / update"),WS_TABSTOP|BS_PUSHBUTTON,1730,8,222,96,14);
        control(L"BUTTON",tcard_text(L"sync.check",L"Check synchronization"),WS_TABSTOP|BS_PUSHBUTTON,1731,112,222,96,14);
        control(L"BUTTON",tcard_text(L"sync.cache",L"Connection log"),WS_TABSTOP|BS_PUSHBUTTON,1732,216,222,96,14);
        control(L"STATIC",tcard_text(L"sync.folder",L"Synchronization folder"),SS_CENTERIMAGE,1710,8,246,76,14);
        // Read-only field: the path can be selected and copied with the standard edit menu.
        control(L"EDIT",g_sync_client.Profile().c_str(),WS_TABSTOP|ES_READONLY|ES_AUTOHSCROLL,1711,88,246,224,14);
        control(L"BUTTON",tcard_text(L"button.save",L"Save"),WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,204,270,52,16);
        control(L"BUTTON",tcard_text(L"button.cancel",L"Cancel"),WS_TABSTOP|BS_PUSHBUTTON,IDCANCEL,260,270,52,16);
        SendDlgItemMessageW(hwnd,1703,EM_SETLIMITTEXT,5,0);
        for(int id:{1715,1717,1719})SendDlgItemMessageW(hwnd,id,EM_SETLIMITTEXT,4096,0);
        card_sync_allow(hwnd);card_sync_layout(hwnd);card_fit_scroll(peers);SetTimer(hwnd,1,500,nullptr);tcard_ui::prepare_settings(hwnd);return TRUE;
    }
    if(message==WM_COMMAND&&LOWORD(wp)==1715&&HIWORD(wp)==EN_CHANGE){card_fit_scroll(GetDlgItem(hwnd,1715));InvalidateRect(GetDlgItem(hwnd,1715),nullptr,TRUE);return TRUE;}
    if(message==WM_COMMAND&&LOWORD(wp)==1715&&HIWORD(wp)==EN_KILLFOCUS){card_sync_allow(hwnd);return TRUE;}
    if(message==WM_COMMAND&&(LOWORD(wp)==1717||LOWORD(wp)==1719)&&HIWORD(wp)==EN_CHANGE){
        card_fit_scroll(GetDlgItem(hwnd,LOWORD(wp)));InvalidateRect(GetDlgItem(hwnd,LOWORD(wp)-1),nullptr,FALSE);return TRUE;
    }
    if(message==WM_COMMAND&&(LOWORD(wp)==1716||LOWORD(wp)==1718)&&HIWORD(wp)==BN_CLICKED){
        const auto name=LOWORD(wp)==1716?L"TCardSync.WhiteOpen":L"TCardSync.BlackOpen";
        if(GetPropW(hwnd,name))RemovePropW(hwnd,name);else SetPropW(hwnd,name,reinterpret_cast<HANDLE>(1));card_sync_layout(hwnd);return TRUE;
    }
    if(message==WM_TIMER&&wp==2){
        try{
            if(!g_sync_client.Running()||g_sync_client.status==L"sync.port_busy"||g_sync_client.status==L"sync.failed"){
                KillTimer(hwnd,2);RemovePropW(hwnd,L"TCardSync.Check");EnableWindow(GetDlgItem(hwnd,1731),TRUE);MessageBoxW(hwnd,card_sync_label().c_str(),L"TCard",MB_OK|MB_ICONWARNING);return TRUE;
            }
            if(GetPropW(hwnd,L"TCardSync.Check")==reinterpret_cast<HANDLE>(1)){
                if(g_sync_client.Check(g_file_path))SetPropW(hwnd,L"TCardSync.Check",reinterpret_cast<HANDLE>(2));
            }else{winrt::Windows::Data::Json::JsonObject result;if(g_sync_client.CheckResult(result)){
                KillTimer(hwnd,2);RemovePropW(hwnd,L"TCardSync.Check");EnableWindow(GetDlgItem(hwnd,1731),TRUE);
                // Localization returns a transient buffer: own both strings before invoking the modal API.
                const auto detail=card_sync_result(result);const std::wstring caption=tcard_text(L"sync.check",L"Sync check");
                MessageBoxW(hwnd,detail.c_str(),caption.c_str(),MB_OK|MB_ICONINFORMATION);
            }}
        }catch(...){KillTimer(hwnd,2);RemovePropW(hwnd,L"TCardSync.Check");EnableWindow(GetDlgItem(hwnd,1731),TRUE);}
        return TRUE;
    }
    if(message==WM_TIMER){
        try{g_sync_client.Ready();}catch(...){g_sync_client.status=L"sync.failed";}
        card_refresh_status(hwnd);return TRUE;
    }
    if(message==WM_DESTROY){KillTimer(hwnd,1);KillTimer(hwnd,2);RemovePropW(hwnd,L"TCardSync.Check");return TRUE;}
    if(message==WM_COMMAND){
        if(LOWORD(wp)==1732){card_show_peers(hwnd);return TRUE;}
        if(LOWORD(wp)==1730){KillTimer(hwnd,2);RemovePropW(hwnd,L"TCardSync.Check");EnableWindow(GetDlgItem(hwnd,1731),TRUE);card_show_keys(hwnd);return TRUE;}
        if(LOWORD(wp)==1731){
            if(IsDlgButtonChecked(hwnd,1701)!=BST_CHECKED){MessageBoxW(hwnd,tcard_text(L"sync.check_enable",L"Enable synchronization before checking."),L"TCard",MB_OK|MB_ICONINFORMATION);return TRUE;}
            if(card_sync_save(hwnd)){SetPropW(hwnd,L"TCardSync.Check",reinterpret_cast<HANDLE>(1));EnableWindow(GetDlgItem(hwnd,1731),FALSE);SetTimer(hwnd,2,300,nullptr);}return TRUE;
        }
        if(LOWORD(wp)==IDCANCEL){EndDialog(hwnd,IDCANCEL);return TRUE;}
        if(LOWORD(wp)==IDOK){
            if(card_sync_save(hwnd))EndDialog(hwnd,IDOK);return TRUE;
        }
    }
    return FALSE;
}
void card_show_sync(HWND owner)
{
    if(!g_sync_client.Available())return;
    SettingsTheme theme;
    DLGTEMPLATE dialog{};dialog.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_SETFONT;dialog.cx=320;dialog.cy=294;
    std::vector<WORD> data(sizeof(dialog)/sizeof(WORD));memcpy(data.data(),&dialog,sizeof(dialog));data.insert(data.end(),{0,0,0,9});
    const wchar_t face[]=L"Segoe UI";data.insert(data.end(),face,face+ARRAYSIZE(face));
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr),reinterpret_cast<const DLGTEMPLATE*>(data.data()),owner,card_sync_proc,0);
}
