// TCardWeb: optional browser access worker for TCard.
// Outer mode (normal user, started by TCard): owns the listening socket, the DPAPI-protected
// certificate key and the password record; it never parses network input.
// Inner mode (AppContainer without capabilities): TLS, HTTP, login and sessions. See portal_server.h.
#include "portal_server.h"
#include <wolfssl/wolfcrypt/ecc.h>
#include <wolfssl/wolfcrypt/asn_public.h>
#include <userenv.h>
#include <sddl.h>
#include <objbase.h>

namespace {
using namespace tcard_portal;
enum Exit : int { kStopped = 0, kUsage = 2, kNoPassword = 3, kPortBusy = 4, kIdentity = 5, kSandbox = 6, kInnerExited = 7, kWeakPassword = 8, kStoreFailed = 9 };

struct Handle {
    HANDLE value = nullptr;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

bool MakeIdentity(std::string& certificate, std::string& key)
{
    WC_RNG rng; ecc_key pair;
    if (!Ready() || wc_InitRng(&rng) != 0) return false;
    if (wc_ecc_init(&pair) != 0) { wc_FreeRng(&rng); return false; }
    bool okay = false;
    Cert* cert = wc_CertNew(nullptr);
    std::vector<byte> der(4096), keyDer(512);
    if (cert && wc_ecc_make_key_ex(&rng, 32, &pair, ECC_SECP256R1) == 0 && wc_InitCert(cert) == 0) {
        strncpy_s(cert->subject.commonName, "TCard", _TRUNCATE);
        strncpy_s(cert->subject.org, "TCard browser access", _TRUNCATE);
        cert->isCA = 0; cert->sigType = CTC_SHA256wECDSA; cert->daysValid = 3650;
        const int body = wc_MakeCert(cert, der.data(), static_cast<word32>(der.size()), nullptr, &pair, &rng);
        const int size = body > 0 ? wc_SignCert(cert->bodySz, cert->sigType, der.data(), static_cast<word32>(der.size()), nullptr, &pair, &rng) : -1;
        const int keySize = wc_EccKeyToDer(&pair, keyDer.data(), static_cast<word32>(keyDer.size()));
        if (size > 0 && keySize > 0) {
            certificate.assign(reinterpret_cast<const char*>(der.data()), static_cast<size_t>(size));
            key.assign(reinterpret_cast<const char*>(keyDer.data()), static_cast<size_t>(keySize));
            okay = true;
        }
    }
    SecureZeroMemory(keyDer.data(), keyDer.size());
    if (cert) wc_CertFree(cert);
    wc_ecc_free(&pair); wc_FreeRng(&rng);
    return okay;
}
// The certificate is public; the key is sealed for this Windows user. A missing or unreadable
// pair is replaced as a whole so the two files can never disagree.
bool LoadIdentity(const std::wstring& directory, std::string& certificate, std::string& key)
{
    if (ReadFileBytes(CertificatePath(directory), certificate) && !certificate.empty() && LoadSealed(KeyPath(directory), key) && !key.empty()) return true;
    if (GetFileAttributesW(CertificatePath(directory).c_str()) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(KeyPath(directory).c_str()) != INVALID_FILE_ATTRIBUTES) return false; // Present but unreadable: keep it for the user to decide.
    return MakeIdentity(certificate, key) && SaveSealed(KeyPath(directory), key) && WriteFileBytes(CertificatePath(directory), certificate);
}

SOCKET Listen(unsigned short port, bool local)
{
    if (local) { // This computer only: no firewall rule is needed and nothing is reachable from the network.
        SOCKET loopback = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (loopback == INVALID_SOCKET) return loopback;
        DWORD exclusive = 1;
        setsockopt(loopback, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
        sockaddr_in self{}; self.sin_family = AF_INET; self.sin_port = htons(port); self.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(loopback, reinterpret_cast<sockaddr*>(&self), sizeof(self)) != 0 || listen(loopback, 16) != 0) { closesocket(loopback); return INVALID_SOCKET; }
        return loopback;
    }
    SOCKET listener = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) return listener;
    DWORD off = 0, on = 1;
    setsockopt(listener, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof(off));
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof(on));
    sockaddr_in6 any{}; any.sin6_family = AF_INET6; any.sin6_port = htons(port);
    if (bind(listener, reinterpret_cast<sockaddr*>(&any), sizeof(any)) != 0 || listen(listener, 16) != 0) { closesocket(listener); return INVALID_SOCKET; }
    return listener;
}

