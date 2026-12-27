#include "hudframe.h"
#include "hudpen.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>

// Everything here is placed in the game's HUD units (1920x1080); Pen turns them into pixels.
namespace hudf {

static const float kH = 17.f;      // height of the frame bar

ImU32 KindColor(fc::Kind kd) {
    switch (kd) {
    case fc::Kind::Idle: return IM_COL32(38, 50, 64, 255);
    case fc::Kind::Startup: return IM_COL32(72, 206, 140, 255);
    case fc::Kind::Active: return IM_COL32(238, 70, 84, 255);
    case fc::Kind::Recovery: return IM_COL32(64, 150, 240, 255);
    case fc::Kind::HitStun: return IM_COL32(244, 200, 72, 255);
    case fc::Kind::BlockStun: return IM_COL32(232, 140, 52, 255);
    case fc::Kind::Down: return IM_COL32(150, 112, 226, 255);
    case fc::Kind::GetUp: return IM_COL32(86, 196, 200, 255);
    case fc::Kind::Busy: return IM_COL32(112, 126, 144, 255);
    case fc::Kind::Cine: return IM_COL32(168, 74, 132, 255);
    default: return IM_COL32(24, 32, 42, 200);
    }
}

// one bar: the frames of one fighter under their health bar
struct Bar {
    const Pen& pen;
    int p;
    float x0, x1, step, gap;
    Bar(const Pen& pn, int player, const hudm::Timeline& t) : pen(pn), p(player), x0(hudm::kBarX[player][0]), x1(hudm::kBarX[player][1]) { step = (x1 - x0) / t.cells; gap = t.dense ? 0.6f : 1.f; }
    float X(int cell) const { return x0 + cell * step; }
    float Y(float x) const { return hudm::BarY(p, x); }
    void Strip(float xa, float xb, float ya, float yb, ImU32 col) const {   // between two heights below the top edge
        pen.dl->AddQuadFilled(pen.P(xa, Y(xa) + ya), pen.P(xb, Y(xb) + ya), pen.P(xb, Y(xb) + yb), pen.P(xa, Y(xa) + yb), col);
    }
    void Outline(float xa, float xb, ImU32 col, float w) const {
        pen.dl->AddQuad(pen.P(xa, Y(xa)), pen.P(xb, Y(xb)), pen.P(xb, Y(xb) + kH), pen.P(xa, Y(xa) + kH), col, w * pen.f.s);
    }
};

// A text that runs along the bar: every letter stands the same distance below it (`below`: from its top edge to the line the letters stand on).
static void TextAlong(const Bar& b, float x, float below, const char* t, float em, ImU32 col) {
    const Pen& pen = b.pen;
    const int from = pen.dl->VtxBuffer.Size;
    pen.Text(x, b.Y(x) + below, t, em, col);
    for (int i = from; i < pen.dl->VtxBuffer.Size; ++i) {
        ImVec2& v = pen.dl->VtxBuffer[i].pos;
        v.y += (b.Y((v.x - pen.f.ox) / pen.f.s) - b.Y(x)) * pen.f.s;
    }
}

// Soft shade behind the texts, without a visible box: it follows the bar, fades out at the outer end and at the bottom,
// and the two fighters' halves meet in the middle at the same low height.
static void Shade(const Bar& b, float height) {
    ImDrawList* dl = b.pen.dl;
    const int kX = 7, kY = 6;
    const float in = 960.f, out = b.p == 0 ? b.x0 : b.x1, d = b.p == 0 ? 1.f : -1.f;   // from the outer end to the middle
    const float xs[kX] = {out - d * 60, out - d * 14, out + d * 60, out + d * 380, in - d * 130, in - d * 66, in};
    const float ha[kX] = {0, .34f, .66f, .7f, .7f, .66f, .6f};
    const float hs[kX] = {height * 0.9f, height, height, height, height, height * 0.6f + 20, 44};
    const float ys[kY] = {4, 14, -46, -20, 6, 40}, va[kY] = {.5f, 1, 1, .84f, .42f, 0};   // the last four are measured from the bottom
    dl->PrimReserve((kX - 1) * (kY - 1) * 6, kX * kY);
    const int v0 = (int)dl->_VtxCurrentIdx;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    for (int r = 0; r < kY; ++r)
        for (int c = 0; c < kX; ++c) {
            const float y = r < 2 ? ys[r] : std::max(hs[c] + ys[r], ys[1] + (r - 1) * 2.f);
            dl->PrimWriteVtx(b.pen.P(xs[c], b.Y(xs[c]) + y), uv, IM_COL32(5, 8, 13, (int)(255 * ha[c] * va[r])));
        }
    for (int r = 0; r < kY - 1; ++r)
        for (int c = 0; c < kX - 1; ++c) {
            const int a = v0 + r * kX + c;
            for (int i : {a, a + 1, a + kX + 1, a, a + kX + 1, a + kX}) dl->PrimWriteIdx((ImDrawIdx)i);
        }
}

// ... and a soft dark glow behind the number between the health bars: the stage can be bright there
static void Glow(const Pen& pen, float cx, float cy, float rx, float ry, int alpha) {
    ImDrawList* dl = pen.dl;
    const int kN = 32, kR = 4;
    static const float r[kR] = {.35f, .6f, .82f, 1.f}, a[kR] = {1.f, .72f, .28f, 0.f};
    dl->PrimReserve(kN * 3 + (kR - 1) * kN * 6, 1 + kR * kN);
    const int v0 = (int)dl->_VtxCurrentIdx;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimWriteVtx(pen.P(cx, cy), uv, IM_COL32(5, 8, 13, alpha));
    for (int j = 0; j < kR; ++j)
        for (int i = 0; i < kN; ++i) {
            const float t = 6.2831853f * i / kN;
            dl->PrimWriteVtx(pen.P(cx + std::cos(t) * rx * r[j], cy + std::sin(t) * ry * r[j]), uv, IM_COL32(5, 8, 13, (int)(alpha * a[j])));
        }
    for (int i = 0; i < kN; ++i) {
        const int n = (i + 1) % kN;
        for (int q : {0, 1 + i, 1 + n}) dl->PrimWriteIdx((ImDrawIdx)(v0 + q));
        for (int j = 0; j + 1 < kR; ++j) {
            const int o = 1 + j * kN;
            for (int q : {o + i, o + kN + i, o + kN + n, o + i, o + kN + n, o + n}) dl->PrimWriteIdx((ImDrawIdx)(v0 + q));
        }
    }
}

static ImU32 ToneColor(hudm::Tone t) {
    switch (t) {
    case hudm::Tone::Live: return cCyan;
    case hudm::Tone::Good: return cGood;
    case hudm::Tone::Bad: return cBad;
    case hudm::Tone::Dim: return cDim;
    default: return cValue;
    }
}

static ImU32 AdvColor(const hudm::Centre& c) { return c.live ? cCyan : c.value > 0 ? cGood : c.value < 0 ? cBad : cValue; }

static void Side(const Pen& pen, const GameState& g, int p, const Names& names, const hudm::Timeline& t, const hudm::Lead& lead, const hudm::Centre& ctr) {
    const PlayerMeter& m = g.meter[p];
    const Bar b(pen, p, t);
    ImDrawList* dl = pen.dl;
    const float s = pen.f.s;
    const std::vector<fc::Cell> row(m.cells.begin(), m.cells.begin() + t.shown);
    const bool table = hudm::Attacked(m, t.shown);
    const bool gaps = table && !m.gaps.empty();
    Shade(b, table ? (gaps ? 138.f : 114.f) : 40.f);

    // ---- the bar
    for (int i = 0; i < t.cells; ++i) {
        const bool free = i >= t.shown || row[i].kind == fc::Kind::Idle || row[i].kind == fc::Kind::None;
        b.Strip(b.X(i), b.X(i + 1) - b.gap, 0, kH, free ? IM_COL32(120, 140, 160, i < t.shown ? 62 : 40) : KindColor(row[i].kind));
    }
    for (int i = 10; i < t.cells; i += 10) b.Strip(b.X(i) - b.gap, b.X(i), 0, kH, IM_COL32(150, 180, 206, 90));   // every ten frames
    for (const fc::Run& r : fc::Runs(row.data(), t.shown)) {
        const float xa = b.X(r.first), xb = b.X(r.first + r.count) - b.gap, xm = (xa + xb) * 0.5f;
        if (r.gap) { b.Strip(xa, xb, 0, kH, IM_COL32(10, 20, 30, 170)); b.Outline(xa, xb, cCyan, 1.8f); }
        const bool counted = r.gap || (r.kind != fc::Kind::Idle && r.kind != fc::Kind::None);
        if (!counted || (r.first == 0 && g.cellsCut)) continue;   // cut: its beginning has been dropped, the length is not known
        char n[12];
        snprintf(n, sizeof(n), "%d", r.count);
        if (pen.Width(n, 14) > xb - xa + 1.f) continue;           // too narrow for its number
        pen.Outlined(xm, b.Y(xm) + kH - 3.6f, n, 14, IM_COL32(0, 0, 0, 255), 0.5f);
    }

    // ---- move starts and names, the frame that connected
    std::vector<std::pair<int, const MeterSeg*>> starts;
    if (t.shown > 0)
        for (const MeterSeg& sg : m.segs) {
            const uint32_t d = sg.frame - row[0].frame;
            if (d < (uint32_t)t.shown && row[d].frame == sg.frame) starts.push_back({(int)d, &sg});
        }
    for (int i = 0; i < t.shown; ++i) {
        if (!(row[i].flags & fc::kMoveStart)) continue;
        const float x = b.X(i) - b.gap * 0.5f;
        dl->AddLine(pen.P(x, b.Y(x) - 1), pen.P(x, b.Y(x) + kH + 14), (row[i].flags & fc::kChained) ? cCyan : cWhite, 1.8f * s);
    }
    for (size_t j = 0; j < starts.size(); ++j) {
        if (starts[j].second->name.empty()) continue;
        const float xa = b.X(starts[j].first) + 5, xe = j + 1 < starts.size() ? b.X(starts[j + 1].first) - 3 : b.x1;
        if (xe <= xa) continue;
        const ImVec2 c0 = pen.P(xa - 2, 0), c1 = pen.P(xe, 400);
        dl->PushClipRect(c0, c1, true);
        TextAlong(b, xa, kH + 14, hudm::ScreenName(starts[j].second->name).c_str(), 14, cValue);
        dl->PopClipRect();
    }
    for (int i = 0; i < t.shown; ++i) {
        if (!(row[i].flags & fc::kContact)) continue;
        const float x = b.X(i) + (b.step - b.gap) * 0.5f;
        dl->AddCircleFilled(pen.P(x, b.Y(x) + kH + 1), 4.f * s, IM_COL32(10, 14, 20, 255), 16);   // between the count in the bar and the names
        dl->AddCircleFilled(pen.P(x, b.Y(x) + kH + 1), 2.8f * s, cWhite, 16);
    }

    // ---- the frames the other fighter is already free
    if (lead.row == p) {
        const float xa = b.X(lead.first), xb = b.X(lead.first + lead.count) - b.gap;
        const ImU32 col = AdvColor(ctr);
        b.Strip(xa, xb, kH + 3, kH + 6, col);
        char n[12];
        snprintf(n, sizeof(n), "%+d", ctr.value);   // the same number as between the health bars
        const bool right = xb + 40 <= b.x1;
        pen.Text(right ? xb + 7 : xa - 7, b.Y(right ? xb : xa) + kH + 11, n, 16, col, right ? 0.f : 1.f);
    }
    if (!table) return;

    // ---- numbers: they step down with the bar
    const hudm::Numbers n = hudm::NumbersFor(m);
    const float yn = b.Y(b.x0 + 40), cx0 = b.x0 + 150, cw = (b.x1 - cx0) / hudm::kCols;
    const std::string name = names.move.empty() ? std::string("-") : hudm::ScreenName(names.move);
    float em = 25;
    const float nw = pen.Width(name.c_str(), em);
    if (nw > 142) em = std::max(13.f, em * 142 / nw);
    dl->PushClipRect(pen.P(b.x0 - 4, 0), pen.P(cx0 - 2, 400), true);
    pen.Text(b.x0, yn + 83, name.c_str(), em, cValue);
    dl->PopClipRect();
    const ImU32 lc = n.differs ? cDiffers : cLabel;
    pen.Text(b.x0, yn + 104, "LIST", 14, n.differs ? cDiffers : cDim, 0, 1);
    pen.Text(b.x0 + 40, yn + 104, n.list && !names.type.empty() ? names.type.c_str() : "-", 15, lc);
    static const char* const head[hudm::kCols] = {"START-UP", "ACTIVE", "RECOVERY", "TOTAL", "ON HIT", "ON BLOCK", "CANCEL"};
    const ImU32 hc[hudm::kCols] = {KindColor(fc::Kind::Startup), KindColor(fc::Kind::Active), KindColor(fc::Kind::Recovery), cLabel,
                                   KindColor(fc::Kind::HitStun), KindColor(fc::Kind::BlockStun), cLabel};
    for (int c = 0; c < hudm::kCols; ++c) {
        const float x = cx0 + cw * (c + 0.5f), y = b.Y(x);
        pen.Text(x, y + 57, head[c], 13, hc[c], 0.5f, 0.8f);
        const float w = pen.Width(n.v[c].c_str(), 27);
        pen.Text(x, y + 83, n.v[c].c_str(), w > cw - 4 ? 27 * (cw - 4) / w : 27, ToneColor(n.tone[c]), 0.5f);
        pen.Text(x, y + 104, n.list ? n.l[c].c_str() : "-", 16, lc, 0.5f);
    }
    if (gaps) {   // only how big each gap is
        const float y = yn + 128;
        char h[32];
        snprintf(h, sizeof(h), "GAP%s ON %s", m.gaps.size() > 1 ? "S" : "", m.gapsBlocked ? "BLOCK" : "HIT");
        pen.Text(b.x0, y, h, 14, cLabel, 0, 1);
        float x = b.x0 + pen.Width(h, 14, 1) + 12;
        for (int gp : m.gaps) {
            char v[12];
            snprintf(v, sizeof(v), "%dF", gp);
            const float w = pen.Width(v, 15) + 16;
            if (x + w > b.x1) break;
            dl->AddRect(pen.P(x, y - 16), pen.P(x + w, y + 5), cCyan, 0.f, 0, 1.5f * s);
            pen.Text(x + w * 0.5f, y, v, 15, cCyan, 0.5f);
            x += w + 8;
        }
    }
}

// ---- legend
static const fc::Kind kKinds[] = {fc::Kind::Startup, fc::Kind::Active, fc::Kind::Recovery, fc::Kind::HitStun, fc::Kind::BlockStun,
                                  fc::Kind::Down, fc::Kind::GetUp, fc::Kind::Busy, fc::Kind::Cine};
static const char* const kMarks[] = {"MOVE STARTS", "FOLLOW-UP / CANCEL", "CONNECTED", "GAP", "FREE FIRST"};
static void Mark(const Pen& pen, int i, float x, float y) {   // x, y: left end of the text line
    ImDrawList* dl = pen.dl;
    const float s = pen.f.s;
    if (i < 2) dl->AddLine(pen.P(x + 5, y - 13), pen.P(x + 5, y + 2), i ? cCyan : cWhite, 1.8f * s);
    else if (i == 2) dl->AddCircleFilled(pen.P(x + 5.5f, y - 5), 3.4f * s, cWhite, 16);
    else if (i == 3) dl->AddRect(pen.P(x, y - 11), pen.P(x + 11, y), cCyan, 0.f, 0, 1.6f * s);
    else dl->AddRectFilled(pen.P(x, y - 7), pen.P(x + 11, y - 4), cGood);
}
static void LegendLine(const Pen& pen, float y) {
    const float em = 14, sp = 0.8f, sw = 17, space = 20;
    float w = -space;
    for (fc::Kind k : kKinds) w += sw + pen.Width(fc::Label(k), em, sp) + space;
    for (const char* m : kMarks) w += sw + pen.Width(m, em, sp) + space;
    float x = 960 - w * 0.5f;
    const ImU32 in = IM_COL32(6, 12, 20, 190), out = IM_COL32(6, 12, 20, 0);
    const ImVec2 a = pen.P(x - 90, y - 24), b = pen.P(x, y + 12), c = pen.P(x + w, y - 24), d = pen.P(x + w + 90, y + 12);
    pen.dl->AddRectFilledMultiColor(a, b, out, in, in, out);
    pen.dl->AddRectFilled(ImVec2(b.x, a.y), ImVec2(c.x, b.y), in);
    pen.dl->AddRectFilledMultiColor(c, d, in, out, out, in);
    for (fc::Kind k : kKinds) {
        pen.dl->AddRectFilled(pen.P(x, y - 11), pen.P(x + 11, y), KindColor(k));
        pen.Text(x + sw, y, fc::Label(k), em, cLabel, 0, sp);
        x += sw + pen.Width(fc::Label(k), em, sp) + space;
    }
    for (int i = 0; i < 5; ++i) { Mark(pen, i, x, y); pen.Text(x + sw, y, kMarks[i], em, cLabel, 0, sp); x += sw + pen.Width(kMarks[i], em, sp) + space; }
}
void DrawLegendList(ImDrawList* dl, float sw, float sh, const Fonts& fonts) {
    const Pen pen{dl, hudm::FitScreen(sw, sh), fonts};
    float y = 330;
    const float x = 1556;
    pen.Text(x, y, "FRAME BARS", 20, IM_COL32(206, 214, 222, 255), 0, 1);
    pen.Text(x, y + 26, "1 CELL = 1 FRAME, HALF WIDTH OVER 120", 13, cDim, 0, 0.6f);
    y += 62;
    for (fc::Kind k : kKinds) { dl->AddRectFilled(pen.P(x, y - 12), pen.P(x + 13, y + 1), KindColor(k)); pen.Text(x + 26, y, fc::Label(k), 16, cLabel, 0, 0.8f); y += 28; }
    y += 10;
    for (int i = 0; i < 5; ++i) { Mark(pen, i, x + 1, y); pen.Text(x + 26, y, kMarks[i], 16, cLabel, 0, 0.8f); y += 28; }
}

void Draw(ImDrawList* dl, float sw, float sh, const GameState& g, const Names names[2], const Fonts& fonts, bool frozen, bool clock) {
    const Pen pen{dl, hudm::FitScreen(sw, sh), fonts};
    const float dy = clock ? 74.f : 0.f;
    const hudm::Timeline t = hudm::TimelineFor(g.meter[0], g.meter[1]);
    const hudm::Lead lead = hudm::LeadFor(g, t.shown);
    const hudm::Centre c = hudm::CentreFor(g, t.shown);
    for (int p = 0; p < 2; ++p) Side(pen, g, p, names[p], t, lead, c);

    // ---- between the health bars: the advantage, where the round timer is in a match
    if (c.show) {
        char v[16];
        snprintf(v, sizeof(v), "%+d", c.value);
        const ImU32 col = AdvColor(c);
        float em = 36, w = pen.Width(v, em);
        if (w > 66) { em *= 66 / w; w = 66; }
        Glow(pen, 960, 48 + dy, 76, 48, 190);
        pen.Text(960, 53 + dy, v, em, col, 0.5f);
        const ImU32 soft = IM_COL32(223, 232, 240, 255);
        if (c.kd) pen.Text(960, 76 + dy, "KNOCKDOWN", 13, soft, 0.5f);
        else pen.Text(960, 76 + dy, c.blocked ? "ON BLOCK" : "ON HIT", 14.5f, soft, 0.5f, 0.6f);
        if (c.first >= 0) {   // points to the fighter who acts first
            const float d = c.first == 0 ? -1.f : 1.f, x = 960 + d * (w * 0.5f + 7);
            ImVec2 a = pen.P(x, 33 + dy), b = pen.P(x, 47 + dy), e = pen.P(x + d * 9.5f, 40 + dy);
            if (d > 0) dl->AddTriangleFilled(a, e, b, col); else dl->AddTriangleFilled(a, b, e, col);
        }
    }
    if (frozen) pen.Text(960, 132 + dy, "FROZEN", 16, cCyan, 0.5f, 2);
    else if (g.cellsHeld && t.shown > 0) pen.Text(960, 128 + dy * 0.93f, "HOLDING", 11, cDim, 0.5f, 1.5f);
    if (frozen) LegendLine(pen, 262);

    // ---- raw values under the super meters
    for (int p = 0; p < 2; ++p) {
        const PlayerSample& s = g.p[p];
        const PlayerMeter& m = g.meter[p];
        char r[96], mv[16], ck[16];
        if (s.moveId == -1) snprintf(mv, sizeof(mv), "-"); else snprintf(mv, sizeof(mv), "%X", (unsigned)s.moveId);
        if (m.prevClock >= 0.f) snprintf(ck, sizeof(ck), "%.1f", m.prevClock); else snprintf(ck, sizeof(ck), "-");
        snprintf(r, sizeof(r), "STATE %04X   CLOCK %s   MOVE ID %s", (unsigned)s.state, ck, mv);
        pen.Text(p == 0 ? 14.f : 1906.f, 1074, r, 12, cDim, (float)p, 0.8f);
    }
}

}   // namespace hudf
