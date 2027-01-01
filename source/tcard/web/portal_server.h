#pragma once
// Inner (AppContainer) side of TCardWeb: TLS, HTTP, login and sessions on sockets handed over by
// the outer process. It owns no listening socket and reaches notes only through the host pipes.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "../core/card_portal_secret.h"
#include "../core/card_portal_wire.h"
#include "portal_render.h"
#include "portal_edit.h"
#include <wolfssl/options.h>
#include <wolfssl/ssl.h>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace tcard_portal {
inline constexpr uint32_t kControlConfig = 1, kControlSocket = 2;
inline constexpr size_t kHeaderLimit = 16384, kBodyLimit = 8192, kSessionLimit = 64;
// A note form carries the text twice (as opened and as edited), percent-encoded. Only a signed-in edit request may be this large.
inline constexpr size_t kEditBody = 800 * 1024;
inline constexpr long kConnectionLimit = 24;

struct Config {
    std::string certificate, key, auth;
    std::string allow, deny, hosts; // TCard's address lists and the user's reverse-DNS deny list.
    bool named = true;              // Refuse public addresses that have no reverse-DNS name.
    std::wstring state;
    uint64_t days = 30;
    bool viewOnly = true, japanese = false;
    HANDLE fromHost = nullptr, toHost = nullptr;
};
inline bool ParseConfig(std::string_view payload, Config& config)
{
    Reader reader{ payload };
    std::string state;
    uint64_t viewOnly = 0, japanese = 0, fromHost = 0, toHost = 0, named = 1;
    if (!reader.Text(config.certificate, 8192) || !reader.Text(config.key, 1024) || !reader.Text(config.auth, kRecordSize) || !reader.Text(state, 4096) ||
        !reader.Number(config.days) || !reader.Number(viewOnly) || !reader.Number(japanese) || !reader.Number(fromHost) || !reader.Number(toHost) ||
        !reader.Text(config.allow, 8192) || !reader.Text(config.deny, 8192) || !reader.Text(config.hosts, 8192) || !reader.Number(named) || !reader.End()) return false;
    config.named = named != 0;
    config.state = Wide(state); config.viewOnly = viewOnly != 0; config.japanese = japanese != 0;
    config.fromHost = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(fromHost)); config.toHost = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(toHost));
    return ValidRecord(config.auth) && config.days >= 1 && config.days <= 365 && !config.state.empty();
}

