#pragma once
// Browser-access secrets kept outside the isolated web process's reach.
// Files are bound to the Windows user with DPAPI; the password itself is never stored.
#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <wolfssl/options.h>
#include <wolfssl/wolfcrypt/pwdbased.h>
#include <wolfssl/wolfcrypt/sha256.h>
#include <wolfssl/wolfcrypt/random.h>
#include <wolfssl/wolfcrypt/wc_port.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace tcard_portal {
// Eight is the user's chosen minimum; online guessing is bounded by the login delays, not by length alone.
inline constexpr size_t kPasswordMinimum = 8, kPasswordLimit = 256;
inline constexpr uint32_t kIterations = 200000;
inline constexpr char kRecordMagic[4] = { 'T', 'W', 'A', '1' };
// magic(4) | iterations(4, LE) | salt(16) | PBKDF2-HMAC-SHA256(32)
inline constexpr size_t kRecordSize = 4 + 4 + 16 + 32;

inline bool Ready()
{
    static std::once_flag once;
    static bool ready = false;
    std::call_once(once, [] { ready = wolfCrypt_Init() == 0; });
    return ready;
}
inline bool Random(void* data, size_t size)
{
    if (!Ready()) return false;
    WC_RNG rng;
    if (wc_InitRng(&rng) != 0) return false;
    const bool okay = wc_RNG_GenerateBlock(&rng, static_cast<byte*>(data), static_cast<word32>(size)) == 0;
    wc_FreeRng(&rng);
    return okay;
}
inline std::array<unsigned char, 32> Digest(std::string_view data)
{
    std::array<unsigned char, 32> out{};
    wc_Sha256 hash;
    if (Ready() && wc_InitSha256(&hash) == 0) {
        wc_Sha256Update(&hash, reinterpret_cast<const byte*>(data.data()), static_cast<word32>(data.size()));
        wc_Sha256Final(&hash, out.data());
        wc_Sha256Free(&hash);
    }
    return out;
}
inline std::string Hex(const unsigned char* data, size_t size)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < size; ++i) { out.push_back(digits[data[i] >> 4]); out.push_back(digits[data[i] & 15]); }
    return out;
}
inline bool Same(const unsigned char* left, const unsigned char* right, size_t size)
{
    unsigned char difference = 0;
    for (size_t i = 0; i < size; ++i) difference |= static_cast<unsigned char>(left[i] ^ right[i]);
    return difference == 0;
}
inline bool Derive(std::string_view password, const unsigned char* salt, uint32_t iterations, unsigned char* out)
{
    return Ready() && wc_PBKDF2(out, reinterpret_cast<const byte*>(password.data()), static_cast<int>(password.size()), salt, 16,
        static_cast<int>(iterations), 32, WC_SHA256) == 0;
}
// The password is UTF-8. Length limits are checked by the caller's UI as well.
inline bool MakeRecord(std::string_view password, std::string& record)
{
    if (password.size() < kPasswordMinimum || password.size() > kPasswordLimit) return false;
    unsigned char salt[16]{}, hash[32]{};
    if (!Random(salt, sizeof(salt)) || !Derive(password, salt, kIterations, hash)) return false;
    record.assign(kRecordMagic, 4);
    for (int i = 0; i < 4; ++i) record.push_back(static_cast<char>((kIterations >> (8 * i)) & 0xff));
    record.append(reinterpret_cast<const char*>(salt), sizeof(salt));
    record.append(reinterpret_cast<const char*>(hash), sizeof(hash));
    SecureZeroMemory(hash, sizeof(hash));
    return true;
}
inline bool ValidRecord(std::string_view record)
{
    if (record.size() != kRecordSize || memcmp(record.data(), kRecordMagic, 4) != 0) return false;
    uint32_t iterations = 0;
    for (int i = 0; i < 4; ++i) iterations |= static_cast<uint32_t>(static_cast<unsigned char>(record[4 + i])) << (8 * i);
    return iterations >= 100000 && iterations <= 5000000;
}
inline bool VerifyRecord(std::string_view record, std::string_view password)
{
    if (!ValidRecord(record) || password.empty() || password.size() > kPasswordLimit) return false;
    uint32_t iterations = 0;
    for (int i = 0; i < 4; ++i) iterations |= static_cast<uint32_t>(static_cast<unsigned char>(record[4 + i])) << (8 * i);
    unsigned char hash[32]{};
    const auto* bytes = reinterpret_cast<const unsigned char*>(record.data());
    const bool okay = Derive(password, bytes + 8, iterations, hash) && Same(hash, bytes + 24, 32);
    SecureZeroMemory(hash, sizeof(hash));
    return okay;
}

inline bool ReadFileBytes(const std::wstring& path, std::string& bytes, DWORD limit = 1u << 20)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool okay = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= limit;
    if (okay) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        okay = bytes.empty() || (ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) && got == bytes.size());
    }
    CloseHandle(file);
    return okay;
}
// Write a sibling temporary file, flush it, then replace the target in one step.
inline bool WriteFileBytes(const std::wstring& path, std::string_view bytes)
{
    const std::wstring temporary = path + L".new";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const bool written = (bytes.empty() || (WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &put, nullptr) && put == bytes.size())) && FlushFileBuffers(file);
    CloseHandle(file);
    if (!written || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(temporary.c_str()); return false; }
    return true;
}
inline bool Protect(std::string_view plain, std::string& sealed)
{
    DATA_BLOB in{ static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data())) }, out{};
    if (!CryptProtectData(&in, L"TCard browser access", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    sealed.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    return true;
}
inline bool Unprotect(std::string_view sealed, std::string& plain)
{
    DATA_BLOB in{ static_cast<DWORD>(sealed.size()), reinterpret_cast<BYTE*>(const_cast<char*>(sealed.data())) }, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    plain.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}
inline bool SaveSealed(const std::wstring& path, std::string_view plain)
{
    std::string sealed;
    return Protect(plain, sealed) && WriteFileBytes(path, sealed);
}
inline bool LoadSealed(const std::wstring& path, std::string& plain)
{
    std::string sealed;
    return ReadFileBytes(path, sealed) && Unprotect(sealed, plain);
}

inline std::wstring AuthPath(const std::wstring& directory) { return directory + L"\\auth.bin"; }
inline std::wstring KeyPath(const std::wstring& directory) { return directory + L"\\key.bin"; }
inline std::wstring CertificatePath(const std::wstring& directory) { return directory + L"\\certificate.der"; }
// SHA-256 of the DER certificate, as browsers display it (upper-case, colon separated).
inline std::wstring Fingerprint(const std::wstring& directory)
{
    std::string der;
    if (!ReadFileBytes(CertificatePath(directory), der) || der.empty()) return {};
    const auto digest = Digest(der);
    static const wchar_t digits[] = L"0123456789ABCDEF";
    std::wstring out;
    for (size_t i = 0; i < digest.size(); ++i) { if (i) out.push_back(L':'); out.push_back(digits[digest[i] >> 4]); out.push_back(digits[digest[i] & 15]); }
    return out;
}
}
