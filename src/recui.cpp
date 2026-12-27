// IJ2FrameLab - see recui.h
#include "recui.h"
#include "hudpen.h"
#include <cstdio>

// Everything here is placed in the game's HUD units (1920x1080); Pen turns them into pixels.
namespace recui {
using hudf::Pen;
using rmix::kSlots;

static const ImU32 cText = IM_COL32(242, 246, 250, 255), cSoft = IM_COL32(185, 198, 210, 255), cOff = IM_COL32(104, 113, 123, 255);
constexpr float kBoxTop = 232;      // both boxes start below the last line of the frame data (GAP ON BLOCK)
static const ImU32 cGreen = IM_COL32(110, 236, 140, 255), cRed = IM_COL32(255, 90, 95, 255);

static void Fill(const Pen& n, float x, float y, float w, float h, ImU32 c, float round = 0) { n.dl->AddRectFilled(n.P(x, y), n.P(x + w, y + h), c, round * n.f.s); }
static void Frame(const Pen& n, float x, float y, float w, float h, ImU32 c, float t, float round = 0) { n.dl->AddRect(n.P(x, y), n.P(x + w, y + h), c, round * n.f.s, 0, std::max(1.f, t * n.f.s)); }
static float KeyWidth(const Pen& n, const std::string& k) { return std::max(40.f, n.Width(k.c_str(), 17) + 18); }
static float Key(const Pen& n, float x, float y, const std::string& k, float h = 30) {   // a button of the pad; y: the line the text beside it stands on
    const float w = KeyWidth(n, k);
    Fill(n, x, y - 7 - h / 2, w, h, IM_COL32(11, 17, 24, 255), 8);
    Frame(n, x, y - 7 - h / 2, w, h, IM_COL32(223, 232, 240, 255), 2, 8);
    n.Text(x + w / 2, y - 1, k.c_str(), 17, cText, 0.5f, 0, false);
    return w;
}
static void Fitted(const Pen& n, float x, float y, const std::string& t, float em, float room, ImU32 c) {   // smaller when it is too long
    const float w = n.Width(t.c_str(), em);
    n.Text(x, y, t.c_str(), w > room ? em * room / w : em, c);
}

void DrawBox(ImDrawList* dl, float sw, float sh, const drec::View& v, const hudf::Fonts& fonts) {
    using K = drec::View::Kind;
    if (v.kind == K::None) return;
    const Pen n{dl, hudm::FitScreen(sw, sh), fonts};
    const float y0 = kBoxTop;
    if (v.kind == K::Note) {
        const float w = n.Width(v.text.c_str(), 22) + 48;
        Fill(n, 960 - w / 2, y0, w, 48, IM_COL32(7, 12, 18, 219), 4); Frame(n, 960 - w / 2, y0, w, 48, IM_COL32(58, 82, 104, 255), 1, 4);
        n.Text(960, y0 + 32, v.text.c_str(), 22, cText, 0.5f);
        return;
    }
    const float x0 = 700, W = 520, l = x0 + 24, r = x0 + W - 24, l1 = y0 + 36, l2 = y0 + 79;
    Fill(n, x0, y0, W, 98, IM_COL32(7, 12, 18, 219), 4); Frame(n, x0, y0, W, 98, IM_COL32(58, 82, 104, 255), 1, 4);
    auto key = [&](const std::string& k, const char* what, float y) {   // at the right edge; returns where it begins
        const float tw = n.Width(what, 20), kw = KeyWidth(n, k), x = r - tw - 8 - kw;
        Key(n, x, y, k, 28);
        n.Text(r, y, what, 20, cText, 1);
        return x;
    };
    const std::string slot = "SLOT " + std::to_string(v.slot + 1);
    char sec[16];
    snprintf(sec, sizeof(sec), "%.1f s", v.seconds);
    if (v.kind == K::Random) {
        const float x = l + n.Width("RANDOM", 20, 1) + 22;
        n.Text(l, l1, "RANDOM", 20, cSoft, 0, 1);
        for (int i = 0; i < kSlots; ++i) {
            const float bx = x + i * 41.f;
            const bool lit = i == v.lit;
            Fill(n, bx, y0 + 15, 33, 28, lit ? IM_COL32(72, 206, 140, 255) : v.play[i] ? IM_COL32(28, 46, 62, 255) : IM_COL32(16, 22, 29, 255), 3);
            Frame(n, bx, y0 + 15, 33, 28, lit ? IM_COL32(72, 206, 140, 255) : v.play[i] ? IM_COL32(91, 124, 152, 255) : IM_COL32(42, 51, 61, 255), 1.5f, 3);
            const char num[2] = {(char)('1' + i), 0};
            if (v.filled[i]) n.Text(bx + 16.5f, y0 + 35.5f, num, 18, lit ? hudf::cInk : v.play[i] ? cText : cOff, 0.5f, 0, false);
        }
        key(v.playKey, "STOP", l1);
        n.Text(l, l2, v.lead.c_str(), 21, cSoft);
        if (!v.text.empty()) { const float tx = l + n.Width(v.lead.c_str(), 21) + 12; Fitted(n, tx, l2, v.text, 23, r - tx, cGreen); }
        return;
    }
    const ImVec2 dot = n.P(l + 8, l1 - 8);
    const float dr = 8.5f * n.f.s;
    if (v.kind == K::Saved) {
        n.Text(l, l1, (slot + " SAVED").c_str(), 25, cText);
        n.Text(r, l1, sec, 22, cSoft, 1);
        const float to = key(v.playKey, "PLAY", l2);
        Fitted(n, l, l2, v.text, 23, to - l - 16, cGreen);
        return;
    }
    const bool rec = v.kind == K::Recording;
    if (rec) dl->AddCircleFilled(dot, dr, cRed, 24); else dl->AddCircle(dot, dr, cRed, 24, std::max(1.f, 2.4f * n.f.s));
    n.Text(l + 28, l1, ((rec ? "RECORDING  " : "READY  -  ") + slot).c_str(), 25, cText);
    const float to = key(v.recKey, rec ? "STOP" : "CANCEL", l2);
    if (rec) {
        n.Text(r, l1, sec, 25, cRed, 1);
        Fill(n, l, y0 + 48, r - l, 5, IM_COL32(27, 38, 50, 255));
        Fill(n, l, y0 + 48, (r - l) * std::min(1.f, v.seconds * 60 / rmix::kMaxFrames), 5, cRed);
    }
    Fitted(n, l, l2, "YOU CONTROL " + v.who + (rec ? "" : ": MOVE TO START"), 20, to - l - 16, cSoft);
}

// Rewind and fast forward: one slim line, like the takeover's.
static void DrawScrub(const Pen& n, const rp::View& v) {
    const float y0 = kBoxTop, h = 36;
    using E = rp::View::Edge;
    const bool back = v.scrub < 0 || v.scrubWaits;
    const char* const what = back ? "REWIND" : "FAST FORWARD";
    const char* const why = v.scrubWaits ? "AS SOON AS THE FIGHT GOES ON" : v.edge == E::Start ? "START OF THE FIGHT" : v.edge == E::Stage ? "THE STAGE CHANGED HERE" : v.edge == E::Memory ? "NO FURTHER BACK" : "";
    char speed[8], time[16];
    snprintf(speed, sizeof(speed), "%dx", v.speed);
    const int s = (int)v.time;
    snprintf(time, sizeof(time), "%d:%02d", s / 60, s % 60);
    const float a = n.Width(what, 17, 1), b = *why ? n.Width(why, 20) : n.Width("8x", 20) + 22 + n.Width("8:88", 20), w = 24 + 26 + 12 + a + 22 + b + 24;
    float x = 960 - w / 2;
    Fill(n, x, y0, w, h, IM_COL32(7, 12, 18, 200), 4); Frame(n, x, y0, w, h, IM_COL32(58, 82, 104, 255), 1, 4);
    x += 24;
    for (int i = 0; i < 2; ++i) {                          // two arrow heads
        const float l = x + 13 * i, m = y0 + 18, t = 12, u = 6.5f;
        if (back) n.dl->AddTriangleFilled(n.P(l + t, m - u), n.P(l, m), n.P(l + t, m + u), hudf::cCyan);
        else n.dl->AddTriangleFilled(n.P(l, m - u), n.P(l + t, m), n.P(l, m + u), hudf::cCyan);
    }
    n.Text(x += 26 + 12, y0 + 25, what, 17, hudf::cCyan, 0, 1);
    x += a + 22;
    if (*why) n.Text(x, y0 + 25, why, 20, cText);
    else { n.Text(x, y0 + 25, speed, 20, cText); n.Text(960 + w / 2 - 24, y0 + 25, time, 20, cSoft, 1); }
    if (!v.scrubWaits) Fill(n, 960 - w / 2, y0 + 33, w * std::min(1.f, std::max(0.f, v.part)), 3, hudf::cCyan);
}

void DrawTakeover(ImDrawList* dl, float sw, float sh, const rp::View& v, const hudf::Fonts& fonts) {
    using takem::State;
    if (v.scrub || v.scrubWaits) return DrawScrub(Pen{dl, hudm::FitScreen(sw, sh), fonts}, v);
    if (!v.player || (v.state != State::Count && v.state != State::Play && v.state != State::Over && !v.waiting)) return;
    const Pen n{dl, hudm::FitScreen(sw, sh), fonts};
    const float y0 = kBoxTop;
    const std::string who = "P" + std::to_string(v.player) + "  " + v.who, turn = "TRY " + std::to_string(v.tries);
    if (v.waiting || v.leaving) {
        const std::string t = (v.waiting ? who : v.leaving == 1 ? std::string("RETRY") : "GIVE CONTROL BACK") + "  -  AS SOON AS THE FIGHT GOES ON";
        const float w = n.Width(t.c_str(), 20) + 48;
        Fill(n, 960 - w / 2, y0, w, 36, IM_COL32(7, 12, 18, 200), 4); Frame(n, 960 - w / 2, y0, w, 36, IM_COL32(58, 82, 104, 255), 1, 4);
        n.Text(960, y0 + 25, t.c_str(), 20, cText, 0.5f);
        return;
    }
    if (v.state == State::Play) {   // out of the way while he plays: one slim line
        char left[8];
        snprintf(left, sizeof(left), "%.1f", v.seconds);
        const float a = n.Width("TAKEOVER", 17, 1), b = n.Width(who.c_str(), 20), c = v.tries > 1 ? n.Width(turn.c_str(), 17) + 22 : 0, d = n.Width("88.8", 20) + 22, w = 24 + a + 18 + b + c + d + 24;
        float x = 960 - w / 2;
        Fill(n, x, y0, w, 36, IM_COL32(7, 12, 18, 200), 4); Frame(n, x, y0, w, 36, IM_COL32(58, 82, 104, 255), 1, 4);
        n.Text(x += 24, y0 + 25, "TAKEOVER", 17, hudf::cCyan, 0, 1);
        n.Text(x += a + 18, y0 + 25, who.c_str(), 20, cText);
        if (c > 0) n.Text(x + b + 22, y0 + 25, turn.c_str(), 17, cSoft);
        n.Text(960 + w / 2 - 24, y0 + 25, left, 20, v.seconds < 3 ? cRed : hudf::cCyan, 1);
        Fill(n, 960 - w / 2, y0 + 33, w * std::min(1.f, v.seconds * 60 / takem::kMaxFrames), 3, v.seconds < 3 ? cRed : hudf::cCyan);
        return;
    }
    const float x0 = 700, W = 520, l = x0 + 24, r = x0 + W - 24, l1 = y0 + 36, l2 = y0 + 79;
    Fill(n, x0, y0, W, 98, IM_COL32(7, 12, 18, 219), 4); Frame(n, x0, y0, W, 98, IM_COL32(58, 82, 104, 255), 1, 4);
    auto key = [&](const std::string& k, const char* what, float x) { x += Key(n, x, l2, k, 28) + 8; n.Text(x, l2, what, 20, cText); return x + n.Width(what, 20); };
    const char* const give = "GIVE CONTROL BACK";
    const float gx = r - n.Width(give, 20) - 8 - KeyWidth(n, v.giveKey);
    if (v.state == State::Count) {
        Fitted(n, l, l1, who, 25, r - l - 110, cText);
        n.Text(r, l1, v.tries > 1 ? turn.c_str() : "GET READY", 20, hudf::cCyan, 1);
        Fill(n, l, y0 + 48, r - l, 5, IM_COL32(27, 38, 50, 255));
        Fill(n, l, y0 + 48, (r - l) * std::min(1.f, v.countLeft), 5, hudf::cCyan);
        n.Text(l, l2, "YOU TAKE OVER", 20, cSoft);
        key(v.giveKey, give, gx);
        return;
    }
    n.Text(l, l1, v.why == takem::Why::KO ? "MATCH OVER" : "TIME IS UP", 25, v.why == takem::Why::KO ? cRed : cText);
    n.Text(r, l1, turn.c_str(), 20, cSoft, 1);
    key(v.retryKey, "RETRY", l);
    key(v.giveKey, give, gx);
}

}   // namespace recui