inline uint64_t Now()
{
    FILETIME time{}; GetSystemTimeAsFileTime(&time);
    return ((static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 10000000ull;
}

// One request at a time; a broken pipe means TCard is gone, so the worker ends.
class Notes {
public:
    void Attach(HANDLE fromHost, HANDLE toHost) { from_ = fromHost; to_ = toHost; }
    Status Call(Op op, std::string_view payload, std::string& response)
    {
        std::lock_guard guard(mutex_);
        uint32_t code = 0;
        if (!WriteFrame(to_, static_cast<uint32_t>(op), payload) || !ReadFrame(from_, code, response, kResponseLimit)) ExitProcess(5);
        return static_cast<Status>(code);
    }
private:
    std::mutex mutex_;
    HANDLE from_ = nullptr, to_ = nullptr;
};

// Only SHA-256 digests of session tokens are kept, in memory and on disk.
class Sessions {
public:
    void Open(const std::wstring& directory, std::string_view auth, uint64_t days)
    {
        path_ = directory + L"\\sessions.bin"; owner_ = Digest(auth); lifetime_ = days * 86400ull;
        std::string bytes;
        if (!ReadFileBytes(path_, bytes) || bytes.size() < 40 || memcmp(bytes.data(), "TWS1", 4) != 0 || memcmp(bytes.data() + 4, owner_.data(), 32) != 0) return;
        uint32_t count = 0; memcpy(&count, bytes.data() + 36, 4);
        if (count > kSessionLimit || bytes.size() != 40 + static_cast<size_t>(count) * 40) return;
        const auto now = Now();
        for (uint32_t i = 0; i < count; ++i) {
            Entry entry; memcpy(entry.hash.data(), bytes.data() + 40 + i * 40, 32); memcpy(&entry.expires, bytes.data() + 72 + i * 40, 8);
            if (entry.expires > now && entry.expires <= now + lifetime_) entries_.push_back(entry);
        }
    }
    std::string Create()
    {
        unsigned char token[32]{};
        if (!Random(token, sizeof(token))) return {};
        const auto text = Hex(token, sizeof(token));
        std::lock_guard guard(mutex_);
        Prune();
        if (entries_.size() >= kSessionLimit) entries_.erase(entries_.begin());
        entries_.push_back(Entry{ Digest(text), Now() + lifetime_ });
        Save();
        return text;
    }
    bool Check(std::string_view token)
    {
        if (!Shape(token)) return false;
        const auto hash = Digest(token); const auto now = Now();
        std::lock_guard guard(mutex_);
        bool found = false;
        for (const auto& entry : entries_) if (Same(entry.hash.data(), hash.data(), 32) && entry.expires > now) found = true;
        return found;
    }
    void Remove(std::string_view token)
    {
        if (!Shape(token)) return;
        const auto hash = Digest(token);
        std::lock_guard guard(mutex_);
        std::erase_if(entries_, [&](const Entry& entry) { return Same(entry.hash.data(), hash.data(), 32); });
        Save();
    }
    uint64_t Lifetime() const { return lifetime_; }
private:
    struct Entry { std::array<unsigned char, 32> hash{}; uint64_t expires = 0; };
    static bool Shape(std::string_view token) { return token.size() == 64 && std::all_of(token.begin(), token.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }); }
    void Prune() { const auto now = Now(); std::erase_if(entries_, [&](const Entry& entry) { return entry.expires <= now; }); }
    void Save()
    {
        std::string bytes("TWS1", 4);
        bytes.append(reinterpret_cast<const char*>(owner_.data()), 32);
        const uint32_t count = static_cast<uint32_t>(entries_.size());
        bytes.append(reinterpret_cast<const char*>(&count), 4);
        for (const auto& entry : entries_) { bytes.append(reinterpret_cast<const char*>(entry.hash.data()), 32); bytes.append(reinterpret_cast<const char*>(&entry.expires), 8); }
        WriteFileBytes(path_, bytes);
    }
    std::mutex mutex_;
    std::vector<Entry> entries_;
    std::wstring path_;
    std::array<unsigned char, 32> owner_{};
    uint64_t lifetime_ = 30 * 86400ull;
};

inline constexpr uint64_t kTrapSeconds = 7 * 86400ull, kGateSeconds = 1800, kEnterSeconds = 600, kDeviceSeconds = 365 * 86400ull;
inline constexpr unsigned kFailureLimit = 5;

// One IPv6 customer normally controls a whole /64, so it counts as one address.
inline std::string AddressKey(const std::string& address)
{
    in6_addr six{};
    if (address.find(':') == std::string::npos || inet_pton(AF_INET6, address.c_str(), &six) != 1) return address;
    const unsigned char* b = six.u.Byte;
    bool mapped = b[10] == 0xff && b[11] == 0xff;
    for (int i = 0; i < 10; ++i) if (b[i]) mapped = false;
    if (mapped) return std::to_string(b[12]) + "." + std::to_string(b[13]) + "." + std::to_string(b[14]) + "." + std::to_string(b[15]);
    return Hex(b, 8) + "/64";
}

// Clients that name themselves as automation, and anything that is not a current browser's "Mozilla/5.0 (" form.
inline bool BlockedAgent(const std::string& agent)
{
    if (agent.rfind("Mozilla/5.0 (", 0) != 0) return true;
    const auto low = Lowered(agent);
    static const char* const marks[] = { "bot", "crawl", "spider", "slurp", "scan", "scrap", "fetch", "http", "headless", "phantom", "selenium", "puppeteer",
        "playwright", "curl", "wget", "python", "preview", "monitor", "probe", "check", "census", "archive", "facebookexternalhit", "whatsapp", "embed" };
    for (const auto* mark : marks) if (low.find(mark) != std::string::npos) return true;
    return false;
}

// Paths this site never serves and that only scanners ask for. Browser-initiated lookups are not listed.
inline bool ProbePath(const std::string& path)
{
    const auto low = Lowered(path);
    static const char* const starts[] = { "/wp", "/.env", "/.git", "/.aws", "/.ssh", "/.vscode", "/.htaccess", "/.ds_store", "/admin", "/cgi", "/php", "/vendor", "/api",
        "/backup", "/config", "/manager", "/owa", "/remote", "/setup", "/shell", "/console", "/actuator", "/boaform", "/hnap", "/solr", "/jenkins", "/user", "/auth" };
    static const char* const ends[] = { ".php", ".asp", ".aspx", ".jsp", ".cgi", ".sql", ".bak", ".zip", ".env" };
    for (const auto* start : starts) if (low.rfind(start, 0) == 0) return true;
    for (const auto* end : ends) { const auto size = strlen(end); if (low.size() >= size && low.compare(low.size() - size, size, end) == 0) return true; }
    return false;
}

// IPv4 rules in the form TCard's sync settings use: addresses or CIDR blocks separated by ';', ',' or white space.
struct Rules {
    std::vector<std::pair<uint32_t, uint32_t>> items;
    void Parse(std::string_view text)
    {
        for (size_t at = 0; at < text.size();) {
            auto end = text.find_first_of(";, \t\r\n", at);
            if (end == text.npos) end = text.size();
            const auto item = text.substr(at, end - at);
            at = end + 1;
            if (item.empty()) continue;
            unsigned bits = 32;
            const auto slash = item.find('/');
            if (slash != item.npos) {
                const auto tail = item.substr(slash + 1);
                if (tail.empty() || tail.size() > 2 || !std::all_of(tail.begin(), tail.end(), [](char c) { return c >= '0' && c <= '9'; })) continue;
                bits = static_cast<unsigned>(strtoul(std::string(tail).c_str(), nullptr, 10));
                if (bits > 32) continue;
            }
            in_addr four{};
            if (inet_pton(AF_INET, std::string(item.substr(0, slash)).c_str(), &four) != 1) continue;
            const uint32_t mask = bits ? 0xffffffffu << (32 - bits) : 0;
            items.push_back({ ntohl(four.s_addr) & mask, mask });
        }
    }
    bool Match(const std::string& key) const
    {
        in_addr four{};
        if (inet_pton(AF_INET, key.c_str(), &four) != 1) return false;
        const uint32_t value = ntohl(four.s_addr);
        for (const auto& [network, mask] : items) if ((value & mask) == network) return true;
        return false;
    }
};
// Lower-case fragments of reverse-DNS names, separated like the rules above.
inline std::vector<std::string> HostMarks(std::string_view text)
{
    std::vector<std::string> marks;
    std::string mark;
    const auto flush = [&] { if (mark.size() >= 2 && marks.size() < 256) marks.push_back(mark); mark.clear(); };
    for (const char c : text) { if (Alnum(c) || c == '.' || c == '-' || c == '_') mark.push_back(Lower(c)); else flush(); }
    flush();
    return marks;
}
// Reverse-DNS names of hosting, cloud, mail and scanning networks: a person does not browse from them.
inline bool DeniedHost(const std::string& host, const std::vector<std::string>& extra)
{
    static const char* const marks[] = { "amazon", "google", "azure", "cloudapp", "msn.com", "linode", "vultr", "contabo", "ovh.", "your-server.de", "hetzner",
        "digitalocean", "colocrossing", "datapacket", "leaseweb", "scaleway", "poneytelecom", "choopa", "hostwinds", "m247", "vdsina", "fastwebserver", "privatelayer",
        "cloud", "server", "host", "vps", "colo", "dedic", "datacenter", "mail", "smtp", "scan", "crawl", "bot", "spider", "census", "shodan", "censys", "binaryedge",
        "stretchoid", "shadowserver", "security", "research", "probe", "proxy", "vpn", "tor-exit", "in-addr.arpa", "ip6.arpa", "ahrefs", "sogou", "fbsv", "diffbot",
        "kontera", "example.com" };
    for (const auto* mark : marks) if (host.find(mark) != std::string::npos) return true;
    for (const auto& mark : extra) if (host.find(mark) != std::string::npos) return true;
    return false;
}

// Keyed digests for the short-lived values this worker hands out. The key lives only in this process.
class Seal {
public:
    // With a path the key is kept beside the worker's other state and survives a restart; without one it lives only in this process.
    bool Open(const std::wstring& path = {})
    {
        std::string saved;
        if (!path.empty() && ReadFileBytes(path, saved) && saved.size() == 64 &&
            std::all_of(saved.begin(), saved.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })) { key_ = saved; return true; }
        unsigned char key[32]{}; if (!Random(key, sizeof(key))) return false; key_ = Hex(key, sizeof(key));
        if (!path.empty()) WriteFileBytes(path, key_);
        return true;
    }
    std::string Issue(std::string_view purpose, uint64_t seconds, std::string_view bound) const
    {
        const auto expires = std::to_string(Now() + seconds);
        return expires + "." + Mac(purpose, expires + "|" + std::string(bound));
    }
    bool Check(std::string_view purpose, std::string_view value, uint64_t limit, std::string_view bound) const
    {
        const auto dot = value.find('.');
        if (dot == value.npos || dot == 0 || dot > 12 || value.size() != dot + 65) return false;
        uint64_t expires = 0;
        for (size_t i = 0; i < dot; ++i) { if (value[i] < '0' || value[i] > '9') return false; expires = expires * 10 + static_cast<uint64_t>(value[i] - '0'); }
        const auto now = Now();
        if (expires <= now || expires > now + limit) return false;
        const auto mac = Mac(purpose, std::string(value.substr(0, dot)) + "|" + std::string(bound));
        return Same(reinterpret_cast<const unsigned char*>(mac.data()), reinterpret_cast<const unsigned char*>(value.data() + dot + 1), 64);
    }
private:
    std::string Mac(std::string_view purpose, const std::string& body) const
    {
        const auto digest = Digest(key_ + "|" + std::string(purpose) + "|" + body + "|" + key_);
        return Hex(digest.data(), digest.size());
    }
    std::string key_;
};

