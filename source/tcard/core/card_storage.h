#pragma once
#include "card_sync_crypto.h"
#include <string>

// Native encrypted file boundary; networking and identity provisioning stay in TCardSync.
namespace tcard_storage {
// Required also returns true for an interrupted or locked encrypted store.
bool Required(const std::wstring& path);
bool Ready(const std::wstring& path);
bool Resume(const std::wstring& root,std::string& error);
// Load only the local data key/public identity after checking active controls; no signing key.
bool LoadKey(const std::wstring& root,tcard_crypto::Keys& keys);
bool Matches(const std::wstring& path,const tcard_crypto::Keys& keys);
bool Pack(const std::wstring& path,const tcard_crypto::Bytes& plain,tcard_crypto::Bytes& stored);
bool Unpack(const std::wstring& path,const tcard_crypto::Bytes& stored,tcard_crypto::Bytes& plain);
// Caller owns/quiesces the native store. No automatic key rotation or group switch.
// Durable pending state blocks ordinary reads/writes until verified conversion completes.
bool Enable(const std::wstring& root,const tcard_crypto::Keys& keys,std::string& error);
// A completed encrypted root whose key control exists but cannot be opened by this Windows account
// (reinstalled Windows, recreated profile, folder moved to another PC). Content is untouched.
bool Orphaned(const std::wstring& path);
// Rebuild the key control of such a root from keys derived from the recovery words. Every stored
// object must authenticate first; with commit=false nothing is written. Content is never rewritten.
// Unencrypted files copied into the root are moved to the sibling "<root>-recovery" folder on commit.
bool Rebind(const std::wstring& root,const tcard_crypto::Keys& keys,bool commit,std::string& error);
// Active root with a readable key: move unencrypted files that were copied in to "<root>-recovery\unencrypted".
// Reads only the four-byte mark of each file; call it after a failed load, not routinely.
bool Settle(const std::wstring& root,unsigned& moved,std::string& error);
}
