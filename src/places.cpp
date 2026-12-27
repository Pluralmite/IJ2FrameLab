// IJ2FrameLab - see places.h
#include "places.h"

namespace places {

bool Book::Unlink(uint32_t i) {
    uint32_t before = kEnd, n = *head_;
    for (uint32_t k = 0; k < kPlaces && n < kPlaces; ++k) {
        const uint32_t next = t_[n] == kEnd ? kEnd : t_[n] & ~kFree;
        if (n == i) {
            if (before == kEnd) *head_ = next; else t_[before] = next < kPlaces ? next | kFree : kEnd;
            --*count_;
            return true;
        }
        before = n; n = next;
    }
    return false;
}
bool Book::GiveUp(uint32_t i) {
    if ((t_[i] & (kFree | kGone)) != kGone) return false;
    for (auto it = waiting_.begin(); it != waiting_.end(); ++it) {
        uint8_t* const o = it->first;
        if (Of(o) != i) continue;
        waiting_.erase(it);
        lent_[o] = {i, t_[i], true};
        ++owners_[i]; Of(o) = none_;
        return true;
    }
    return false;
}
void Book::Retired(uint8_t* o) {
    if (!t_ || Of(o) >= kPlaces || Of(o) == none_) return;
    waiting_[o] = saves_;
    queue_.push_back({o, saves_});
}
void Book::Revived(uint8_t* o) {
    if (!t_) return;
    waiting_.erase(o);
    const auto it = lent_.find(o);
    if (it == lent_.end()) return;
    const Place p = it->second;
    lent_.erase(it);
    --owners_[p.at];
    if (at_[p.at] >= 0) FromSpare(p.at);
    else if (t_[p.at] & kFree ? !Unlink(p.at) : !GiveUp(p.at)) {
        clashes_ += !p.aside;
        Next(true);                          // one that is lent, if there is one
        if (*head_ >= kPlaces) return;         // none left: it stays without one, as the game does it
        const uint32_t i = Pop();
        t_[i] = NextSerial() | kGone; Of(o) = i;
        return;
    }
    t_[p.at] = p.serial; Of(o) = p.at;
}
void Book::Final(uint8_t* o) {
    if (!t_) return;
    waiting_.erase(o);
    const auto it = lent_.find(o);
    if (it == lent_.end()) return;
    const uint32_t i = it->second.at;
    lent_.erase(it);
    if (!--owners_[i] && at_[i] >= 0) { FromSpare(i); Push(i); }
}
void Book::Making(uint8_t* o, bool known) {
    if (!t_) return;
    if (waiting_.count(o) || lent_.count(o)) { ++stale_; Final(o); }
    if (!lent_.empty() || !spare_.empty()) Next(known);
}
void Book::Next(bool known) {
    while (*head_ < kPlaces && owners_[*head_]) { const uint32_t i = Pop(); ToSpare(i); }   // given back by one that had borrowed it
    if ((known || *head_ >= kPlaces) && !spare_.empty()) { const uint32_t i = spare_.back(); FromSpare(i); Push(i); }   // the last ones are for all
}
void Book::Saved(bool lend) {
    if (!t_) return;
    ++saves_;
    while (!queue_.empty() && saves_ - queue_.front().second >= kAge) {
        const auto [o, when] = queue_.front();
        queue_.pop_front();
        const auto it = waiting_.find(o);
        if (it == waiting_.end() || it->second != when) continue;               // back, or gone for good
        waiting_.erase(it);
        const uint32_t i = Of(o);
        if (!lend || i >= kPlaces || (t_[i] & (kFree | kGone)) != kGone) continue;
        if (none_ == kEnd) {
            while (*head_ < kPlaces && owners_[*head_]) { const uint32_t k = Pop(); ToSpare(k); }
            if (*head_ >= kPlaces) continue;
            none_ = Pop(); t_[none_] = kEnd;
        }
        lent_[o] = {i, t_[i], false};
        ++owners_[i]; Of(o) = none_;
        ToSpare(i);
    }
}
void Book::Close() {
    Forget();
    while (!spare_.empty()) { const uint32_t i = spare_.back(); FromSpare(i); Push(i); }
    lent_.clear();
    owners_.assign(kPlaces, 0);
}

}
