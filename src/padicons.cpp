// IJ2FrameLab - see padicons.h
#include "padicons.h"
#include <cfloat>
#include <cmath>

namespace padicons {
using glyph::Button;
using glyph::Family;

static bool Face(Family fam, Button b) { return fam != Family::Keyboard && b <= Button::Y; }
static float Em(ImFont* f, float cap) {   // font size at which capitals are this high
    const ImFontGlyph* g = f->FindGlyph('H');
    return g && g->Y1 > g->Y0 ? f->FontSize * cap / (g->Y1 - g->Y0) : cap / 0.6f;
}
static void Centred(ImDrawList* dl, ImFont* f, float cap, ImVec2 c, ImU32 col, const char* t) {
    const float px = Em(f, cap), k = px / f->FontSize;
    const ImFontGlyph* g = f->FindGlyph('H');
    const float top = g ? g->Y0 * k : 0, w = f->CalcTextSizeA(px, FLT_MAX, 0, t).x;
    dl->AddText(f, px, ImVec2(std::floor(c.x - w * 0.5f + 0.5f), std::floor(c.y - top - cap * 0.5f + 0.5f)), col, t);
}

float Width(ImFont* f, float h, Family fam, Button b, const std::string& label) {
    if (Face(fam, b)) return h;
    const std::string t = fam == Family::Keyboard ? label : glyph::PadLabel(fam, b);
    const float w = f->CalcTextSizeA(Em(f, h * 0.44f), FLT_MAX, 0, t.c_str()).x + h * 0.56f;
    return w > h ? w : h;
}
void Draw(ImDrawList* dl, ImFont* f, ImVec2 p, float h, Family fam, Button b, const std::string& label) {
    const float r = h * 0.5f, th = std::fmax(1.f, h * 0.075f);
    const ImVec2 c(p.x + r, p.y);
    if (!Face(fam, b)) {
        const std::string t = fam == Family::Keyboard ? label : glyph::PadLabel(fam, b);
        const float w = Width(f, h, fam, b, label), hh = h * 0.92f;
        dl->AddRectFilled(ImVec2(p.x, p.y - hh * 0.5f), ImVec2(p.x + w, p.y + hh * 0.5f), IM_COL32(11, 17, 24, 230), h * (fam == Family::Keyboard ? 0.14f : 0.28f));
        dl->AddRect(ImVec2(p.x, p.y - hh * 0.5f), ImVec2(p.x + w, p.y + hh * 0.5f), IM_COL32(214, 222, 230, 255), h * (fam == Family::Keyboard ? 0.14f : 0.28f), 0, th);
        Centred(dl, f, h * 0.44f, ImVec2(p.x + w * 0.5f, p.y), IM_COL32(240, 244, 248, 255), t.c_str());
        return;
    }
    if (fam == Family::Xbox) {
        static const ImU32 col[] = {IM_COL32(110, 214, 200, 255), IM_COL32(226, 84, 84, 255), IM_COL32(90, 150, 240, 255), IM_COL32(232, 196, 70, 255)};
        dl->AddCircle(c, r - th * 0.5f, col[(int)b], 32, th);
        Centred(dl, f, h * 0.44f, c, col[(int)b], glyph::PadLabel(fam, b).c_str());
        return;
    }
    static const ImU32 col[] = {IM_COL32(124, 178, 232, 255), IM_COL32(236, 110, 106, 255), IM_COL32(222, 146, 196, 255), IM_COL32(92, 208, 176, 255)};   // cross, circle, square, triangle
    const ImU32 k = col[(int)b];
    const float s = r * 0.46f, t2 = th * 1.25f;
    dl->AddCircle(c, r - th * 0.5f, IM_COL32(150, 160, 170, 255), 32, th);
    if (b == Button::A) { dl->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), k, t2); dl->AddLine(ImVec2(c.x + s, c.y - s), ImVec2(c.x - s, c.y + s), k, t2); }
    else if (b == Button::B) dl->AddCircle(c, s * 1.12f, k, 24, t2);
    else if (b == Button::X) dl->AddRect(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), k, 0, 0, t2);
    else dl->AddTriangle(ImVec2(c.x, c.y - s * 1.2f), ImVec2(c.x + s * 1.15f, c.y + s * 0.8f), ImVec2(c.x - s * 1.15f, c.y + s * 0.8f), k, t2);
}

}