struct Inner {
    Handle process, job, control;
};
// Start this executable again inside an AppContainer that has no capabilities. It inherits
// exactly three handles: its control pipe and the two note pipes created by TCard.
bool StartInner(PSID container, HANDLE fromHost, HANDLE toHost, Inner& inner)
{
    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    Handle childControl;
    if (!CreatePipe(&childControl.value, &inner.control.value, &inherit, 0) || !SetHandleInformation(inner.control.value, HANDLE_FLAG_INHERIT, 0)) return false;
    SECURITY_CAPABILITIES capabilities{}; capabilities.AppContainerSid = container;
    HANDLE handles[] = { childControl.value, fromHost, toHost };
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
    std::vector<BYTE> storage(bytes);
    auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 2, 0, &bytes)) return false;
    bool okay = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr) &&
        UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr);
    std::vector<wchar_t> path(32768);
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    okay = okay && length && length < path.size();
    PROCESS_INFORMATION created{};
    if (okay) {
        std::wstring command = L"\"" + std::wstring(path.data()) + L"\" --inner " + std::to_wstring(reinterpret_cast<uintptr_t>(childControl.value));
        STARTUPINFOEXW start{}; start.StartupInfo.cb = sizeof(start); start.lpAttributeList = list;
        okay = CreateProcessW(path.data(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &start.StartupInfo, &created) != FALSE;
    }
    DeleteProcThreadAttributeList(list);
    if (!okay) return false;
    inner.process.value = created.hProcess;
    Handle thread{ created.hThread };
    // The job ends the inner process with the outer one and forbids it from starting others.
    inner.job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_JOB_MEMORY;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.JobMemoryLimit = 512ull << 20;
    if (!inner.job.value || !SetInformationJobObject(inner.job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !AssignProcessToJobObject(inner.job.value, created.hProcess) || ResumeThread(created.hThread) == static_cast<DWORD>(-1)) {
        TerminateProcess(created.hProcess, kSandbox); return false;
    }
    return true;
}

struct Options {
    std::wstring data;
    std::string allow, deny, hosts;
    bool named = true;
    unsigned port = 0, days = 30;
    bool viewOnly = true, japanese = false, local = false;
    HANDLE fromHost = nullptr, toHost = nullptr, parent = nullptr, stop = nullptr;
};
bool ParseOptions(int argc, wchar_t** argv, Options& options)
{
    auto number = [](const wchar_t* text, unsigned long long limit, unsigned long long& value) {
        if (!*text) return false;
        wchar_t* end = nullptr; value = wcstoull(text, &end, 10);
        return !*end && value <= limit;
    };
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::wstring name = argv[i]; const wchar_t* text = argv[i + 1];
        unsigned long long value = 0;
        const auto list = [&] { return wcscmp(text, L"-") ? Utf8(text) : std::string{}; };
        if (name == L"--data") options.data = text;
        else if (name == L"--allow") options.allow = list();
        else if (name == L"--deny") options.deny = list();
        else if (name == L"--hosts") options.hosts = list();
        else if (name == L"--unnamed") options.named = wcscmp(text, L"allow") != 0;
        else if (name == L"--port" && number(text, 65535, value)) options.port = static_cast<unsigned>(value);
        else if (name == L"--days" && number(text, 365, value)) options.days = static_cast<unsigned>(value);
        else if (name == L"--mode") options.viewOnly = wcscmp(text, L"edit") != 0;
        else if (name == L"--lang") options.japanese = wcscmp(text, L"ja") == 0;
        else if (name == L"--scope") options.local = wcscmp(text, L"local") == 0;
        else if (name == L"--notes-in" && number(text, ~0ull, value)) options.fromHost = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value));
        else if (name == L"--notes-out" && number(text, ~0ull, value)) options.toHost = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value));
        else if (name == L"--parent" && number(text, ~0ull, value)) options.parent = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value));
        else if (name == L"--stop" && number(text, ~0ull, value)) options.stop = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value));
        else return false;
    }
    return !options.data.empty() && options.port >= 1 && options.days >= 1 && options.fromHost && options.toHost && options.parent && options.stop;
}

