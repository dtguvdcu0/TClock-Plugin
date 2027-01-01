#pragma once
#include "card_tags.h"
#include "card_sync_bridge.h"
#include <map>
#include <mutex>
#include <set>

// Tags between devices. Nothing here touches notes, the operation journal or their wire formats: two peers that
// both advertise the "Tags" capability add one optional object to the inventory payloads they already exchange.
// A peer without the capability is sent nothing and is never understood to say "no tags".
//
// Owner (TCard) and worker (TCardSync) meet in the private mailbox: the owner publishes its whole table in
// tags-out.json, the worker publishes the union with what peers sent in tags-in.json. Each side writes only its
// own file. Both carry the owner's epoch, a random token renewed at every owner start and whenever the notes
// are replaced by another source, so a table left from before is never merged into the new notes.
namespace tcard_tagwire {
constexpr wchar_t outName[] = L"tags-out.json", inName[] = L"tags-in.json";
constexpr size_t maxTable = 4 * 1024 * 1024; // Characters of one encoded table; a larger one is not exchanged.
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValue;

inline std::wstring Pack(const std::wstring& epoch, const tcard_tags::Store& store)
{
    JsonObject root; root.Insert(L"Version", JsonValue::CreateNumberValue(1)); root.Insert(L"Epoch", JsonValue::CreateStringValue(epoch));
    root.Insert(L"Store", JsonObject::Parse(tcard_tags::Encode(store))); return std::wstring(root.Stringify());
}
inline bool Unpack(const std::wstring& text, std::wstring& epoch, tcard_tags::Store& store)
{
    epoch.clear(); store = {};
    try {
        const auto root = JsonObject::Parse(text); if (root.GetNamedNumber(L"Version") != 1) return false;
        epoch = root.GetNamedString(L"Epoch"); if (epoch.empty() || epoch.size() > 64) return false;
        return tcard_tags::Decode(std::wstring(root.GetNamedObject(L"Store").Stringify()), store);
    } catch (...) { epoch.clear(); store = {}; return false; }
}

// Worker side. One message per direction and session:
//   request {Version, Digest, Table?}   Table only when the peer is not known to hold this digest already
//   reply   {Version, Digest, Table?}   Digest after merging the request; Table only when the digests still differ
// Every function returns an empty text or does nothing on any failure: tags are optional in a session.
struct Channel {
    std::wstring mailbox;
    std::mutex mutex;
    tcard_bridge::Stamp stamp{}; bool known = false, digested = false;
    std::wstring epoch, digest; tcard_tags::Store local;
    std::map<std::wstring, std::wstring> peers; // Last digest each peer reported.
    std::set<std::wstring> plain;               // Peers whose last session did not offer tags (an older build).

    // A note session with this peer ran; `tags` tells whether it offered the tag exchange. Only told to the owner as a
    // count, so the user can see why tags do not reach that device. Never changes what is sent.
    void Seen(const std::wstring& peer, bool tags)
    {
        try { std::lock_guard lock(mutex); if (tags) plain.erase(peer); else if (plain.size() < 64) plain.insert(peer); } catch (...) { }
    }
    size_t Plain() { try { std::lock_guard lock(mutex); return plain.size(); } catch (...) { return 0; } }

    // Caller holds the mutex. Re-reads the owner's table only when its file was replaced.
    bool Load()
    {
        tcard_bridge::Stamp current;
        if (mailbox.empty() || !tcard_bridge::Fingerprint(mailbox, outName, current)) { known = false; return false; }
        if (known && current == stamp) return true;
        std::wstring text, next; tcard_tags::Store store;
        if (!tcard_bridge::Read(mailbox, outName, text) || !Unpack(text, next, store)) { known = false; return false; }
        // What peers added stays until the owner has taken it over, unless the owner started anew.
        if (next == epoch) tcard_tags::Merge(store, local); else peers.clear();
        local = std::move(store); epoch = std::move(next); stamp = current; known = true; digested = false; return true;
    }
    const std::wstring& Digest() { if (!digested) { digest = tcard_tags::Digest(local); digested = true; } return digest; }
    std::wstring Message(bool table)
    {
        JsonObject message; message.Insert(L"Version", JsonValue::CreateNumberValue(1)); message.Insert(L"Digest", JsonValue::CreateStringValue(Digest()));
        if (table) { const auto encoded = tcard_tags::Encode(local); if (encoded.size() > maxTable) return {}; message.Insert(L"Table", JsonObject::Parse(encoded)); }
        return std::wstring(message.Stringify());
    }
    // Merges a peer's table; the union goes to the owner, which alone writes the notes' tag store.
    void Take(const JsonObject& message)
    {
        if (!message.HasKey(L"Table")) return;
        const auto text = std::wstring(message.GetNamedObject(L"Table").Stringify()); tcard_tags::Store theirs;
        if (text.size() > maxTable || !tcard_tags::Decode(text, theirs) || !tcard_tags::Merge(local, theirs)) return;
        digested = false; tcard_bridge::Publish(mailbox, inName, Pack(epoch, local));
    }
    std::wstring Request(const std::wstring& peer)
    {
        try { std::lock_guard lock(mutex); if (!Load()) return {};
            const auto found = peers.find(peer); const bool table = found == peers.end() || found->second != Digest();
            return Message(table);
        } catch (...) { return {}; }
    }
    std::wstring Reply(const std::wstring& peer, const std::wstring& request)
    {
        try { std::lock_guard lock(mutex); if (!Load()) return {};
            const auto message = JsonObject::Parse(request); if (message.GetNamedNumber(L"Version") != 1) return {};
            const std::wstring theirs(message.GetNamedString(L"Digest")); Take(message);
            if (theirs == Digest()) peers[peer] = theirs;
            return Message(theirs != Digest());
        } catch (...) { return {}; }
    }
    void Accept(const std::wstring& peer, const std::wstring& reply)
    {
        try { std::lock_guard lock(mutex); if (!Load()) return;
            const auto message = JsonObject::Parse(reply); if (message.GetNamedNumber(L"Version") != 1) return;
            Take(message); peers[peer] = std::wstring(message.GetNamedString(L"Digest"));
        } catch (...) { }
    }
};
// Set by the synchronization worker only. Without it the capability is not advertised and nothing is exchanged.
inline Channel* channel = nullptr;
}
