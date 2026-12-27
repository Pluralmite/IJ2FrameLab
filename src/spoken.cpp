#include "spoken.h"
#include <cstring>

namespace spoken {

constexpr int kMostPairs = 4096, kMostLines = 256;          // more than that is no table

// for each pair: next[2], then both lists
static bool Walk(const Table& t, bool (*each)(Pair&, void*), void* x) {
    if (!t.pairs || t.count <= 0 || t.count > kMostPairs) return false;
    for (int i = 0; i < t.count; ++i) {
        Pair& p = t.pairs[i];
        for (const List& l : p.list) if (l.count < 0 || l.count > kMostLines || (l.count && !l.order)) return false;
        if (!each(p, x)) return false;
    }
    return true;
}
std::vector<uint8_t> Talk::Read() const {
    std::vector<uint8_t> v;
    const bool ok = Walk(*g_.table, [](Pair& p, void* x) {
        auto& v = *(std::vector<uint8_t>*)x;
        const uint8_t* n = (const uint8_t*)p.next;
        v.insert(v.end(), n, n + sizeof(p.next));
        for (const List& l : p.list) {
            const uint8_t c = (uint8_t)l.count, *o = (const uint8_t*)l.order;
            v.push_back(c);
            if (l.count) v.insert(v.end(), o, o + l.count * sizeof(*l.order));
        }
        return true;
    }, &v);
    if (!ok) v.clear();
    return v;
}
Kept Talk::Keep(const Kept* before) const {
    Kept k;
    if (!Ready()) return k;
    std::vector<uint8_t> v = Read();
    if (v.empty()) return k;
    k.lines = before && before->lines && *before->lines == v ? before->lines : std::make_shared<const std::vector<uint8_t>>(std::move(v));
    memcpy(k.now, g_.picked, kPicked); memcpy(k.now + kPicked, g_.until, kUntil); memcpy(k.now + kPicked + kUntil, g_.who, kWho);
    k.swaps = swaps_.size();
    return k;
}
bool Talk::Put(const Kept& k) {
    if (!Ready() || !k.lines) return false;
    while (swaps_.size() > k.swaps) { if (g_.copy) g_.copy(swaps_.back().talk, swaps_.back().was); swaps_.pop_back(); }
    const std::vector<uint8_t> now = Read();
    if (now == *k.lines) { /* nothing was said since */ }
    else {
        if (now.size() != k.lines->size()) return false;
        struct At { const uint8_t* p; bool same; } at{k.lines->data(), true};
        Walk(*g_.table, [](Pair& p, void* x) {              // first only look: a list of another length is another table
            At& a = *(At*)x;
            a.p += sizeof(p.next);
            for (const List& l : p.list) { if (*a.p++ != (uint8_t)l.count) return a.same = false; a.p += l.count * sizeof(*l.order); }
            return true;
        }, &at);
        if (!at.same) return false;
        at.p = k.lines->data();
        Walk(*g_.table, [](Pair& p, void* x) {
            At& a = *(At*)x;
            memcpy(p.next, a.p, sizeof(p.next)); a.p += sizeof(p.next);
            for (List& l : p.list) { ++a.p; if (l.count) memcpy(l.order, a.p, l.count * sizeof(*l.order)); a.p += l.count * sizeof(*l.order); }
            return true;
        }, &at);
    }
    memcpy(g_.picked, k.now, kPicked); memcpy(g_.until, k.now + kPicked, kUntil); memcpy(g_.who, k.now + kPicked + kUntil, kWho);
    return true;
}
void Talk::Swapped(void* talk) {
    if (!g_.copy) return;
    swaps_.push_back({talk, {}});
    g_.copy(swaps_.back().was, talk);
}

}