// Reverse lookups for public peers happen here, outside the container, so the inner process needs no
// network access of its own. Private and loopback addresses are not looked up.
bool PublicPeer(const sockaddr_storage& peer, sockaddr_storage& plain, int& size)
{
    plain = peer;
    if (peer.ss_family == AF_INET6) {
        const unsigned char* b = reinterpret_cast<const sockaddr_in6&>(peer).sin6_addr.u.Byte;
        bool mapped = b[10] == 0xff && b[11] == 0xff, loopback = b[15] == 1;
        for (int i = 0; i < 10; ++i) if (b[i]) mapped = false;
        for (int i = 0; i < 15; ++i) if (b[i]) loopback = false;
        if (!mapped) { size = sizeof(sockaddr_in6); return !loopback && (b[0] & 0xfe) != 0xfc && !(b[0] == 0xfe && (b[1] & 0xc0) == 0x80); }
        sockaddr_in four{}; four.sin_family = AF_INET; memcpy(&four.sin_addr, b + 12, 4);
        plain = {}; memcpy(&plain, &four, sizeof(four));
    }
    if (plain.ss_family != AF_INET) return false;
    size = sizeof(sockaddr_in);
    const uint32_t a = ntohl(reinterpret_cast<const sockaddr_in&>(plain).sin_addr.s_addr);
    return !((a >> 24) == 10 || (a >> 24) == 127 || (a >> 20) == 0xAC1 || (a >> 16) == 0xC0A8 || (a >> 16) == 0xA9FE || (a >> 22) == 0x191);
}
std::string LookupHost(const sockaddr_storage& plain, int size)
{
    char name[NI_MAXHOST]{};
    if (getnameinfo(reinterpret_cast<const sockaddr*>(&plain), size, name, sizeof(name), nullptr, 0, NI_NAMEREQD) != 0) return "-";
    const std::string host = Lowered(name);
    if (host.empty() || host.size() > 253) return "-";
    for (const char c : host) if (!(Alnum(c) || c == '.' || c == '-' || c == '_')) return "-";
    return host;
}
struct Resolver {
    std::mutex cacheMutex, sendMutex;
    std::map<std::string, std::pair<std::string, ULONGLONG>> cache; // Address bytes -> name, expiry tick.
    std::atomic<long> active{ 0 };
};
// Gives the accepted socket to the inner process together with the peer's reverse-DNS name.
bool HandOver(Resolver& resolver, HANDLE process, HANDLE control, SOCKET client, const std::string& host)
{
    std::lock_guard guard(resolver.sendMutex);
    HANDLE remote = nullptr;
    bool okay = true;
    if (DuplicateHandle(GetCurrentProcess(), reinterpret_cast<HANDLE>(client), process, &remote, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        const uint64_t value = reinterpret_cast<uintptr_t>(remote);
        std::string payload(reinterpret_cast<const char*>(&value), sizeof(value));
        payload += host;
        okay = WriteFrame(control, kControlSocket, payload);
    }
    closesocket(client);
    return okay;
}

int RunOuter(const Options& options)
{
    std::string auth, certificate, key;
    if (!LoadSealed(AuthPath(options.data), auth) || !ValidRecord(auth)) return kNoPassword;
    if (!LoadIdentity(options.data, certificate, key)) return kIdentity;

    // One container per installation, so separate TCard folders never share web sessions.
    std::wstring folded = options.data;
    CharLowerBuffW(folded.data(), static_cast<DWORD>(folded.size()));
    const auto digest = Digest(Utf8(folded));
    const std::wstring name = L"TCard.Web." + Wide(Hex(digest.data(), 8));
    PSID container = nullptr;
    HRESULT result = CreateAppContainerProfile(name.c_str(), L"TCard browser access", L"Isolated TCard browser access worker", nullptr, 0, &container);
    if (result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) result = DeriveAppContainerSidFromAppContainerName(name.c_str(), &container);
    if (FAILED(result) || !container) return kSandbox;
    LPWSTR sidText = nullptr; PWSTR folder = nullptr;
    std::wstring state;
    if (ConvertSidToStringSidW(container, &sidText) && SUCCEEDED(GetAppContainerFolderPath(sidText, &folder)) && folder) state = folder;
    if (sidText) LocalFree(sidText);
    if (folder) CoTaskMemFree(folder);
    if (state.empty()) { FreeSid(container); return kSandbox; }

    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) { FreeSid(container); return kPortBusy; }
    const SOCKET listener = Listen(static_cast<unsigned short>(options.port), options.local);
    if (listener == INVALID_SOCKET) { FreeSid(container); return kPortBusy; }

    Inner inner;
    const bool started = StartInner(container, options.fromHost, options.toHost, inner);
    FreeSid(container);
    if (!started) { closesocket(listener); return kSandbox; }
    // The outer process keeps no use for the note pipes; only the inner process holds them now.
    CloseHandle(options.fromHost); CloseHandle(options.toHost);

    Writer config;
    config.Text(certificate); config.Text(key); config.Text(auth); config.Text(Utf8(state));
    config.Number(options.days); config.Number(options.viewOnly ? 1 : 0); config.Number(options.japanese ? 1 : 0);
    config.Number(reinterpret_cast<uintptr_t>(options.fromHost)); config.Number(reinterpret_cast<uintptr_t>(options.toHost));
    config.Text(options.allow); config.Text(options.deny); config.Text(options.hosts); config.Number(options.named ? 1 : 0);
    const bool configured = WriteFrame(inner.control.value, kControlConfig, config.bytes);
    SecureZeroMemory(config.bytes.data(), config.bytes.size()); SecureZeroMemory(key.data(), key.size());
    int exit = configured ? kStopped : kSandbox;

    const WSAEVENT arrival = WSACreateEvent();
    if (configured && (arrival == WSA_INVALID_EVENT || WSAEventSelect(listener, arrival, FD_ACCEPT) != 0)) exit = kPortBusy;
    while (exit == kStopped) {
        HANDLE waits[] = { arrival, options.stop, options.parent, inner.process.value };
        const DWORD wake = WaitForMultipleObjects(4, waits, FALSE, INFINITE); // No polling while idle.
        if (wake == WAIT_OBJECT_0 + 3) { exit = kInnerExited; break; }
        if (wake != WAIT_OBJECT_0) break;
        WSANETWORKEVENTS events{};
        WSAEnumNetworkEvents(listener, arrival, &events);
        for (;;) {
            const SOCKET client = accept(listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) break;
            u_long blocking = 0;
            WSAEventSelect(client, nullptr, 0); ioctlsocket(client, FIONBIO, &blocking);
            static Resolver resolver; // Lookup threads may outlive this frame until the process exits.
            const HANDLE process = inner.process.value, control = inner.control.value;
            sockaddr_storage peer{}, plain{}; int size = sizeof(peer), plainSize = 0;
            if (getpeername(client, reinterpret_cast<sockaddr*>(&peer), &size) != 0 || !PublicPeer(peer, plain, plainSize)) {
                if (!HandOver(resolver, process, control, client, {})) exit = kInnerExited;
                continue;
            }
            const std::string address(reinterpret_cast<const char*>(&plain), static_cast<size_t>(plainSize));
            std::string known;
            {
                std::lock_guard guard(resolver.cacheMutex);
                if (const auto found = resolver.cache.find(address); found != resolver.cache.end() && found->second.second > GetTickCount64()) known = found->second.first;
            }
            if (!known.empty()) { if (!HandOver(resolver, process, control, client, known)) exit = kInnerExited; continue; }
            // A lookup can take seconds, so it must not hold up other connections; too many at once are dropped.
            if (resolver.active.fetch_add(1) >= 16) { resolver.active.fetch_sub(1); closesocket(client); continue; }
            try {
                std::thread([process, control, client, plain, plainSize, address] {
                    const auto host = LookupHost(plain, plainSize);
                    {
                        std::lock_guard guard(resolver.cacheMutex);
                        if (resolver.cache.size() >= 2048) resolver.cache.clear();
                        resolver.cache[address] = { host, GetTickCount64() + (host == "-" ? 600000ull : 21600000ull) };
                    }
                    HandOver(resolver, process, control, client, host);
                    resolver.active.fetch_sub(1);
                }).detach();
            } catch (...) { resolver.active.fetch_sub(1); closesocket(client); }
        }
    }
    closesocket(listener);
    if (arrival != WSA_INVALID_EVENT) WSACloseEvent(arrival);
    CloseHandle(inner.control.value); inner.control.value = nullptr; // Ask the inner process to end.
    if (WaitForSingleObject(inner.process.value, 3000) != WAIT_OBJECT_0) TerminateProcess(inner.process.value, kStopped);
    WSACleanup();
    return exit;
}
}

