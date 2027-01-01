#pragma once
// TCard side of browser access: starts the optional TCardWeb worker and answers its fixed
// note operations. The handler runs on the bridge thread; callers marshal to their own thread.
#include "card_portal_wire.h"
#include <functional>
#include <thread>

namespace tcard_portal {
enum WorkerExit : DWORD { kWorkerStopped = 0, kWorkerUsage = 2, kWorkerNoPassword = 3, kWorkerPortBusy = 4, kWorkerIdentity = 5, kWorkerSandbox = 6, kWorkerInner = 7 };

class Host {
public:
    using Handler = std::function<Status(Op, std::string_view, std::string&)>;
    struct Settings {
        std::wstring executable, data;
        unsigned port = 0, days = 30;
        bool viewOnly = true, japanese = false, local = false;
        // Address lists from TCard's sync settings, the user's reverse-DNS deny list, and the rule for unnamed public addresses.
        std::wstring allow, deny, hosts;
        bool named = false;
    };
    Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    ~Host() { Stop(); }

    bool Start(const Settings& settings, Handler handler)
    {
        Stop();
        SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
        HANDLE requestWrite = nullptr, responseRead = nullptr, parent = nullptr;
        bool okay = CreatePipe(&requests_, &requestWrite, &inherit, 1 << 16) && CreatePipe(&responseRead, &responses_, &inherit, 1 << 16) &&
            SetHandleInformation(requests_, HANDLE_FLAG_INHERIT, 0) && SetHandleInformation(responses_, HANDLE_FLAG_INHERIT, 0);
        stop_ = okay ? CreateEventW(&inherit, TRUE, FALSE, nullptr) : nullptr;
        okay = okay && stop_ && DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &parent, SYNCHRONIZE, TRUE, 0);
        if (okay) {
            HANDLE handles[] = { requestWrite, responseRead, stop_, parent };
            SIZE_T bytes = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
            std::vector<BYTE> storage(bytes);
            auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            okay = InitializeProcThreadAttributeList(list, 1, 0, &bytes) != FALSE;
            if (okay) {
                okay = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) != FALSE;
                auto value = [](HANDLE handle) { return std::to_wstring(reinterpret_cast<uintptr_t>(handle)); };
                // List arguments carry only characters that need no quoting; anything else becomes a separator.
                auto plain = [](std::wstring text) {
                    for (auto& c : text) if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'.' || c == L'/' || c == L':' || c == L'_' || c == L'-')) c = L';';
                    if (text.size() > 8000) text.resize(8000);
                    return text.empty() ? std::wstring(L"-") : text;
                };
                std::wstring command = L"\"" + settings.executable + L"\" --serve --data \"" + settings.data + L"\" --port " + std::to_wstring(settings.port) +
                    L" --days " + std::to_wstring(settings.days) + L" --mode " + (settings.viewOnly ? L"view" : L"edit") + L" --lang " + (settings.japanese ? L"ja" : L"en") + L" --scope " + (settings.local ? L"local" : L"all") +
                    L" --allow " + plain(settings.allow) + L" --deny " + plain(settings.deny) + L" --hosts " + plain(settings.hosts) + L" --unnamed " + (settings.named ? L"deny" : L"allow") +
                    L" --notes-in " + value(responseRead) + L" --notes-out " + value(requestWrite) + L" --parent " + value(parent) + L" --stop " + value(stop_);
                STARTUPINFOEXW start{}; start.StartupInfo.cb = sizeof(start); start.lpAttributeList = list;
                PROCESS_INFORMATION created{};
                okay = okay && CreateProcessW(settings.executable.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr, &start.StartupInfo, &created);
                if (okay) { process_ = created.hProcess; CloseHandle(created.hThread); }
                DeleteProcThreadAttributeList(list);
            }
        }
        if (requestWrite) CloseHandle(requestWrite);
        if (responseRead) CloseHandle(responseRead);
        if (parent) CloseHandle(parent);
        if (!okay) { Stop(); return false; }
        bridge_ = std::thread([this, handler = std::move(handler)] {
            uint32_t code = 0;
            std::string request, response;
            while (ReadFrame(requests_, code, request, kRequestLimit)) {
                response.clear();
                Status status = Status::Invalid;
                try { status = handler(static_cast<Op>(code), request, response); } catch (...) { status = Status::Busy; response.clear(); }
                if (status != Status::Okay) response.clear();
                if (!WriteFrame(responses_, static_cast<uint32_t>(status), response)) break;
            }
        });
        return true;
    }
    bool Running() const { return process_ && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT; }
    // Valid after the worker ended; kWorkerStopped while it runs or was never started.
    DWORD ExitCode() const { DWORD code = 0; return process_ && GetExitCodeProcess(process_, &code) && code != STILL_ACTIVE ? code : 0; }
    bool Started() const { return process_ != nullptr; }
    void Stop()
    {
        if (process_) {
            if (stop_) SetEvent(stop_);
            if (WaitForSingleObject(process_, 5000) != WAIT_OBJECT_0) { TerminateProcess(process_, kWorkerStopped); WaitForSingleObject(process_, 5000); }
        }
        // Closing the response pipe ends any inner process still waiting; its exit closes the request pipe.
        if (responses_) { CloseHandle(responses_); responses_ = nullptr; }
        if (bridge_.joinable()) { CancelSynchronousIo(bridge_.native_handle()); bridge_.join(); }
        if (requests_) { CloseHandle(requests_); requests_ = nullptr; }
        if (stop_) { CloseHandle(stop_); stop_ = nullptr; }
        if (process_) { CloseHandle(process_); process_ = nullptr; }
    }
private:
    HANDLE process_ = nullptr, stop_ = nullptr, requests_ = nullptr, responses_ = nullptr;
    std::thread bridge_;
};
}
