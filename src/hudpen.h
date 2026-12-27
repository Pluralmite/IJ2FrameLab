// IJ2FrameLab - drawing in the game's HUD units (1920x1080): what hudframe.cpp and recui.cpp share.
#pragma once
#include "hudframe.h"
#include "hudmodel.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace hudf {

constexpr ImU32 cWhite = IM_COL32(255, 255, 255, 255), cValue = IM_COL32(242, 246, 250, 255), cLabel = IM_COL32(159, 192, 224, 255);
constexpr ImU32 cDim = IM_COL32(143, 166, 187, 255), cCyan = IM_COL32(72, 222, 248, 255), cGood = IM_COL32(110, 236, 140, 255);
constexpr ImU32 cBad = IM_COL32(255, 112, 112, 255), cDiffers = IM_COL32(255, 160, 70, 255), cInk = IM_COL32(11, 18, 26, 255);

struct Pen {
    ImDrawList* dl;
    hudm::Fit f;
    const Fonts& fonts;
    ImVec2 P(float x, float y) const { return ImVec2(f.ox + x * f.s, f.oy + y * f.s); }
    // Sizes are given by what one sees: capitals are 0.7 em high, whatever box the font puts around its letters.
    struct Face { ImFont* f; float px, up; };   // up: from the top of the line box to the line the letters stand on
    static Face FaceOf(ImFont* c, float cap) {
        const ImFontGlyph* h = c->FindGlyph('H');
        const float k = h && h->Y1 > h->Y0 ? cap / (h->Y1 - h->Y0) : cap / (c->FontSize * 0.6f);
        return Face{c, c->FontSize * k, h ? h->Y1 * k : c->Ascent * k};
    }
    Face FontFor(float em) const {   // the smallest baked size that does not have to be blown up
        const float cap = 0.7f * em * f.s;
        Face best{nullptr, 0, 0};
        for (ImFont* c : fonts.f) { if (!c) continue; best = FaceOf(c, cap); if (c->FontSize >= best.px * 0.86f) break; }
        return best.f ? best : FaceOf(ImGui::GetFont(), cap);
    }
    float Width(const char* t, float em, float sp = 0) const {
        const Face c = FontFor(em);
        int n = 0;
        for (const char* q = t; *q; ++q) ++n;
        return c.f->CalcTextSizeA(c.px, FLT_MAX, 0.f, t).x / f.s + (n > 1 ? sp * (n - 1) : 0);
    }
    enum class Edge { None, Shadow, Outline };   // Outline: a white border all around, for black numbers on the colours of the frame bar
    // align: 0 left, 0.5 centre, 1 right of x; y: the line the letters stand on; sp: extra letter spacing
    void Text(float x, float y, const char* t, float em, ImU32 col, float align = 0, float sp = 0, bool shadow = true) const { Text(x, y, t, em, col, align, sp, shadow ? Edge::Shadow : Edge::None); }
    void Outlined(float x, float y, const char* t, float em, ImU32 col, float align = 0, float sp = 0) const { Text(x, y, t, em, col, align, sp, Edge::Outline); }
    void Text(float x, float y, const char* t, float em, ImU32 col, float align, float sp, Edge edge) const {
        if (!t || !*t) return;
        const Face face = FontFor(em);
        ImFont* const ft = face.f;
        const float px = face.px, up = face.up;
        ImVec2 p = P(x - Width(t, em, sp) * align, y);
        p.y -= up;
        p.x = std::floor(p.x + 0.5f); p.y = std::floor(p.y + 0.5f);
        auto run = [&](float dx, float dy, ImU32 c) {
            if (sp <= 0) { dl->AddText(ft, px, ImVec2(p.x + dx, p.y + dy), c, t); return; }
            float cx = p.x + dx;
            for (const char* q = t; *q; ++q) { char ch[2] = {*q, 0}; dl->AddText(ft, px, ImVec2(cx, p.y + dy), c, ch); cx += ft->CalcTextSizeA(px, FLT_MAX, 0.f, ch).x + sp * f.s; }
        };
        if (edge == Edge::Outline) {
            // the digits are drawn a little heavier, or the border would win and they would look white
            const float fat = 0.38f * f.s, d = std::max(1.f, 0.95f * f.s), k = d * 0.7071f;
            const ImU32 white = IM_COL32(255, 255, 255, 255);
            for (float e : {-fat, fat}) { run(e, -d, white); run(e, d, white); run(e < 0 ? e - d : e + d, 0, white); run(e < 0 ? e - k : e + k, -k, white); run(e < 0 ? e - k : e + k, k, white); }
            run(-fat, 0, col); run(fat, 0, col);
        } else if (edge == Edge::Shadow) {
            const float d = std::max(1.f, f.s * std::min(1.6f, em * 0.06f));
            const ImU32 dark = IM_COL32(0, 0, 0, 165);
            run(d, d, dark); run(-d * 0.6f, d, dark); run(0, d * 1.7f, IM_COL32(0, 0, 0, 120));
        }
        run(0, 0, col);
    }
};

}   // namespace hudf
