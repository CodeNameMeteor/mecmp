#pragma once

#include <cstdint>
#include <cstddef>
#include <deque>
#include <vector>

namespace mecmp::net {

constexpr uint32_t kConnectionTimeoutMs = 10000;
constexpr uint32_t kProbeEveryMs = 2000;
constexpr uint32_t kProbeSpacingMs = 250;
constexpr uint32_t kProbeFreshMs = 6000;

template <class Address> class DepartureQueue {
    struct Pending {
        Address to;
        std::vector<char> bytes;
        uint32_t started, due;
        unsigned left;
    };
    std::deque<Pending> pending_;
public:
    static constexpr size_t kLimit = 512;
    void add(const Address& to, const char* bytes, size_t size, uint32_t now) {
        if (pending_.size() == kLimit) pending_.pop_front();
        pending_.push_back({to, {bytes, bytes + size}, now, now + 100, 2});
    }
    template <class Send> void pump(uint32_t now, Send send) {
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (now - it->started >= 1000) { it = pending_.erase(it); continue; }
            if (static_cast<int32_t>(now - it->due) < 0) { ++it; continue; }
            send(it->to, it->bytes.data(), it->bytes.size());
            if (!--it->left) it = pending_.erase(it);
            else { it->due = now + 100; ++it; }
        }
    }
    void clear() { pending_.clear(); }
    size_t size() const { return pending_.size(); }
};

// Keeps a departed player's session id reserved. One IP keeps at most `perIp` reservations (its oldest goes), so a
// client that joins and leaves over and over from new ports cannot grow the list that every join scans.
template <class Reserved, class SameIp>
void reserve(std::vector<Reserved>& list, const Reserved& r, size_t perIp, SameIp sameIp) {
    size_t n = 0;
    for (const auto& x : list) n += sameIp(x, r);
    if (n >= perIp)
        for (auto it = list.begin(); it != list.end(); ++it)
            if (sameIp(*it, r)) { list.erase(it); break; }
    list.push_back(r);
}

// Header::seq of STATE packets: each sender numbers its STATE packets on their own (other packet types
// have their own counter), so a gap is a lost STATE and an older number is a stale or repeated one.
// Hosts and relays forward a STATE with the sender's number. Wraps after 2^32 packets: a step forward
// of less than half the range is newer.
struct StateSequence {
    bool have = false;
    uint32_t last = 0;

    bool accepts(uint32_t seq) const {
        const uint32_t step = seq - last;
        return !have || (step != 0 && step < 0x80000000u);
    }
    // Takes `seq` as the newest; returns how many STATE packets before it never arrived.
    uint32_t commit(uint32_t seq) {
        const uint32_t missed = have ? seq - last - 1 : 0;
        have = true;
        last = seq;
        return missed;
    }
};

struct Heartbeat {
    bool heard = false;
    uint32_t at = 0;

    void receive(uint32_t now) { heard = true; at = now; }
    bool connected(uint32_t now) const { return heard && now - at < kConnectionTimeoutMs; }
};

struct RoundTrip {
    bool pending = false, sampled = false;
    uint32_t id = 0, sentAt = 0, sampledAt = 0, ms = 0;

    bool due(uint32_t now) const {
        if (pending) return now - sentAt >= kProbeFreshMs;
        return !sampled || now - sentAt >= kProbeEveryMs;
    }
    void request(uint32_t token, uint32_t now) { pending = true; id = token; sentAt = now; }
    bool reply(uint32_t token, uint32_t now) {
        if (!pending || token != id || now - sentAt > kProbeFreshMs) return false;
        ms = now - sentAt;
        sampledAt = now;
        sampled = true;
        pending = false;
        return true;
    }
    int value(uint32_t now, uint32_t maxAge = kProbeFreshMs) const {
        return sampled && now - sampledAt < maxAge ? static_cast<int>(ms) : -1;
    }
};

} // namespace mecmp::net