// Desktop-only: TCard pipes the new password (UTF-8) to stdin; only its salted hash is stored, sealed for this account.
int SetPassword(const std::wstring& directory)
{
    std::string password;
    struct Clear { std::string& value; ~Clear() { SecureZeroMemory(value.data(), value.size()); } } clear{ password };
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    char chunk[512];
    for (DWORD count = 0; ReadFile(input, chunk, sizeof(chunk), &count, nullptr) && count;) {
        password.append(chunk, count);
        if (password.size() > tcard_portal::kPasswordLimit) { SecureZeroMemory(chunk, sizeof(chunk)); return kWeakPassword; }
    }
    SecureZeroMemory(chunk, sizeof(chunk));
    if (password.size() < tcard_portal::kPasswordMinimum) return kWeakPassword;
    std::string record;
    if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return kStoreFailed;
    return tcard_portal::MakeRecord(password, record) && tcard_portal::SaveSealed(tcard_portal::AuthPath(directory), record) ? kStopped : kStoreFailed;
}

int wmain(int argc, wchar_t** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc == 4 && !wcscmp(argv[1], L"--set-password") && !wcscmp(argv[2], L"--data")) return SetPassword(argv[3]);
    // Diagnostics for the host rules: exit code 1 means the name would be refused; --lookup prints the name the worker would see.
    if (argc == 4 && !wcscmp(argv[1], L"--check-host")) return tcard_portal::DeniedHost(tcard_portal::Lowered(tcard_portal::Utf8(argv[2])), tcard_portal::HostMarks(tcard_portal::Utf8(argv[3]))) ? 1 : 0;
    if (argc == 3 && !wcscmp(argv[1], L"--lookup")) {
        WSADATA data{}; sockaddr_storage peer{}, plain{}; int size = 0;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return kUsage;
        const auto text = tcard_portal::Utf8(argv[2]);
        auto& four = reinterpret_cast<sockaddr_in&>(peer); auto& six = reinterpret_cast<sockaddr_in6&>(peer);
        if (inet_pton(AF_INET, text.c_str(), &four.sin_addr) == 1) four.sin_family = AF_INET;
        else if (inet_pton(AF_INET6, text.c_str(), &six.sin6_addr) == 1) six.sin6_family = AF_INET6;
        else return kUsage;
        printf("%s\n", PublicPeer(peer, plain, size) ? LookupHost(plain, size).c_str() : "private");
        return 0;
    }
    if (argc == 3 && !wcscmp(argv[1], L"--inner")) {
        wchar_t* end = nullptr;
        const auto value = wcstoull(argv[2], &end, 10);
        if (!value || *end) return kUsage;
        return tcard_portal::RunInner(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(value)));
    }
    Options options;
    if (argc < 3 || wcscmp(argv[1], L"--serve") != 0 || !ParseOptions(argc, argv, options)) return kUsage;
    return RunOuter(options);
}