// Per-address state: consecutive wrong passwords lock the address, and a sprung trap refuses it silently.
// Locks and traps are written to locks.log so they outlive a restart; TCard clears them by removing that file.
class Guard {
public:
    void Open(const std::wstring& directory)
    {
        std::lock_guard guard(mutex_);
        path_ = directory + L"\\locks.log";
        std::string bytes;
        if (!ReadFileBytes(path_, bytes) || bytes.size() > 1024 * 1024) return;
        const auto now = Now();
        const auto number = [](const std::string& text, uint64_t& value) {
            if (text.empty() || text.size() > 12) return false;
            value = 0;
            for (const char c : text) { if (c < '0' || c > '9') return false; value = value * 10 + static_cast<uint64_t>(c - '0'); }
            return true;
        };
        for (size_t at = 0; at < bytes.size() && entries_.size() < 4096;) {
            auto end = bytes.find('\n', at); if (end == bytes.npos) end = bytes.size();
            std::string line = bytes.substr(at, end - at); at = end + 1;
            std::vector<std::string> parts;
            for (size_t start = 0; start <= line.size();) { auto tab = line.find('\t', start); if (tab == line.npos) tab = line.size(); parts.push_back(line.substr(start, tab - start)); start = tab + 1; }
            Entry entry; uint64_t strikes = 0;
            if (parts.size() < 4 || parts[0].empty() || parts[0].size() > 64 || !number(parts[1], entry.lock) || !number(parts[2], entry.trap) || !number(parts[3], strikes)) continue;
            // A stored time can only shorten what this worker would have set itself.
            entry.lock = (std::min)(entry.lock, now + 86400ull); entry.trap = (std::min)(entry.trap, now + kTrapSeconds); entry.strikes = strikes ? 1u : 0u;
            if (entry.lock > now || entry.trap > now) entries_[parts[0]] = entry;
        }
    }
    // A browser that signed in before (known) is not held by the short pause that a flood from other addresses causes.
    uint64_t Locked(const std::string& key, bool known = false)
    {
        std::lock_guard guard(mutex_);
        const auto now = Now();
        uint64_t until = known ? 0 : global_;
        if (const auto found = entries_.find(key); found != entries_.end()) until = (std::max)(until, found->second.lock);
        return until > now ? until - now : 0;
    }
    bool Trapped(const std::string& key)
    {
        std::lock_guard guard(mutex_);
        const auto found = entries_.find(key);
        return found != entries_.end() && found->second.trap > Now();
    }
    void Trap(const std::string& key)
    {
        std::lock_guard guard(mutex_);
        auto& entry = At(key); const auto until = Now() + kTrapSeconds;
        const bool write = entry.trap + 3600 < until; // A repeat within the hour is not worth another write.
        entry.trap = until;
        if (write) Save();
    }
    // Returns true when this failure locked the address: one hour, or a day when it has been locked before.
    bool Fail(const std::string& key)
    {
        std::lock_guard guard(mutex_);
        const auto now = Now();
        recent_.push_back(now);
        while (!recent_.empty() && now - recent_.front() > 600) recent_.pop_front();
        if (recent_.size() > 30) global_ = now + 30; // A flood from many addresses pauses every login briefly.
        auto& entry = At(key);
        if (++entry.failures < kFailureLimit) return false;
        entry.failures = 0;
        entry.lock = now + (entry.strikes++ ? 86400ull : 3600ull);
        Save();
        return true;
    }
    void Pass(const std::string& key)
    {
        std::lock_guard guard(mutex_);
        if (const auto found = entries_.find(key); found != entries_.end()) {
            const bool write = found->second.strikes != 0 || found->second.lock != 0;
            found->second.failures = 0; found->second.strikes = 0; found->second.lock = 0;
            if (write) Save();
        }
    }
private:
    struct Entry { unsigned failures = 0, strikes = 0; uint64_t lock = 0, trap = 0; };
    static std::string Local(uint64_t seconds)
    {
        const uint64_t ticks = seconds * 10000000ull;
        FILETIME time{ static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32) }, local{}; SYSTEMTIME parts{};
        if (!FileTimeToLocalFileTime(&time, &local) || !FileTimeToSystemTime(&local, &parts)) return "-";
        char text[32]{}; sprintf_s(text, "%04u-%02u-%02u %02u:%02u", parts.wYear, parts.wMonth, parts.wDay, parts.wHour, parts.wMinute);
        return text;
    }
    // One line per address: key, lock end, trap end, earlier lock, then the same ends as local time for a reader.
    void Save()
    {
        if (path_.empty()) return;
        const auto now = Now(); std::string text;
        for (const auto& [key, entry] : entries_) {
            if (entry.lock <= now && entry.trap <= now) continue;
            text += key + "\t" + std::to_string(entry.lock) + "\t" + std::to_string(entry.trap) + "\t" + (entry.strikes ? "1" : "0") + "\t";
            if (entry.lock > now) text += "locked until " + Local(entry.lock) + " ";
            if (entry.trap > now) text += "trapped until " + Local(entry.trap);
            text += "\r\n";
        }
        WriteFileBytes(path_, text);
    }
    Entry& At(const std::string& key)
    {
        if (entries_.size() >= 4096 && !entries_.count(key)) {
            const auto now = Now();
            std::erase_if(entries_, [&](const auto& item) { return item.second.lock <= now && item.second.trap <= now; });
            if (entries_.size() >= 4096) entries_.erase(entries_.begin());
        }
        return entries_[key];
    }
    std::mutex mutex_;
    std::wstring path_;
    std::map<std::string, Entry> entries_;
    std::deque<uint64_t> recent_;
    uint64_t global_ = 0;
};

