#pragma once
// Optional master password. When TCard holds the master key, stored key material is wrapped with it and
// nothing else on the machine opens it; the recovery words remain the way back after a forgotten password.
// Without a master key the existing storage form is left exactly as it is.
#include <windows.h>
#include <wincrypt.h>
#include <array>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "card_assets.h"
#include "card_sync_crypto.h"

namespace tcard_master {
inline constexpr wchar_t kVariable[] = L"TCARD_MASTER_KEY";
inline constexpr char kMagic[4] = { 'T', 'C', 'M', '1' };
struct State { std::array<uint8_t, 32> key{}; bool set = false; std::once_flag once; };
inline State& state() { static State value; return value; }
// A worker receives the key from TCard in its environment block and removes it at first use.
inline bool Active()
{
    auto& current = state();
    std::call_once(current.once, [&] {
        wchar_t text[80]{};
        const DWORD length = GetEnvironmentVariableW(kVariable, text, ARRAYSIZE(text));
        if (length == 64 && !current.set) {
            bool valid = true;
            for (size_t i = 0; i < 32 && valid; ++i) {
                int value = 0;
                for (size_t j = 0; j < 2; ++j) {
                    const wchar_t c = text[i * 2 + j];
                    const int digit = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1;
                    if (digit < 0) valid = false;
                    value = value * 16 + digit;
                }
                current.key[i] = static_cast<uint8_t>(value);
            }
            current.set = valid;
        }
        if (length) SetEnvironmentVariableW(kVariable, nullptr);
        SecureZeroMemory(text, sizeof(text));
    });
    return current.set;
}
inline void Set(const uint8_t* key) { Active(); auto& current = state(); memcpy(current.key.data(), key, 32); current.set = true; }
inline void Clear() { Active(); auto& current = state(); SecureZeroMemory(current.key.data(), 32); current.set = false; }
inline bool Wrapped(const BYTE* data, size_t size) { return data && size > 4 && memcmp(data, kMagic, 4) == 0; }
// AES-256-GCM through the shared envelope; the purpose text (the caller's entropy) is bound into it.
inline bool Wrap(const uint8_t* key, bool open, const BYTE* input, size_t size, const BYTE* purpose, size_t purposeSize, std::vector<BYTE>& output)
{
    tcard_crypto::Keys keys; keys.publicKey[0] = 4; memcpy(keys.dataKey.data(), key, 32);
    tcard_crypto::Context context; context.kind = 5; memcpy(context.generation.data(), "TCardMasterWrap1", 16);
    std::vector<BYTE> label{ 'T', 'C', 'M', '1', ':' };
    if (purposeSize) label.insert(label.end(), purpose, purpose + purposeSize);
    const auto hex = tcard_asset::hash(label);
    if (hex.size() != 64) return false;
    for (size_t i = 0; i < 32; ++i) {
        const auto digit = [](wchar_t c) { return c <= L'9' ? c - L'0' : (c | 0x20) - L'a' + 10; };
        context.object[i] = static_cast<uint8_t>((digit(hex[i * 2]) << 4) | digit(hex[i * 2 + 1]));
    }
    if (open) {
        if (!Wrapped(input, size)) return false;
        const tcard_crypto::Bytes envelope(input + 4, input + size);
        tcard_crypto::Bytes plain;
        if (!tcard_crypto::Open(keys, context, envelope, plain)) return false;
        output.assign(plain.begin(), plain.end());
        if (!plain.empty()) SecureZeroMemory(plain.data(), plain.size());
        return true;
    }
    tcard_crypto::Bytes plain(input, input + size), envelope;
    const bool sealed = tcard_crypto::Seal(keys, context, plain, envelope);
    if (!plain.empty()) SecureZeroMemory(plain.data(), plain.size());
    if (!sealed) return false;
    output.assign(kMagic, kMagic + 4); output.insert(output.end(), envelope.begin(), envelope.end());
    return true;
}
inline bool Result(const std::vector<BYTE>& bytes, DATA_BLOB* out)
{
    out->pbData = static_cast<BYTE*>(LocalAlloc(LMEM_FIXED, bytes.empty() ? 1 : bytes.size()));
    if (!out->pbData) return false;
    if (!bytes.empty()) memcpy(out->pbData, bytes.data(), bytes.size());
    out->cbData = static_cast<DWORD>(bytes.size());
    return true;
}
// Drop-in for the sealing calls used by storage and synchronization; the caller frees the result with LocalFree as before.
inline BOOL ProtectData(DATA_BLOB* in, LPCWSTR description, DATA_BLOB* entropy, PVOID reserved, CRYPTPROTECT_PROMPTSTRUCT* prompt, DWORD flags, DATA_BLOB* out)
{
    if (!Active()) return CryptProtectData(in, description, entropy, reserved, prompt, flags, out);
    std::vector<BYTE> sealed;
    return Wrap(state().key.data(), false, in->pbData, in->cbData, entropy ? entropy->pbData : nullptr, entropy ? entropy->cbData : 0, sealed) && Result(sealed, out);
}
inline BOOL UnprotectData(DATA_BLOB* in, LPWSTR* description, DATA_BLOB* entropy, PVOID reserved, CRYPTPROTECT_PROMPTSTRUCT* prompt, DWORD flags, DATA_BLOB* out)
{
    // The form of the stored bytes decides: a wrapped value opens only with the master key.
    if (!Wrapped(in->pbData, in->cbData)) return CryptUnprotectData(in, description, entropy, reserved, prompt, flags, out);
    if (!Active()) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    std::vector<BYTE> plain;
    const bool okay = Wrap(state().key.data(), true, in->pbData, in->cbData, entropy ? entropy->pbData : nullptr, entropy ? entropy->cbData : 0, plain) && Result(plain, out);
    if (!plain.empty()) SecureZeroMemory(plain.data(), plain.size());
    if (!okay) SetLastError(ERROR_INVALID_DATA);
    return okay;
}
// The environment block for a worker: this process's own, plus the key when one is held.
inline std::vector<wchar_t> Environment()
{
    std::vector<wchar_t> block;
    if (!Active()) return block;
    if (wchar_t* current = GetEnvironmentStringsW()) {
        const wchar_t* end = current;
        while (*end) end += wcslen(end) + 1;
        block.assign(static_cast<const wchar_t*>(current), end);
        FreeEnvironmentStringsW(current);
    }
    std::wstring entry = std::wstring(kVariable) + L"=";
    for (const auto byte : state().key) { entry += L"0123456789abcdef"[byte >> 4]; entry += L"0123456789abcdef"[byte & 15]; }
    block.insert(block.end(), entry.begin(), entry.end()); block.push_back(L'\0'); block.push_back(L'\0');
    SecureZeroMemory(entry.data(), entry.size() * sizeof(wchar_t));
    return block;
}
}