// One line per event, never request bodies or passwords. Visitors without a session and signed-in use are kept in separate files.
class Journal {
public:
    void Open(const std::wstring& directory, const wchar_t* name) { path_ = directory + L"\\" + name + L".log"; old_ = directory + L"\\" + name + L".old.log"; }
    void Add(const std::string& address, const char* event, const std::string& method, const std::string& path, const std::string& agent)
    {
        std::lock_guard guard(mutex_);
        const auto minute = Now() / 60;
        if (minute != minute_) { minute_ = minute; count_ = 0; }
        if (++count_ > 300 || path_.empty()) return; // A flood must not fill the disk.
        // The host's local time with its offset, as the rest of TCard shows times.
        SYSTEMTIME time{}, utc{}; GetLocalTime(&time); GetSystemTime(&utc);
        FILETIME localTicks{}, utcTicks{}; SystemTimeToFileTime(&time, &localTicks); SystemTimeToFileTime(&utc, &utcTicks);
        const auto ticks = [](const FILETIME& value) { return static_cast<long long>((static_cast<uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime); };
        const long long minutes = (ticks(localTicks) - ticks(utcTicks) + (ticks(localTicks) >= ticks(utcTicks) ? 300000000ll : -300000000ll)) / 600000000ll;
        char stamp[48]{};
        sprintf_s(stamp, "%04u-%02u-%02u %02u:%02u:%02u %c%02lld:%02lld", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond,
            minutes < 0 ? '-' : '+', (minutes < 0 ? -minutes : minutes) / 60, (minutes < 0 ? -minutes : minutes) % 60);
        const std::string line = std::string(stamp) + "\t" + Clean(address, 320) + "\t" + event + "\t" + Clean(method, 8) + " " + Clean(path, 200) + "\t" + Clean(agent, 200) + "\r\n";
        HANDLE file = CreateFileW(path_.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER size{};
        if (GetFileSizeEx(file, &size) && size.QuadPart > 512 * 1024) {
            CloseHandle(file);
            MoveFileExW(path_.c_str(), old_.c_str(), MOVEFILE_REPLACE_EXISTING);
            file = CreateFileW(path_.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return;
        }
        DWORD written = 0;
        WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        CloseHandle(file);
    }
private:
    static std::string Clean(const std::string& text, size_t limit)
    {
        std::string out = text.substr(0, limit);
        for (auto& c : out) if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = '?';
        return out;
    }
    std::mutex mutex_;
    std::wstring path_, old_;
    uint64_t minute_ = 0;
    unsigned count_ = 0;
};

struct Request {
    std::string method, path, query;
    std::map<std::string, std::string> headers;
    std::string body;
    std::string Header(const char* name) const { const auto found = headers.find(name); return found == headers.end() ? std::string{} : found->second; }
};
// limit decides the largest body from the request line and headers, before any body byte is accepted.
inline bool ReadRequest(WOLFSSL* ssl, Request& request, const std::function<size_t(const Request&)>& limit)
{
    std::string data;
    const auto deadline = GetTickCount64() + 20000;
    size_t end = std::string::npos;
    char buffer[2048];
    while (end == std::string::npos) {
        if (data.size() > kHeaderLimit || GetTickCount64() > deadline) return false;
        const int got = wolfSSL_read(ssl, buffer, sizeof(buffer));
        if (got <= 0) return false;
        data.append(buffer, static_cast<size_t>(got));
        end = data.find("\r\n\r\n");
    }
    if (end > kHeaderLimit) return false;
    const std::string_view head(data.data(), end);
    const auto lineEnd = head.find("\r\n");
    const auto line = head.substr(0, lineEnd);
    const auto first = line.find(' '), last = line.rfind(' ');
    if (first == line.npos || last == first || line.substr(last + 1).rfind("HTTP/1.", 0) != 0) return false;
    request.method = std::string(line.substr(0, first));
    request.path = std::string(line.substr(first + 1, last - first - 1));
    if (request.path.empty() || request.path[0] != '/' || request.path.size() > 512) return false;
    for (const char c : request.path) if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7f) return false;
    if (const auto query = request.path.find('?'); query != std::string::npos) { request.query = request.path.substr(query + 1); request.path.resize(query); }
    size_t at = lineEnd == head.npos ? head.size() : lineEnd + 2;
    while (at < head.size()) {
        auto next = head.find("\r\n", at);
        if (next == head.npos) next = head.size();
        const auto field = head.substr(at, next - at);
        at = next + 2;
        const auto colon = field.find(':');
        if (colon == field.npos || colon == 0) return false;
        const auto name = Lowered(field.substr(0, colon));
        if (request.headers.size() >= 64 || request.headers.count(name)) { if (name == "content-length" || name == "host" || name == "cookie" || name == "transfer-encoding") return false; continue; }
        request.headers[name] = std::string(Trim(field.substr(colon + 1)));
    }
    if (request.headers.count("transfer-encoding")) return false;
    size_t length = 0;
    if (const auto text = request.Header("content-length"); !text.empty()) {
        if (text.size() > 6 || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
        length = static_cast<size_t>(strtoul(text.c_str(), nullptr, 10));
        if (length > limit(request)) return false;
    }
    request.body = data.substr(end + 4);
    if (request.body.size() > length) return false; // No pipelining: one request per connection.
    while (request.body.size() < length) {
        if (GetTickCount64() > deadline) return false;
        const int got = wolfSSL_read(ssl, buffer, static_cast<int>((std::min)(sizeof(buffer), length - request.body.size())));
        if (got <= 0) return false;
        request.body.append(buffer, static_cast<size_t>(got));
    }
    return true;
}
inline std::string Response(int code, const char* reason, std::string_view type, std::string_view body, std::string_view extra = {})
{
    std::string out = "HTTP/1.1 " + std::to_string(code) + " " + reason + "\r\n";
    if (!type.empty()) { out += "Content-Type: "; out.append(type); out += "\r\n"; }
    out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    out += "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: same-origin\r\nX-Frame-Options: DENY\r\n"
        "Cross-Origin-Resource-Policy: same-origin\r\n"
        "Content-Security-Policy: default-src 'none'; script-src 'self'; connect-src 'self'; style-src 'self'; style-src-attr 'unsafe-inline'; img-src 'self'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'\r\n";
    out.append(extra);
    out += "\r\n";
    out.append(body);
    return out;
}
inline std::string Redirect(const char* location, std::string_view extra = {})
{
    std::string headers = "Location: "; headers += location; headers += "\r\n"; headers.append(extra);
    return Response(303, "See Other", {}, {}, headers);
}
inline std::string FormValue(std::string_view body, std::string_view name);
// Every value of a field that may be sent several times (check boxes), at most `limit` of them.
inline std::vector<std::string> FormList(std::string_view body, std::string_view name, size_t limit)
{
    std::vector<std::string> values;
    while (!body.empty() && values.size() < limit) {
        const auto end = body.find('&');
        const auto pair = body.substr(0, end);
        if (const auto equals = pair.find('='); equals != pair.npos && pair.substr(0, equals) == name) values.push_back(FormValue(pair, name));
        body = end == body.npos ? std::string_view{} : body.substr(end + 1);
    }
    return values;
}
inline std::string FormValue(std::string_view body, std::string_view name)
{
    while (!body.empty()) {
        const auto end = body.find('&');
        const auto pair = body.substr(0, end);
        body = end == body.npos ? std::string_view{} : body.substr(end + 1);
        const auto equals = pair.find('=');
        if (equals == pair.npos || pair.substr(0, equals) != name) continue;
        std::string out;
        const auto value = pair.substr(equals + 1);
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '+') out.push_back(' ');
            else if (value[i] == '%' && i + 2 < value.size() + 0 && isxdigit(static_cast<unsigned char>(value[i + 1])) && isxdigit(static_cast<unsigned char>(value[i + 2]))) {
                out.push_back(static_cast<char>(strtoul(std::string(value.substr(i + 1, 2)).c_str(), nullptr, 16))); i += 2;
            } else out.push_back(value[i]);
        }
        return out;
    }
    return {};
}
inline bool FormHas(std::string_view body, std::string_view name)
{
    while (!body.empty()) {
        const auto end = body.find('&');
        const auto pair = body.substr(0, end);
        body = end == body.npos ? std::string_view{} : body.substr(end + 1);
        const auto equals = pair.find('=');
        if (equals != pair.npos && pair.substr(0, equals) == name) return true;
    }
    return false;
}
inline std::string CookieValue(std::string_view cookies, std::string_view name)
{
    while (!cookies.empty()) {
        const auto end = cookies.find(';');
        const auto pair = Trim(cookies.substr(0, end));
        cookies = end == cookies.npos ? std::string_view{} : cookies.substr(end + 1);
        const auto equals = pair.find('=');
        if (equals != pair.npos && pair.substr(0, equals) == name) return std::string(pair.substr(equals + 1));
    }
    return {};
}
inline bool NoteId(std::string_view id)
{
    return !id.empty() && id.size() <= kIdLimit && std::all_of(id.begin(), id.end(), [](char c) { return Alnum(c) || c == '-' || c == '_'; });
}
// "/note/<id>/edit"
inline bool EditPath(const std::string& path, std::string& id)
{
    if (path.size() < 12 || path.rfind("/note/", 0) != 0 || path.compare(path.size() - 5, 5, "/edit") != 0) return false;
    id = path.substr(6, path.size() - 11);
    return NoteId(id);
}
// "/note/<id>/tags"
inline bool TagsPath(const std::string& path, std::string& id)
{
    if (path.size() < 12 || path.rfind("/note/", 0) != 0 || path.compare(path.size() - 5, 5, "/tags") != 0) return false;
    id = path.substr(6, path.size() - 11);
    return NoteId(id);
}
// "/note/<id>/delete"
inline bool DeletePath(const std::string& path, std::string& id)
{
    if (path.size() < 14 || path.rfind("/note/", 0) != 0 || path.compare(path.size() - 7, 7, "/delete") != 0) return false;
    id = path.substr(6, path.size() - 13);
    return NoteId(id);
}

class Server {
public:
    bool Open(const Config& config)
    {
        config_ = config;
        notes_.Attach(config.fromHost, config.toHost);
        sessions_.Open(config.state, config.auth, config.days);
        journal_.Open(config.state, L"access"); members_.Open(config.state, L"signed");
        allow_.Parse(config.allow); deny_.Parse(config.deny); hosts_ = HostMarks(config.hosts);
        guard_.Open(config.state);
        { const auto digest = Digest(config.auth); owner_ = Hex(digest.data(), digest.size()); }
        if (!seal_.Open() || !device_.Open(config.state + L"\\device.key")) return false;
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0 || wolfSSL_Init() != WOLFSSL_SUCCESS) return false;
        context_ = wolfSSL_CTX_new(wolfSSLv23_server_method());
        if (!context_ || wolfSSL_CTX_SetMinVersion(context_, WOLFSSL_TLSV1_2) != WOLFSSL_SUCCESS) return false;
        return wolfSSL_CTX_use_certificate_buffer(context_, reinterpret_cast<const unsigned char*>(config.certificate.data()), static_cast<long>(config.certificate.size()), WOLFSSL_FILETYPE_ASN1) == WOLFSSL_SUCCESS &&
            wolfSSL_CTX_use_PrivateKey_buffer(context_, reinterpret_cast<const unsigned char*>(config.key.data()), static_cast<long>(config.key.size()), WOLFSSL_FILETYPE_ASN1) == WOLFSSL_SUCCESS;
    }
    void Accept(SOCKET socket, std::string host)
    {
        if (active_.fetch_add(1) >= kConnectionLimit) { active_.fetch_sub(1); closesocket(socket); return; }
        try { std::thread([this, socket, host = std::move(host)] { Serve(socket, host); active_.fetch_sub(1); }).detach(); }
        catch (...) { active_.fetch_sub(1); closesocket(socket); }
    }
private:
    void Serve(SOCKET socket, const std::string& host)
    {
        DWORD timeout = 10000;
        setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        sockaddr_storage peer{}; int size = sizeof(peer); char address[64] = "?";
        if (getpeername(socket, reinterpret_cast<sockaddr*>(&peer), &size) == 0) getnameinfo(reinterpret_cast<sockaddr*>(&peer), size, address, sizeof(address), nullptr, 0, NI_NUMERICHOST);
        // A TLS connection starts with a handshake record (0x16). Anything that starts with a letter is a browser
        // speaking plain HTTP to this port: it gets a redirect to the same address over HTTPS, never any content.
        char first = 0;
        if (recv(socket, &first, 1, MSG_PEEK) == 1 && first >= 'A' && first <= 'Z') { RedirectPlain(socket); closesocket(socket); return; }
        if (WOLFSSL* ssl = wolfSSL_new(context_)) {
            wolfSSL_set_fd(ssl, static_cast<int>(socket));
            if (wolfSSL_accept(ssl) == WOLFSSL_SUCCESS) {
                Request request;
                std::string response;
                try { response = ReadRequest(ssl, request, [this](const Request& head) { return BodyLimit(head); }) ? Route(request, address, host) : Response(400, "Bad Request", "text/plain", "Bad request"); }
                catch (...) { response = Response(500, "Internal Server Error", "text/plain", "Error"); }
                for (size_t sent = 0; sent < response.size();) {
                    const int put = wolfSSL_write(ssl, response.data() + sent, static_cast<int>((std::min)(response.size() - sent, size_t{ 16384 })));
                    if (put <= 0) break;
                    sent += static_cast<size_t>(put);
                }
                wolfSSL_shutdown(ssl);
            }
            wolfSSL_free(ssl);
        }
        closesocket(socket);
    }
    // Reads one bounded plain request head and reflects only a strictly validated Host and path into Location.
    static void RedirectPlain(SOCKET socket)
    {
        std::string head; char buffer[1024];
        while (head.find("\r\n\r\n") == std::string::npos) {
            if (head.size() > 8192) return;
            const int got = recv(socket, buffer, sizeof(buffer), 0);
            if (got <= 0) return;
            head.append(buffer, static_cast<size_t>(got));
        }
        const auto lineEnd = head.find("\r\n");
        const std::string_view line(head.data(), lineEnd);
        const auto space = line.find(' '), last = line.rfind(' ');
        if (space == line.npos || last == space) return;
        const auto path = line.substr(space + 1, last - space - 1);
        if (path.empty() || path[0] != '/' || path.size() > 512) return;
        for (const char c : path) if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7f || c == '"' || c == '<' || c == '>' || c == '\\') return;
        std::string host;
        for (size_t at = lineEnd + 2; at < head.size();) {
            const auto next = head.find("\r\n", at);
            const std::string_view field(head.data() + at, next - at);
            if (field.empty()) break;
            if (field.size() > 5 && Lowered(std::string(field.substr(0, 5))) == "host:") { host = std::string(field.substr(5)); break; }
            at = next + 2;
        }
        while (!host.empty() && host.front() == ' ') host.erase(host.begin());
        while (!host.empty() && host.back() == ' ') host.pop_back();
        if (host.empty() || host.size() > 255) return;
        for (const char c : host) if (!(Alnum(c) || c == '.' || c == '-' || c == ':' || c == '[' || c == ']')) return;
        const std::string response = "HTTP/1.1 301 Moved Permanently\r\nLocation: https://" + host + std::string(path) + "\r\nContent-Length: 0\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n";
        send(socket, response.data(), static_cast<int>(response.size()), 0);
        shutdown(socket, SD_SEND);
    }
    std::string Html(int code, const char* reason, const std::string& page, std::string_view extra = {}) { return Response(code, reason, "text/html; charset=utf-8", page, extra); }
    size_t BodyLimit(const Request& request)
    {
        std::string id;
        if (config_.viewOnly || request.method != "POST" || !(request.path == "/new" || EditPath(request.path, id) || TagsPath(request.path, id))) return kBodyLimit;
        return sessions_.Check(CookieValue(request.Header("cookie"), "tcs")) ? kEditBody : kBodyLimit;
    }
    std::string Csrf(const std::string& token) { const auto digest = Digest("csrf:" + token); return Hex(digest.data(), digest.size()); }
    // Sec-Fetch-Site is set by the browser itself and cannot be forged by page script, so it decides when present.
    // Without it, a present Origin must name this host. ("Origin: null" accompanies same-origin posts from pages
    // that suppress the referrer, so Origin alone cannot be required to match.)
    static bool SameOrigin(const Request& request)
    {
        const auto site = Lowered(request.Header("sec-fetch-site"));
        if (!site.empty()) return site == "same-origin";
        const auto origin = request.Header("origin");
        return origin.empty() || Lowered(origin) == "https://" + Lowered(request.Header("host"));
    }
    // A request that another site caused: fetch metadata other than same-origin or a typed address, or a foreign Referer.
    static bool Foreign(const Request& request)
    {
        const auto site = Lowered(request.Header("sec-fetch-site"));
        if (!site.empty() && site != "same-origin" && site != "none") return true;
        const auto referer = Lowered(request.Header("referer"));
        if (referer.empty()) return false;
        if (referer.rfind("https://", 0) != 0) return true;
        const auto authority = referer.substr(8, referer.find_first_of("/?#", 8) - 8);
        return authority != Lowered(request.Header("host"));
    }
    std::string Route(const Request& request, const std::string& address, const std::string& host)
    {
        const auto& words = Language(config_.japanese);
        const auto key = AddressKey(address);
        const auto agent = request.Header("user-agent");
        // The host name comes from the outer process: empty for private addresses, "-" when a public address has none.
        const std::string who = host.empty() ? key : key + " " + host;
        const auto note = [&](const char* event) { journal_.Add(who, event, request.method, request.path, agent); };
        const auto refuse = [&](const char* event) { note(event); return Response(403, "Forbidden", "text/plain", {}); };
        if (deny_.Match(key)) return refuse("blocked");
        // Addresses on TCard's own allow list are the user's machines; the filters below are for everyone else.
        if (!allow_.Match(key)) {
            if (BlockedAgent(agent)) return refuse("agent");
            if (Foreign(request)) return refuse("referrer");
            if (host == "-" ? config_.named : DeniedHost(host, hosts_)) return refuse(host == "-" ? "no-host" : "host");
        }
        const bool get = request.method == "GET", post = request.method == "POST";
        if (!get && !post) return Response(405, "Method Not Allowed", "text/plain", "Method not allowed", "Allow: GET, POST\r\n");
        if (get && request.path == "/style.css") return Response(200, "OK", "text/css; charset=utf-8", kStyle);
        if (get && request.path == "/app.js") return Response(200, "OK", "text/javascript; charset=utf-8", kScript);
        if (get && request.path == "/gate.js") return Response(200, "OK", "text/javascript; charset=utf-8", kGate);
        if (get && request.path == "/robots.txt") return Response(200, "OK", "text/plain", "User-agent: *\nDisallow: /\n");
        const auto token = CookieValue(request.Header("cookie"), "tcs");
        const bool signedIn = sessions_.Check(token);
        if (!signedIn) return Outside(request, key, who, agent, get, post);
        if (request.path == "/login" || request.path == "/enter") return Redirect("/");
        // The editor script is for signed-in browsers in the edit mode only; nobody else learns that it exists.
        if (get && !config_.viewOnly && request.path == "/edit.js") return Response(200, "OK", "text/javascript; charset=utf-8", kEditScript);
        const auto seen = [&](const char* event) { members_.Add(who, event, request.method, request.path, agent); };
        const auto csrf = Csrf(token);
        if (post) {
            if (!SameOrigin(request) || FormValue(request.body, "csrf") != csrf) return Response(403, "Forbidden", "text/plain", "Forbidden");
            if (request.path == "/logout") { sessions_.Remove(token); seen("logout"); return Redirect("/", "Set-Cookie: tcs=; Max-Age=0; Path=/; Secure; HttpOnly; SameSite=Strict\r\n"); }
            if (std::string doomed; !config_.viewOnly && DeletePath(request.path, doomed)) {
                Writer writer; writer.Text(doomed);
                std::string payload;
                const auto status = notes_.Call(Op::Delete, writer.bytes, payload);
                if (status == Status::Okay) { seen("delete"); return Redirect("/"); }
                seen(("delete-refused-" + std::to_string(static_cast<uint32_t>(status))).c_str());
                return Html(409, "Conflict", MessagePage(words, config_.japanese, status == Status::Missing ? words.missing : status == Status::Modal ? words.modal : status == Status::Busy ? words.busy : words.trashFailed));
            }
            if (std::string tagged; !config_.viewOnly && TagsPath(request.path, tagged)) {
                const auto shown = FormValue(request.body, "base"); auto typed = FormValue(request.body, "tags");
                // Checked existing tags are added to what was typed; TCard checks every name as before.
                for (const auto& extra : FormList(request.body, "add", 32)) if (!extra.empty() && extra.size() <= 512) { typed += ", "; typed += extra; }
                Writer writer; writer.Text(tagged); writer.Text(shown); writer.Text(typed);
                std::string payload; auto status = Status::Invalid;
                // A form that did not arrive whole is refused: a cut-off field must never read as "remove these tags".
                if (FormValue(request.body, "end") == "1" && shown.size() <= kTagLineLimit && typed.size() <= kTagLineLimit) status = notes_.Call(Op::SetTags, writer.bytes, payload);
                if (status == Status::Okay) { seen("tags"); return Redirect(("/note/" + tagged).c_str()); }
                seen(("tags-refused-" + std::to_string(static_cast<uint32_t>(status))).c_str());
                return Html(409, "Conflict", MessagePage(words, config_.japanese, status == Status::Missing ? words.missing : status == Status::Modal ? words.modal : status == Status::Busy ? words.busy : words.tagsFailed));
            }
            std::string target;
            const bool creating = request.path == "/new";
            if (!config_.viewOnly && (creating || EditPath(request.path, target))) {
                // A form with a missing field is refused outright; it is never read as "empty".
                // marked: sent by the tool bar script; the note travels as marked lines and the plain fields are not used.
                const bool marked = FormValue(request.body, "m") == "1";
                const char* textField = marked ? "mtext" : "text"; const char* baseField = marked ? "mbase" : "base";
                if (!FormHas(request.body, "title") || !FormHas(request.body, textField) || (!creating && (!FormHas(request.body, baseField) || !FormHas(request.body, "title0"))))
                    return Response(400, "Bad Request", "text/plain", "Bad request");
                Draft draft; draft.id = target;
                draft.title = FormValue(request.body, "title"); draft.text = FormValue(request.body, "text");
                draft.title0 = FormValue(request.body, "title0"); draft.base = FormValue(request.body, "base");
                if (marked) { draft.mtext = FormValue(request.body, "mtext"); draft.mbase = FormValue(request.body, "mbase"); draft.rich = true; }
                const std::string& sentText = marked ? draft.mtext : draft.text; const std::string& sentBase = marked ? draft.mbase : draft.base;
                Writer writer;
                if (creating) { writer.Text(draft.title); writer.Text(sentText); }
                else { writer.Text(draft.id); writer.Text(draft.title0); writer.Text(draft.title); writer.Text(sentBase); writer.Text(sentText); }
                std::string payload;
                auto status = Status::Invalid;
                if (draft.title.size() <= kTitleLimit && draft.title0.size() <= kTitleLimit && sentText.size() <= 2 * kEditLimit && sentBase.size() <= 2 * kEditLimit && writer.bytes.size() <= kRequestLimit)
                    status = notes_.Call(creating ? (marked ? Op::CreateMarked : Op::Create) : (marked ? Op::SaveMarked : Op::Save), writer.bytes, payload);
                if (status == Status::Okay) {
                    Reader reader{ payload }; std::string saved;
                    if (!reader.Text(saved, kIdLimit) || !reader.End() || !NoteId(saved)) return Response(502, "Bad Gateway", "text/plain", "Error");
                    seen(creating ? "create" : "save");
                    return Redirect(("/note/" + saved).c_str());
                }
                // Nothing was saved: the form comes back with everything the user typed. The journal keeps the reason code.
                seen(((creating ? "create-refused-" : "save-refused-") + std::to_string(static_cast<uint32_t>(status))).c_str());
                const char* message = status == Status::Held ? words.held : status == Status::Blank ? words.blank : status == Status::Fixed ? words.fixed :
                    status == Status::Busy ? words.busy : status == Status::Missing ? words.missing : status == Status::Modal ? words.modal : status == Status::Store ? words.store : status == Status::Locked ? words.locked : words.failed;
                return Html(409, "Conflict", EditPage(words, config_.japanese, csrf, draft, message));
            }
            return Response(404, "Not Found", "text/plain", "Not found");
        }
        if (!config_.viewOnly && request.path == "/new") { seen("new"); return Html(200, "OK", EditPage(words, config_.japanese, csrf, Draft{}, nullptr)); }
        if (std::string doomed; !config_.viewOnly && DeletePath(request.path, doomed)) return Html(200, "OK", TrashPage(words, config_.japanese, csrf, doomed));
        if (std::string target; !config_.viewOnly && EditPath(request.path, target)) {
            Writer writer; writer.Text(target);
            std::string payload;
            const auto status = notes_.Call(Op::Open, writer.bytes, payload);
            if (status != Status::Okay) seen(("edit-refused-" + std::to_string(static_cast<uint32_t>(status))).c_str());
            if (status == Status::Busy) return Html(503, "Service Unavailable", MessagePage(words, config_.japanese, words.busy));
            if (status == Status::Modal) return Html(503, "Service Unavailable", MessagePage(words, config_.japanese, words.modal));
            if (status == Status::Error || status == Status::Invalid) return Html(500, "Internal Server Error", MessagePage(words, config_.japanese, words.failed));
            if (status == Status::Fixed) return Html(200, "OK", MessagePage(words, config_.japanese, words.fixed));
            Reader reader{ payload }; Summary summary; Draft draft; draft.id = target;
            if (status != Status::Okay || !reader.Entry(summary) || !reader.Text(draft.base, kEditLimit) || !reader.Text(draft.mbase, 2 * kEditLimit) || !reader.End()) return Html(404, "Not Found", MessagePage(words, config_.japanese, words.missing));
            draft.title0 = draft.title = summary.title; draft.text = draft.base; draft.mtext = draft.mbase; draft.rich = (summary.flags & kFlagRich) != 0;
            seen("edit");
            return Html(200, "OK", EditPage(words, config_.japanese, csrf, draft, nullptr));
        }
        // Tags are asked separately; without an answer the pages are exactly what they were before tags existed.
        const auto readTags = [&](std::string_view wanted, TagView& view) {
            if (wanted.size() > kTagLimit) wanted = {};
            Writer ask; ask.Text(wanted); std::string answer;
            if (notes_.Call(Op::Tags, ask.bytes, answer) != Status::Okay) return;
            Reader reader{ answer }; TagView next; uint64_t count = 0;
            if (!reader.Text(next.active, kTagLimit) || !reader.Number(count) || count > 100000) return;
            for (uint64_t i = 0; i < count; ++i) { std::string name; uint64_t used = 0; if (!reader.Text(name, kTagLimit) || !reader.Number(used)) return; next.rows.emplace_back(std::move(name), used); }
            if (!reader.Number(count) || count > 100000) return;
            for (uint64_t i = 0; i < count; ++i) {
                std::string id, names; uint64_t hit = 0;
                if (!reader.Text(id, kIdLimit) || !reader.Text(names, kTagLineLimit) || !reader.Number(hit) || hit > 1) return;
                if (!NoteId(id)) continue;
                if (hit) next.hits.insert(id);
                next.notes.emplace(std::move(id), std::move(names));
            }
            if (!reader.End()) return;
            next.known = true; view = std::move(next);
        };
        if (request.path == "/") {
            seen("list");
            std::string payload;
            if (notes_.Call(Op::List, {}, payload) != Status::Okay) return Html(503, "Service Unavailable", MessagePage(words, config_.japanese, words.busy));
            Reader reader{ payload };
            uint64_t count = 0;
            std::vector<Summary> notes;
            if (!reader.Number(count) || count > 100000) return Response(502, "Bad Gateway", "text/plain", "Error");
            for (uint64_t i = 0; i < count; ++i) { Summary summary; if (!reader.Entry(summary)) return Response(502, "Bad Gateway", "text/plain", "Error"); if (NoteId(summary.id)) notes.push_back(std::move(summary)); }
            // The order is a per-browser display choice kept in a cookie; nothing about it reaches TCard.
            Order order; std::string_view remember;
            const auto wanted = FormValue(request.query, "sort");
            const bool chosen = ParseOrder(wanted, order);
            if (!chosen) ParseOrder(CookieValue(request.Header("cookie"), "tcv"), order);
            const std::string cookie = std::string("Set-Cookie: tcv=") + order.field + order.direction + "; Max-Age=31536000; Path=/; Secure; HttpOnly; SameSite=Strict\r\n";
            if (chosen) remember = cookie;
            TagView tags; readTags(FormValue(request.query, "tag"), tags);
            if (tags.active == "/") std::erase_if(notes, [&](const Summary& note) { const auto found = tags.notes.find(note.id); return found != tags.notes.end() && !found->second.empty(); });
            else if (!tags.active.empty()) std::erase_if(notes, [&](const Summary& note) { return !tags.hits.contains(note.id); });
            Arrange(notes, order);
            return Html(200, "OK", ListPage(words, config_.japanese, config_.viewOnly, csrf, notes, order, tags), remember);
        }
        if (request.path.rfind("/note/", 0) == 0) {
            auto id = request.path.substr(6);
            // "/note/<id>/body" serves only the rendered body, for the live refresh of an open note.
            const bool fragment = id.size() > 5 && id.compare(id.size() - 5, 5, "/body") == 0;
            if (fragment) id.resize(id.size() - 5);
            if (!NoteId(id)) return Html(404, "Not Found", MessagePage(words, config_.japanese, words.missing));
            Writer writer; writer.Text(id);
            std::string payload;
            const auto status = notes_.Call(Op::Get, writer.bytes, payload);
            if (status == Status::Busy) return Html(503, "Service Unavailable", MessagePage(words, config_.japanese, words.busy));
            Reader reader{ payload };
            Note note;
            if (status != Status::Okay || !reader.Entry(note.summary) || !reader.Text(note.text, kResponseLimit) || !reader.Text(note.font, 512) || !reader.Number(note.size) || !reader.End()) return Html(404, "Not Found", MessagePage(words, config_.japanese, words.missing));
            if (fragment) return Html(200, "OK", Body(note));
            seen("note"); // The once-a-second body refresh above is not recorded.
            TagView tags; readTags({}, tags);
            const auto tagged = tags.notes.find(id);
            return Html(200, "OK", NotePage(words, config_.japanese, config_.viewOnly, csrf, note, tagged == tags.notes.end() ? std::string_view() : std::string_view(tagged->second), !config_.viewOnly && tags.known, &tags.rows));
        }
        return Html(404, "Not Found", MessagePage(words, config_.japanese, words.missing));
    }
    // Everything a visitor without a session can reach: the neutral top page with its traps, the step that
    // grants the gate cookie, and the password page that requires that cookie.
    std::string Outside(const Request& request, const std::string& key, const std::string& who, const std::string& agent, bool get, bool post)
    {
        const auto& words = Language(config_.japanese);
        const auto note = [&](const char* event) { journal_.Add(who, event, request.method, request.path, agent); };
        const auto cookies = request.Header("cookie");
        // A trapped browser stays trapped when it returns from another address.
        if (seal_.Check("deny", CookieValue(cookies, "tcd"), kTrapSeconds, {})) guard_.Trap(key);
        const auto trap = [&](const char* event) {
            guard_.Trap(key); note(event);
            return "Set-Cookie: tcd=" + seal_.Issue("deny", kTrapSeconds, {}) + "; Max-Age=" + std::to_string(kTrapSeconds) + "; Path=/; Secure; HttpOnly; SameSite=Strict\r\n";
        };
        // Traps answer like an ordinary page so that nothing tells the client it was caught.
        if (post && request.path == "/signin") return Html(401, "Unauthorized", LoginPage(words, config_.japanese, words.wrong), trap("honeypot-form"));
        if (get && request.path == "/account/recover") {
            const auto purpose = Lowered(request.Header("sec-purpose") + " " + request.Header("purpose"));
            if (purpose.find("prefetch") != std::string::npos || purpose.find("prerender") != std::string::npos) return Response(204, "No Content", {}, {});
            return Html(200, "OK", TopPage(config_.japanese, seal_.Issue("enter", kEnterSeconds, {})), trap("honeypot-link"));
        }
        if (ProbePath(request.path)) return Response(404, "Not Found", "text/plain", "Not found", trap("probe"));
        if (request.path == "/enter") {
            if (!post) return Redirect("/");
            if (!SameOrigin(request)) return Response(403, "Forbidden", "text/plain", "Forbidden");
            if (!seal_.Check("enter", FormValue(request.body, "t"), kEnterSeconds, {})) return Redirect("/");
            note("enter");
            return Redirect("/login", "Set-Cookie: tcg=" + seal_.Issue("gate", kGateSeconds, agent) + "; Max-Age=" + std::to_string(kGateSeconds) + "; Path=/; Secure; HttpOnly; SameSite=Strict\r\n");
        }
        if (request.path == "/login") {
            if (post && !SameOrigin(request)) return Response(403, "Forbidden", "text/plain", "Forbidden");
            // Without the gate cookie the password is not even looked at.
            if (!seal_.Check("gate", CookieValue(cookies, "tcg"), kGateSeconds, agent)) { if (post) note("login-without-gate"); return Redirect("/"); }
            if (get) return Html(200, "OK", LoginPage(words, config_.japanese, nullptr));
            if (guard_.Trapped(key)) { note("login-trapped"); return Html(401, "Unauthorized", LoginPage(words, config_.japanese, words.wrong)); }
            // The mark a browser received at an earlier sign-in with the current password.
            const bool known = device_.Check("device", CookieValue(cookies, "tck"), kDeviceSeconds, owner_);
            if (const auto wait = guard_.Locked(key, known)) { note("login-locked"); return Html(429, "Too Many Requests", LoginPage(words, config_.japanese, words.wait), "Retry-After: " + std::to_string(wait) + "\r\n"); }
            const auto password = FormValue(request.body, "password");
            bool okay = false;
            { std::lock_guard guard(verify_); okay = VerifyRecord(config_.auth, password); } // One derivation at a time bounds CPU use.
            if (!okay) {
                if (!guard_.Fail(key)) { note("login-failed"); return Html(401, "Unauthorized", LoginPage(words, config_.japanese, words.wrong)); }
                note("login-failed-locked");
                return Html(429, "Too Many Requests", LoginPage(words, config_.japanese, words.wait), "Retry-After: " + std::to_string(guard_.Locked(key, known)) + "\r\n");
            }
            guard_.Pass(key); members_.Add(who, "login", request.method, request.path, agent);
            const auto created = sessions_.Create();
            if (created.empty()) return Response(500, "Internal Server Error", "text/plain", "Error");
            return Redirect("/", "Set-Cookie: tcs=" + created + "; Max-Age=" + std::to_string(sessions_.Lifetime()) + "; Path=/; Secure; HttpOnly; SameSite=Strict\r\n"
                "Set-Cookie: tcg=; Max-Age=0; Path=/; Secure; HttpOnly; SameSite=Strict\r\n"
                "Set-Cookie: tck=" + device_.Issue("device", kDeviceSeconds, owner_) + "; Max-Age=" + std::to_string(kDeviceSeconds) + "; Path=/; Secure; HttpOnly; SameSite=Strict\r\n");
        }
        if (get && request.path == "/") { note("visit"); return Html(200, "OK", TopPage(config_.japanese, seal_.Issue("enter", kEnterSeconds, {}))); }
        return get ? Redirect("/") : Response(403, "Forbidden", "text/plain", "Forbidden");
    }
    Config config_;
    Notes notes_;
    Sessions sessions_;
    Guard guard_;
    Rules allow_, deny_;
    std::vector<std::string> hosts_;
    Seal seal_, device_;
    std::string owner_;
    Journal journal_, members_;
    std::mutex verify_;
    std::atomic<long> active_{ 0 };
    WOLFSSL_CTX* context_ = nullptr;
};

inline int RunInner(HANDLE control)
{
    uint32_t code = 0;
    std::string payload;
    Config config;
    static Server server; // Detached connection threads outlive this frame until ExitProcess.
    if (!ReadFrame(control, code, payload, 65536) || code != kControlConfig || !ParseConfig(payload, config) || !server.Open(config)) return 6;
    SecureZeroMemory(payload.data(), payload.size());
    while (ReadFrame(control, code, payload, 512)) {
        if (code != kControlSocket || payload.size() < 8 || payload.size() > 8 + 253) continue;
        uint64_t value = 0; memcpy(&value, payload.data(), 8);
        server.Accept(static_cast<SOCKET>(value), payload.substr(8));
    }
    return 0; // Control pipe closed: the outer process is stopping.
}
}
