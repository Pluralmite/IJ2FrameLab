#include "dummyrec.h"
#include "ui.h"
#include "pausemenu.h"
#include "replay.h"
#include "revnorm.h"
#include "movelist.h"
#include "config.h"
#include "game.h"
#include "boxes.h"
#include "memory.h"
#include "log.h"
#include "imgui.h"
#include "ij2.h"
#include "trace.h"
#include "buffer.h"
#include "screenshot.h"
#include "hudmodel.h"
#include "hudframe.h"
#include "pickmodel.h"
#include "playerselect.h"
#include "quickload.h"
#include "resetkeys.h"
#include "aioptions.h"
#include "gameinput.h"
#include "padicons.h"
#include "recui.h"
#include "hittext.h"
#define IJ2FL_VERSION "1.3"
#include <windows.h>
#include <vector>
#include <string>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <cfloat>

UiState g_ui;
volatile bool g_reloadRequested = false;

static Camera g_cam;

// ------------------------------------------------------------------ tracer preset
static int g_traceN = 0;
void UiStartTrace() {
    if (trace::Active()) return;
    ij2::Snapshot sn = ij2::GetSnapshot();
    uintptr_t p1 = sn.p[0].pci, p2 = sn.p[1].pci;
    if (!p1 || !p2) { Log("trace: no PlayerCollisionInfo yet"); return; }
    uintptr_t a[4] = {p2 + 0x130, p2 + 0x124, p2 + 0x250, p1 + 0x344};
    const char* n[4] = {"P2 hurt[6] radius (Spine2)", "P2 hurt[6] X", "P2 hurt[15] radius (Head)", "P1 hurt[23] X (RightHand)"};
    trace::Start(a, n, 5, std::to_string(++g_traceN));
}

// ------------------------------------------------------------------ hotkeys
static bool KeyPressed(int vk) {
    static bool prev[256] = {};
    if (vk <= 0 || vk > 255) return false;
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    bool fired = down && !prev[vk];
    prev[vk] = down;
    return fired;
}

void UiToggleLabScreen();
void UiHotkeys() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    bool focused = pid == GetCurrentProcessId();
    // always poll so edge state stays correct
    bool menu = KeyPressed(g_cfg.menuKey), boxes = KeyPressed(g_cfg.boxesKey), meter = KeyPressed(g_cfg.meterKey),
         pause = KeyPressed(g_cfg.pauseKey), step = KeyPressed(g_cfg.stepKey), shotKey = KeyPressed(VK_F8), rec = KeyPressed(VK_F9), trc = KeyPressed(VK_F10), mtr = KeyPressed(VK_F11);
    if (!focused) return;
    if (menu && pm::RowUnavailable()) UiToggleLabScreen();   // only when the pause-menu row could not be added (other game version)
    if (shotKey) shot::Request();
    if (boxes) g_ui.showBoxes = !g_ui.showBoxes;
    if (meter) g_ui.showMeter = !g_ui.showMeter;
    if (ij2::Ready()) {
        if (pause && !g_game.locked && !rp::Taken()) ij2::SetFrozen(!ij2::Frozen());   // practice and replays only, never a match
        if (step && !g_game.locked && !rp::Taken()) ij2::StepOnce();
        const bool dev = g_cfg.testCommands && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
        const bool replay = rp::Playing();
        if (rec && !dev) replay ? rp::PressKey(1) : drec::PressRecord();
        if (trc && !dev) replay ? rp::PressKey(2) : drec::PressPlay();
        if (rec && dev && !ij2::Recording()) ij2::StartRecording(g_ui.recTicks, g_ui.recLabel);
        if (trc && dev) UiStartTrace();
        if (mtr && dev) ij2::ArmMeleeTrace();
    } else {
        if (pause) GameTogglePause();
        if (step) GameStep();
    }
}

// ------------------------------------------------------------------ colors
static ImU32 StateColor(FState s) {
    switch (s) {
    case FState::Idle: return IM_COL32(38, 50, 64, 255);
    case FState::Startup: return IM_COL32(72, 206, 140, 255);
    case FState::Active: return IM_COL32(238, 70, 84, 255);
    case FState::Recovery: return IM_COL32(64, 150, 240, 255);
    case FState::Hitstun: return IM_COL32(244, 200, 72, 255);   // hitstun / other busy
    case FState::Blockstun: return IM_COL32(232, 140, 52, 255);
    default: return IM_COL32(24, 32, 42, 200);
    }
}

// ------------------------------------------------------------------ frame data HUD (game-style)
ImFont* g_hudFont = nullptr;   // serif caps font loaded in dllmain (falls back to default)
ImFont* g_uiFont = nullptr;
ImFont* g_menuFont = nullptr;
ImFont* g_valueFont = nullptr;
ImFont* g_bigFont = nullptr;   // capitals and digits only

// Text with extra letter spacing, like the game's caps labels
static void SpacedText(ImDrawList* dl, ImFont* f, float size, ImVec2 pos, ImU32 col, const char* t, float spacing) {
    for (const char* c = t; *c; ++c) {
        char ch[2] = {*c, 0};
        dl->AddText(f, size, pos, col, ch);
        pos.x += f->CalcTextSizeA(size, FLT_MAX, 0.f, ch).x + spacing;
    }
}
static float SpacedWidth(ImFont* f, float size, const char* t, float spacing) {
    float w = 0;
    for (const char* c = t; *c; ++c) { char ch[2] = {*c, 0}; w += f->CalcTextSizeA(size, FLT_MAX, 0.f, ch).x + spacing; }
    return w > 0 ? w - spacing : 0;
}

// One 3-row table: label cell (black) | value cell (dark red)
static void DrawStatTable(ImDrawList* dl, ImVec2 o, float k, const char* const labels[3], const std::string values[3], const bool live[3]) {
    ImFont* f = g_hudFont ? g_hudFont : ImGui::GetFont();
    const float lw = 136 * k, vw = 66 * k, rh = 36.5f * k;
    const float fs = 19.f * k, vs = 20.f * k, sp = 1.6f * k;
    const ImU32 white = IM_COL32(235, 235, 235, 255), labelBg = IM_COL32(8, 8, 10, 190), valBg = IM_COL32(110, 22, 20, 215),
                valText = IM_COL32(236, 178, 160, 255), liveText = IM_COL32(255, 230, 200, 255);
    ImVec2 end(o.x + lw + vw, o.y + rh * 3);
    dl->AddRectFilled(o, ImVec2(o.x + lw, end.y), labelBg);
    dl->AddRectFilled(ImVec2(o.x + lw, o.y), end, valBg);
    for (int r = 0; r < 3; ++r) {
        float y = o.y + r * rh;
        float tw = SpacedWidth(f, fs, labels[r], sp);
        SpacedText(dl, f, fs, ImVec2(o.x + lw - 14 * k - tw, y + (rh - fs) * 0.5f), white, labels[r], sp);
        ImVec2 vsz = f->CalcTextSizeA(vs, FLT_MAX, 0.f, values[r].c_str());
        dl->AddText(f, vs, ImVec2(o.x + lw + 14 * k, y + (rh - vsz.y) * 0.5f), live[r] ? liveText : valText, values[r].c_str());
        if (r > 0) dl->AddLine(ImVec2(o.x, y), ImVec2(end.x, y), IM_COL32(235, 235, 235, 200), 1.2f * k);
    }
    dl->AddLine(ImVec2(o.x + lw, o.y), ImVec2(o.x + lw, end.y), IM_COL32(235, 235, 235, 200), 1.2f * k);
    dl->AddRect(o, end, white, 0.f, 0, 2.2f * k);
}

static std::string Num(int v) { return std::to_string(v); }
static std::string Adv(int v) { char b[16]; snprintf(b, sizeof(b), "%+d", v); return b; }

using hudm::Shown;   // the move in progress once it has hit its first active frame, else the last finished move

static void DrawPlayerPanel(ImDrawList* dl, int p, ImVec2 o, float k) {
    const PlayerMeter& m = g_game.meter[p];
    const MoveStats& ms = m.last;
    static const char* const l1[3] = {"STARTUP", "ACTIVE", "RECOVERY"};
    static const char* const l2[3] = {"HIT", "BLOCK", "CANCEL"};
    std::string v1[3], v2[3];
    bool live1[3] = {false, false, false}, live2[3] = {false, false, false};
    if (m.inMove) {   // live while the move runs
        if (m.seenActive) { v1[0] = Num(m.startupFrames - 1); v1[1] = Num(m.activeFrames); v1[2] = Num(m.recoveryFrames); live1[1] = live1[2] = true; }
        else { v1[0] = Num(m.moveFrames); v1[1] = "-"; v1[2] = "-"; live1[0] = true; }
    } else if (ms.valid) {
        v1[0] = Num(ms.startup - 1); v1[1] = ms.hitOn > 0 ? Num(ms.hitOn) + "/" + Num(ms.active) : Num(ms.active); v1[2] = Num(ms.recovery + 1);
    } else { v1[0] = v1[1] = v1[2] = "-"; }
    v2[0] = m.hitValid ? Adv(m.hitAdv) : "-";
    v2[1] = m.blockValid ? Adv(m.blockAdv) : "-";
    v2[2] = m.cancelValid ? Adv(m.cancelAdv) : (m.cancelUnknown ? "?" : "-");
    if (m.liveCell == 0 || m.liveCell == 1) { v2[m.liveCell] = Adv(m.liveAdv); live2[m.liveCell] = true; }
    DrawStatTable(dl, o, k, l1, v1, live1);
    DrawStatTable(dl, ImVec2(o.x + (136 + 66 + 22) * k, o.y), k, l2, v2, live2);
}

static std::string HitText(const PlayerMeter& m) {
    if (m.liveCell == 0) return Adv(m.liveAdv) + "...";
    if (!m.hitValid) return "-";
    std::string t = Adv(m.hitAdv);
    if (m.hitKD) t += m.kdDelay > 0 ? " (knockdown, opponent delayed +" + std::to_string(m.kdDelay) + ")" : " (knockdown)";
    return t;
}


// the gaps of the last string as outlined chips ("3F", "9F" ...), left to right from gx
static void DrawGapChips(ImDrawList* dl, ImFont* uf, float k, float gx, float y, const PlayerMeter& pm, ImU32 cLabel) {
    for (int gp : pm.gaps) {
        char t[40];
        snprintf(t, sizeof(t), "%dF", gp);
        float w = SpacedWidth(uf, 13 * k, t, 1.5f * k) + 16 * k;
        dl->AddRect(ImVec2(gx, y + 2 * k), ImVec2(gx + w, y + 22 * k), cLabel, 2.f, 0, 1.2f);
        SpacedText(dl, uf, 13 * k, ImVec2(gx + 8 * k, y + 5 * k), cLabel, t, 1.5f * k);
        gx += w + 8 * k;
    }
}

// ------------------------------------------------------------------ where the frame data panel sits
// Each panel style is an ImGui window that remembers its place. FRAME LAB > MOVE / RESIZE PANEL edits the place and size
// of the style that is showing: the panel functions report where they drew (PanelSeen) and take a new place (PanelPlace).
struct PanelLayout {
    bool edit = false;                 // the layout editor is open
    bool have = false;                 // pos / size are from this frame
    ImVec2 pos{0, 0}, size{0, 0};
    bool setPos = false, reset = false;   // one-shot: move to newPos / back to the style's default place
    ImVec2 newPos{0, 0};
    bool savedValid = false;           // what cancel puts back
    ImVec2 savedPos{0, 0};
    float savedScale = 1.f;
    int drag = 0;                      // 0 none, 1 moving, 2 resizing
    ImVec2 grab{0, 0};
    float startScale = 1.f, startW = 1.f, startX = 0.f;
    bool fresh = true;
};
static PanelLayout g_pl;
static void PanelPlace(ImVec2 def) {
    if (g_pl.reset) { ImGui::SetNextWindowPos(def, ImGuiCond_Always); g_pl.reset = false; g_pl.setPos = false; }
    else if (g_pl.setPos) { ImGui::SetNextWindowPos(g_pl.newPos, ImGuiCond_Always); g_pl.setPos = false; }
    else ImGui::SetNextWindowPos(def, ImGuiCond_FirstUseEver);
}
static void PanelSeen() { g_pl.pos = ImGui::GetWindowPos(); g_pl.size = ImGui::GetWindowSize(); g_pl.have = true; }
static bool PanelMouse() { return g_ui.menuOpen && !g_ui.gameMenu; }   // ImGui's own dragging: with the advanced window open and the options screen closed

// ------------------------------------------------------------------ game-styled frame data panel
// Mirrors the in-game MOVE DATA / FRAME DATA panels: steel-blue header bar with spaced caps title,
// dark navy body, banded rows of small caps labels over large white values.
static void DrawFrameMeterGame(float sw, float sh) {
    const float k = g_ui.hudScale;
    const int cells = 80;
    const float pad = 14 * k, cw = 9 * k, ch = 15 * k, cg = 1 * k, labelW = 30 * k;
    const float W = labelW + cells * (cw + cg) + pad * 2;
    const float headerH = 30 * k, rowLab = 22 * k, rowVal = 38 * k;
    ImFont* uf = g_uiFont ? g_uiFont : ImGui::GetFont();
    ImFont* vf = g_valueFont ? g_valueFont : uf;
    const float ls = 15 * k, vs = 28 * k, ts = 17 * k;

    const ImU32 cBody = IM_COL32(22, 30, 40, 232), cHeader = IM_COL32(62, 96, 121, 245), cBorder = IM_COL32(70, 102, 128, 255);
    const ImU32 cBandA = IM_COL32(30, 41, 54, 235), cBandB = IM_COL32(26, 36, 48, 235), cTitle = IM_COL32(226, 236, 244, 255);
    const ImU32 cLabel = IM_COL32(150, 180, 206, 255), cValue = IM_COL32(242, 246, 250, 255), cCyan = IM_COL32(72, 222, 248, 255);

    // which players' numbers are shown: P1 (default), P2, or both (testing something against yourself with two pads)
    const int view = g_ui.panelView;
    const int shown[2] = {view == 1 ? 1 : 0, 1};
    const int nShown = view == 2 ? 2 : 1;
    auto blockH = [&](int p) {
        const PlayerMeter& m = g_game.meter[p];
        const MoveStats s = Shown(m);
        return (rowLab + rowVal) * 2 + ((s.valid && s.off) ? 28 * k : 0) + (!m.gaps.empty() ? 28 * k : 0);
    };
    float H = headerH + pad + 2 * (ch + 6 * k) + pad * 0.5f + pad * 0.6f;
    for (int i = 0; i < nShown; ++i) H += blockH(shown[i]) + (i ? 16 * k : 0);

    PanelPlace(ImVec2((sw - W) * 0.5f, sh * 0.70f));
    ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar;
    if (!PanelMouse()) fl |= ImGuiWindowFlags_NoInputs;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::Begin("##framemeter_game", nullptr, fl);
    PanelSeen();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(W, H));

    // body + header
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), cBody);
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + headerH), cHeader);
    const char* title = "FRAME DATA";
    float tw = SpacedWidth(uf, ts, title, 4.5f * k);
    SpacedText(dl, uf, ts, ImVec2(o.x + (W - tw) * 0.5f, o.y + (headerH - ts) * 0.5f), cTitle, title, 4.5f * k);
    if (g_game.paused || ij2::Frozen()) SpacedText(dl, uf, ls, ImVec2(o.x + pad, o.y + (headerH - ls) * 0.5f), cCyan, "FROZEN", 2.f * k);

    // frame bars
    float y = o.y + headerH + pad;
    for (int p = 0; p < 2; ++p) {
        const PlayerMeter& m = g_game.meter[p];
        ImU32 pc = p == 0 ? IM_COL32(245, 202, 82, 255) : IM_COL32(90, 204, 246, 255);
        dl->AddText(uf, ls, ImVec2(o.x + pad, y + (ch - ls) * 0.5f), pc, p == 0 ? "P1" : "P2");
        size_t n = m.history.size(), start = n > (size_t)cells ? n - cells : 0;
        float x0 = o.x + pad + labelW;
        for (int i = 0; i < cells; ++i) {
            size_t idx = start + i;
            FState s = idx < n ? m.history[idx] : FState::None;
            ImVec2 a(x0 + i * (cw + cg), y), b(a.x + cw, a.y + ch);
            dl->AddRectFilled(a, b, StateColor(s));
            if (i % 10 == 9) dl->AddLine(ImVec2(b.x + cg * 0.5f, y - 2 * k), ImVec2(b.x + cg * 0.5f, b.y + 2 * k), IM_COL32(110, 140, 166, 120), 1.f);
        }
        y += ch + 6 * k;
    }
    y += pad * 0.5f;

    // one stat block per shown player: 2 rows x 3 columns, like the move list's FRAME DATA panel
    auto drawBlock = [&](int player, float& y) {
        const PlayerMeter& pm = g_game.meter[player];
        const MoveStats ms = Shown(pm);
        const bool haveList = ms.valid && ms.off;
        const bool haveGaps = !pm.gaps.empty();
        const float yTop = y;
        auto colOf = [](FState f) { return StateColor(f); };
        char v[6][48];
        ImU32 vc[6] = {cValue, cValue, cValue, cValue, cValue, cValue};
        const char* lab[6] = {"START-UP", "ACTIVE", "RECOVERY", "HIT ADV", "CANCEL", "TOTAL"};
        ImU32 lc[6] = {colOf(FState::Startup), colOf(FState::Active), colOf(FState::Recovery), colOf(FState::Hitstun), cLabel, cLabel};
        auto advCol = [&](int a) { return a > 0 ? IM_COL32(110, 236, 140, 255) : a < 0 ? IM_COL32(255, 112, 112, 255) : cValue; };
        if (pm.inMove && !pm.seenActive) {
            snprintf(v[0], 48, "%d", pm.moveFrames); snprintf(v[1], 48, "-"); snprintf(v[2], 48, "-"); snprintf(v[5], 48, "%d", pm.moveFrames);
            vc[0] = cCyan;
        } else if (ms.valid) {
            snprintf(v[0], 48, "%d", ms.startup - 1); if (ms.hitOn > 0) snprintf(v[1], 48, "%d/%d", ms.hitOn, ms.active); else snprintf(v[1], 48, "%d", ms.active);
            snprintf(v[2], 48, "%d", ms.recovery + 1);
            snprintf(v[5], 48, "%d", ms.total);
        } else {
            for (int i : {0, 1, 2, 5}) snprintf(v[i], 48, "-");
        }
        bool showBlock = pm.liveCell == 1 || (pm.liveCell != 0 && pm.blockValid);
        bool showHit = pm.liveCell == 0 || (pm.liveCell != 1 && pm.hitValid);
        if (showBlock && !showHit) { lab[3] = "BLOCK ADV"; lc[3] = colOf(FState::Blockstun); }
        if (pm.liveCell == 0 || pm.liveCell == 1) { snprintf(v[3], 48, "%+d", pm.liveAdv); vc[3] = cCyan; }
        else if (showHit) { snprintf(v[3], 48, "%+d", pm.hitAdv); vc[3] = advCol(pm.hitAdv); }
        else if (showBlock) { snprintf(v[3], 48, "%+d", pm.blockAdv); vc[3] = advCol(pm.blockAdv); }
        else snprintf(v[3], 48, "-");
        if (ms.valid && ms.off) snprintf(v[4], 48, ms.offCancel ? "%+d" : "N/A", ms.offCancel);
        else snprintf(v[4], 48, "-");
        const char* sub3 = nullptr;
        if (showHit && pm.liveCell != 0 && pm.hitKD) sub3 = pm.kdDelay > 0 ? "KNOCKDOWN  (DELAYED)" : "KNOCKDOWN";

        float colW = (W - pad * 2) / 3.f;
        for (int r = 0; r < 2; ++r) {
            float ry = y + r * (rowLab + rowVal);
            dl->AddRectFilled(ImVec2(o.x + pad, ry), ImVec2(o.x + W - pad, ry + rowLab), cBandA);
            dl->AddRectFilled(ImVec2(o.x + pad, ry + rowLab), ImVec2(o.x + W - pad, ry + rowLab + rowVal), cBandB);
            for (int c = 0; c < 3; ++c) {
                int i = r * 3 + c;
                float cx = o.x + pad + colW * c + colW * 0.5f;
                float lw = SpacedWidth(uf, ls, lab[i], 2.f * k);
                SpacedText(dl, uf, ls, ImVec2(cx - lw * 0.5f, ry + (rowLab - ls) * 0.5f), lc[i], lab[i], 2.f * k);
                ImVec2 vsz = vf->CalcTextSizeA(vs, FLT_MAX, 0.f, v[i]);
                dl->AddText(vf, vs, ImVec2(cx - vsz.x * 0.5f, ry + rowLab + (rowVal - vsz.y) * 0.5f), vc[i], v[i]);
                if (i == 3 && sub3) {
                    float sw2 = SpacedWidth(uf, 12 * k, sub3, 1.5f * k);
                    SpacedText(dl, uf, 12 * k, ImVec2(cx + vsz.x * 0.5f + 8 * k, ry + rowLab + (rowVal - 12 * k) * 0.5f), lc[3], sub3, 1.5f * k);
                    (void)sw2;
                }
            }
        }
        y += (rowLab + rowVal) * 2 + 6 * k;

        // move list line
        if (haveList) {
            char t[200];
            snprintf(t, sizeof(t), "%s  (%s)   %d / %d / %d   BLOCK %+d   HIT %+d", ms.name.c_str(), movelist::TypeName(ms.offType), ms.offStartup,
                     ms.offActive, ms.offRecovery, ms.offBlock, ms.offHit);
            SpacedText(dl, uf, 12 * k, ImVec2(o.x + pad, y + 6 * k), cLabel, "MOVE LIST", 2.f * k);
            dl->AddText(uf, ls, ImVec2(o.x + pad + 96 * k, y + 4 * k), cValue, t);
            if (ms.offMismatch) {
                const char* md = "MEASURED DIFFERS";
                float mw = SpacedWidth(uf, 12 * k, md, 1.5f * k);
                SpacedText(dl, uf, 12 * k, ImVec2(o.x + W - pad - mw, y + 6 * k), IM_COL32(255, 160, 70, 255), md, 1.5f * k);
            }
            y += 28 * k;
        }
        // gaps
        if (haveGaps) {
            SpacedText(dl, uf, 12 * k, ImVec2(o.x + pad, y + 6 * k), cLabel, pm.gapsBlocked ? "GAPS ON BLOCK" : "GAPS ON HIT", 2.f * k);
            DrawGapChips(dl, uf, k, o.x + pad + 130 * k, y, pm, cLabel);
            y += 28 * k;
        }
        if (view != 0) {   // say whose numbers these are
            ImU32 pc = player == 0 ? IM_COL32(245, 202, 82, 255) : IM_COL32(90, 204, 246, 255);
            SpacedText(dl, uf, ls, ImVec2(o.x + pad + 8 * k, yTop + (rowLab - ls) * 0.5f), pc, player == 0 ? "P1" : "P2", 2.f * k);
        }
    };
    for (int i = 0; i < nShown; ++i) {
        if (i) y += 10 * k;
        drawBlock(shown[i], y);
    }
    // frame + accent lines
    dl->AddRect(o, ImVec2(o.x + W, o.y + H), cBorder, 0.f, 0, 1.f);
    dl->AddLine(ImVec2(o.x, o.y + headerH), ImVec2(o.x + W, o.y + headerH), IM_COL32(110, 150, 180, 255), 1.f);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ------------------------------------------------------------------ advanced frame data panel
// PANEL STYLE = ADVANCED. Both players, one cell per frame with finer kinds than the game-styled panel (hit stun,
// block stun, knockdown, get-up and other movement each have a colour), the length of every segment under it, gaps
// outlined on the defender's row, where each move began and what it was, the frame an attack connected on, and a
// table of measured numbers next to the move list's.
using hudf::KindColor;

static void DrawFrameMeterAdvanced(float sw, float sh) {
    const float k = g_ui.hudScale;
    const hudm::Timeline tl = hudm::TimelineFor(g_game.meter[0], g_game.meter[1]);
    const bool dense = tl.dense;
    const int cells = tl.cells;
    const float pad = 14 * k, cg = 1 * k, cw = (dense ? 3 : 7) * k, ch = 18 * k, labelW = 30 * k;
    const float W = labelW + 120 * 8 * k + pad * 2;
    const float headerH = 30 * k, nameH = 16 * k, numH = 16 * k, rowGap = 4 * k;
    const float legendH = 18 * k, thH = 21 * k, valH = 29 * k, listH = 20 * k, gapsH = 26 * k, rawH = 20 * k;
    ImFont* uf = g_uiFont ? g_uiFont : ImGui::GetFont();
    ImFont* vf = g_valueFont ? g_valueFont : uf;
    const float ts = 17 * k, ns = 12.5f * k, ls = 12 * k;

    const ImU32 cBody = IM_COL32(22, 30, 40, 236), cHeader = IM_COL32(62, 96, 121, 245), cBorder = IM_COL32(70, 102, 128, 255);
    const ImU32 cBandA = IM_COL32(30, 41, 54, 235), cBandB = IM_COL32(26, 36, 48, 235), cTitle = IM_COL32(226, 236, 244, 255);
    const ImU32 cLabel = IM_COL32(150, 180, 206, 255), cValue = IM_COL32(242, 246, 250, 255), cCyan = IM_COL32(72, 222, 248, 255);
    const ImU32 cDim = IM_COL32(116, 142, 166, 255), cWhite = IM_COL32(255, 255, 255, 255);
    const ImU32 cPlayer[2] = {IM_COL32(245, 202, 82, 255), IM_COL32(90, 204, 246, 255)};

    int gapRows = 0;
    for (int p = 0; p < 2; ++p) gapRows += !g_game.meter[p].gaps.empty();
    const float H = headerH + pad + 2 * (nameH + ch + numH) + rowGap + 4 * k + legendH * 2 + 8 * k + thH + 2 * (valH + listH) + gapRows * gapsH + 4 * k + rawH + pad * 0.5f;

    // above the super meters, with room for both players' gap rows to appear without moving the panel
    float py = sh * 0.64f;
    const float pyMax = sh - (H + (2 - gapRows) * gapsH) - 10 * k;
    if (py > pyMax) py = pyMax;
    PanelPlace(ImVec2((sw - W) * 0.5f, py > 8 ? py : 8));
    ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar;
    if (!PanelMouse()) fl |= ImGuiWindowFlags_NoInputs;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::Begin("##frameadv", nullptr, fl);
    PanelSeen();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(W, H));

    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), cBody);
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + headerH), cHeader);
    const char* title = "ADVANCED FRAME DATA";
    float tw = SpacedWidth(uf, ts, title, 4.5f * k);
    SpacedText(dl, uf, ts, ImVec2(o.x + (W - tw) * 0.5f, o.y + (headerH - ts) * 0.5f), cTitle, title, 4.5f * k);
    if (g_game.paused || ij2::Frozen()) SpacedText(dl, uf, 15 * k, ImVec2(o.x + pad, o.y + (headerH - 15 * k) * 0.5f), cCyan, "FROZEN", 2.f * k);
    else if (g_game.cellsHeld) SpacedText(dl, uf, ls, ImVec2(o.x + pad, o.y + (headerH - ls) * 0.5f), cTitle, "HOLDING THE LAST EXCHANGE", 1.5f * k);
    {
        const char* hint = dense ? "1 CELL = 1 FRAME (HALF WIDTH)" : "1 CELL = 1 FRAME";
        float hw = SpacedWidth(uf, ls, hint, 1.5f * k);
        SpacedText(dl, uf, ls, ImVec2(o.x + W - pad - hw, o.y + (headerH - ls) * 0.5f), cTitle, hint, 1.5f * k);
    }

    // ---- timelines
    float y = o.y + headerH + pad;
    const float x0 = o.x + pad + labelW, step = cw + cg;
    for (int p = 0; p < 2; ++p) {
        const PlayerMeter& m = g_game.meter[p];
        const int vis = (int)(m.cells.size() < (size_t)cells ? m.cells.size() : (size_t)cells);   // from the start of the exchange
        std::vector<fc::Cell> row(m.cells.begin(), m.cells.begin() + vis);
        const float yBar = y + nameH, yNum = yBar + ch + 2 * k;
        dl->AddText(uf, 15 * k, ImVec2(o.x + pad, yBar + (ch - 15 * k) * 0.5f), cPlayer[p], p == 0 ? "P1" : "P2");
        for (int i = 0; i < cells; ++i) {
            ImVec2 a(x0 + i * step, yBar), b(a.x + cw, a.y + ch);
            dl->AddRectFilled(a, b, KindColor(i < vis ? row[i].kind : fc::Kind::None));
            if (i % (dense ? 20 : 10) == (dense ? 19 : 9)) dl->AddLine(ImVec2(b.x + cg * 0.5f, yBar - 2 * k), ImVec2(b.x + cg * 0.5f, b.y + 2 * k), IM_COL32(110, 140, 166, 120), 1.f);
        }
        // segment lengths; free frames are only counted when they are a gap between two stuns
        for (const fc::Run& r : fc::Runs(row.data(), vis)) {
            const float xa = x0 + r.first * step, xb = x0 + (r.first + r.count) * step - cg;
            if (r.gap) dl->AddRect(ImVec2(xa - 1.5f * k, yBar - 1.5f * k), ImVec2(xb + 1.5f * k, yBar + ch + 1.5f * k), cCyan, 0.f, 0, 1.6f * k);
            const bool counted = r.gap || (r.kind != fc::Kind::Idle && r.kind != fc::Kind::None);
            const bool cutOff = r.first == 0 && g_game.cellsCut;   // its beginning has been dropped: the length is not known
            if (!counted || cutOff) continue;
            char t[12];
            snprintf(t, sizeof(t), "%d", r.count);
            ImVec2 sz = uf->CalcTextSizeA(ns, FLT_MAX, 0.f, t);
            if (sz.x > (xb - xa) + 3 * k) continue;          // too narrow for its number: leave it out
            dl->AddText(uf, ns, ImVec2((xa + xb - sz.x) * 0.5f, yNum), r.gap ? cCyan : KindColor(r.kind), t);
        }
        // move starts (white; cyan when the move cut the previous one short) and the frame an attack connected on
        for (int i = 0; i < vis; ++i) {
            const float xa = x0 + i * step;
            if (row[i].flags & fc::kMoveStart)
                dl->AddLine(ImVec2(xa - cg * 0.5f, y + 1 * k), ImVec2(xa - cg * 0.5f, yBar + ch), (row[i].flags & fc::kChained) ? cCyan : cWhite, 1.6f * k);
            if (row[i].flags & fc::kContact) {
                ImVec2 c(xa + cw * 0.5f, yBar + ch * 0.5f);
                dl->AddCircleFilled(c, 3.3f * k, IM_COL32(10, 14, 20, 255), 12);
                dl->AddCircleFilled(c, 2.3f * k, cWhite, 12);
            }
        }
        // move names above their first frame, clipped at the next move
        if (vis > 0) {
            const uint32_t f0 = row[0].frame;
            std::vector<std::pair<int, const MeterSeg*>> vs;
            for (const MeterSeg& sg : m.segs) {
                const uint32_t d = sg.frame - f0;
                if (d < (uint32_t)vis && row[d].frame == sg.frame) vs.push_back({(int)d, &sg});
            }
            for (size_t j = 0; j < vs.size(); ++j) {
                if (vs[j].second->name.empty()) continue;
                const float xs = x0 + vs[j].first * step + 3 * k;
                const float xe = j + 1 < vs.size() ? x0 + vs[j + 1].first * step - 3 * k : o.x + W - pad;
                if (xe <= xs) continue;
                dl->PushClipRect(ImVec2(xs, y), ImVec2(xe, y + nameH), true);
                dl->AddText(uf, ns, ImVec2(xs, y + 1 * k), cValue, vs[j].second->name.c_str());
                dl->PopClipRect();
            }
        }
        y += nameH + ch + numH + (p == 0 ? rowGap : 0);
    }
    y += 4 * k;

    // ---- legend
    {
        static const fc::Kind kinds[] = {fc::Kind::Startup, fc::Kind::Active, fc::Kind::Recovery, fc::Kind::HitStun,
                                         fc::Kind::BlockStun, fc::Kind::Down, fc::Kind::GetUp, fc::Kind::Busy, fc::Kind::Cine};
        const float fs = 11 * k, sp = 1.2f * k;
        float x = o.x + pad;
        for (fc::Kind kd : kinds) {
            dl->AddRectFilled(ImVec2(x, y + 4 * k), ImVec2(x + 9 * k, y + 13 * k), KindColor(kd));
            SpacedText(dl, uf, fs, ImVec2(x + 14 * k, y + 3 * k), cLabel, fc::Label(kd), sp);
            x += 14 * k + SpacedWidth(uf, fs, fc::Label(kd), sp) + 16 * k;
        }
        y += legendH;
        x = o.x + pad;
        auto item = [&](int what, const char* text) {
            if (what == 0 || what == 1) dl->AddLine(ImVec2(x + 4 * k, y + 2 * k), ImVec2(x + 4 * k, y + 15 * k), what ? cCyan : cWhite, 1.6f * k);
            else if (what == 2) { dl->AddCircleFilled(ImVec2(x + 4.5f * k, y + 8.5f * k), 3.3f * k, IM_COL32(10, 14, 20, 255), 12); dl->AddCircleFilled(ImVec2(x + 4.5f * k, y + 8.5f * k), 2.3f * k, cWhite, 12); }
            else dl->AddRect(ImVec2(x, y + 4 * k), ImVec2(x + 9 * k, y + 13 * k), cCyan, 0.f, 0, 1.6f * k);
            SpacedText(dl, uf, fs, ImVec2(x + 14 * k, y + 3 * k), cLabel, text, sp);
            x += 14 * k + SpacedWidth(uf, fs, text, sp) + 18 * k;
        };
        item(0, "MOVE STARTS");
        item(1, "FOLLOW-UP OR CANCEL");
        item(2, "CONNECTED");
        item(3, "GAP: FREE BETWEEN TWO STUNS");
        SpacedText(dl, uf, fs, ImVec2(x, y + 3 * k), cDim, "NUMBERS UNDER A BAR = FRAMES", sp);
        y += legendH + 8 * k;
    }

    // ---- table: measured numbers, and the move list's under them
    {
        const float tx = o.x + pad, tW = W - pad * 2, xMove = tx + 44 * k, xNum = tx + tW * 0.31f, colW = (tx + tW - xNum) / 7.f;
        static const char* const head[7] = {"START-UP", "ACTIVE", "RECOVERY", "TOTAL", "ON HIT", "ON BLOCK", "CANCEL ADV"};
        const ImU32 hc[7] = {KindColor(fc::Kind::Startup), KindColor(fc::Kind::Active), KindColor(fc::Kind::Recovery), cLabel,
                             KindColor(fc::Kind::HitStun), KindColor(fc::Kind::BlockStun), cLabel};
        auto toneCol = [&](hudm::Tone t) { return t == hudm::Tone::Live ? cCyan : t == hudm::Tone::Good ? IM_COL32(110, 236, 140, 255) : t == hudm::Tone::Bad ? IM_COL32(255, 112, 112, 255) : t == hudm::Tone::Dim ? cDim : cValue; };
        dl->AddRectFilled(ImVec2(tx, y), ImVec2(tx + tW, y + thH), cBandA);
        SpacedText(dl, uf, ls, ImVec2(xMove, y + (thH - ls) * 0.5f), cLabel, "MOVE", 2.f * k);
        for (int c = 0; c < 7; ++c) {
            float w = SpacedWidth(uf, ls, head[c], 1.6f * k);
            SpacedText(dl, uf, ls, ImVec2(xNum + colW * (c + 0.5f) - w * 0.5f, y + (thH - ls) * 0.5f), hc[c], head[c], 1.6f * k);
        }
        y += thH;
        for (int p = 0; p < 2; ++p) {
            const PlayerMeter& pm = g_game.meter[p];
            const MoveStats ms = Shown(pm);
            const bool haveList = ms.valid && ms.off;
            dl->AddRectFilled(ImVec2(tx, y), ImVec2(tx + tW, y + valH), cBandB);
            dl->AddRectFilled(ImVec2(tx, y + valH), ImVec2(tx + tW, y + valH + listH), cBandA);
            dl->AddText(uf, 16 * k, ImVec2(tx + 8 * k, y + (valH - 16 * k) * 0.5f), cPlayer[p], p == 0 ? "P1" : "P2");
            const hudm::Numbers num = hudm::NumbersFor(pm);   // measured, and the move list's
            std::string name = ms.valid ? ms.name : std::string();
            if (name.empty() && !pm.segs.empty() && (pm.inMove || ms.valid)) name = pm.segs.back().name;
            if (name.empty()) name = "-";
            dl->PushClipRect(ImVec2(xMove, y), ImVec2(xNum - 6 * k, y + valH), true);
            dl->AddText(uf, 17 * k, ImVec2(xMove, y + (valH - 17 * k) * 0.5f), cValue, name.c_str());
            dl->PopClipRect();
            for (int c = 0; c < 7; ++c) {
                const char* v = num.v[c].c_str();
                ImVec2 sz = vf->CalcTextSizeA(21 * k, FLT_MAX, 0.f, v);
                dl->AddText(vf, 21 * k, ImVec2(xNum + colW * (c + 0.5f) - sz.x * 0.5f, y + (valH - sz.y) * 0.5f), toneCol(num.tone[c]), v);
            }
            y += valH;
            // move list
            const float fs = 13 * k;
            SpacedText(dl, uf, 11 * k, ImVec2(xMove, y + (listH - 11 * k) * 0.5f), cDim, "MOVE LIST", 1.5f * k);
            if (haveList) {
                float lx = xMove + SpacedWidth(uf, 11 * k, "MOVE LIST", 1.5f * k) + 12 * k;
                dl->AddText(uf, fs, ImVec2(lx, y + (listH - fs) * 0.5f), cLabel, movelist::TypeName(ms.offType));
                if (ms.offMismatch) {
                    lx += uf->CalcTextSizeA(fs, FLT_MAX, 0.f, movelist::TypeName(ms.offType)).x + 12 * k;
                    SpacedText(dl, uf, 11 * k, ImVec2(lx, y + (listH - 11 * k) * 0.5f), IM_COL32(255, 160, 70, 255), "MEASURED DIFFERS", 1.2f * k);
                }
                for (int c = 0; c < 7; ++c) {
                    const char* l = num.l[c].c_str();
                    ImVec2 sz = uf->CalcTextSizeA(fs, FLT_MAX, 0.f, l);
                    dl->AddText(uf, fs, ImVec2(xNum + colW * (c + 0.5f) - sz.x * 0.5f, y + (listH - fs) * 0.5f), cLabel, l);
                }
            } else {
                dl->AddText(uf, fs, ImVec2(xMove + SpacedWidth(uf, 11 * k, "MOVE LIST", 1.5f * k) + 12 * k, y + (listH - fs) * 0.5f), cDim, "-");
            }
            y += listH;
            if (!pm.gaps.empty()) {
                dl->AddText(uf, 13 * k, ImVec2(tx + 8 * k, y + 5 * k), cPlayer[p], p == 0 ? "P1" : "P2");
                SpacedText(dl, uf, 12 * k, ImVec2(xMove, y + 6 * k), cLabel, pm.gapsBlocked ? "GAPS ON BLOCK" : "GAPS ON HIT", 2.f * k);
                DrawGapChips(dl, uf, k, xMove + 130 * k, y, pm, cLabel);
                y += gapsH;
            }
        }
        dl->AddLine(ImVec2(xNum - 2 * k, y - 2 * (valH + listH) - gapRows * gapsH - thH), ImVec2(xNum - 2 * k, y), IM_COL32(70, 102, 128, 140), 1.f);
        y += 4 * k;
    }

    // ---- raw values
    for (int p = 0; p < 2; ++p) {
        const PlayerSample& s = g_game.p[p];
        const PlayerMeter& pm = g_game.meter[p];
        char t[96], mv[16];
        if (s.moveId == -1) snprintf(mv, sizeof(mv), "-"); else snprintf(mv, sizeof(mv), "%X", (unsigned)s.moveId);
        if (pm.prevClock >= 0.f) snprintf(t, sizeof(t), "STATE %04X   CLOCK %.1f   MOVE ID %s", (unsigned)s.state, pm.prevClock, mv);
        else snprintf(t, sizeof(t), "STATE %04X   CLOCK -   MOVE ID %s", (unsigned)s.state, mv);
        const float x = o.x + pad + (W - pad * 2) * 0.5f * p;
        dl->AddText(uf, 12 * k, ImVec2(x + 8 * k, y + 3 * k), cPlayer[p], p == 0 ? "P1" : "P2");
        SpacedText(dl, uf, 11.5f * k, ImVec2(x + 34 * k, y + 3.5f * k), cDim, t, 1.2f * k);
    }

    dl->AddRect(o, ImVec2(o.x + W, o.y + H), cBorder, 0.f, 0, 1.f);
    dl->AddLine(ImVec2(o.x, o.y + headerH), ImVec2(o.x + W, o.y + headerH), IM_COL32(110, 150, 180, 255), 1.f);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

static void DrawFrameMeter(float sw, float sh);
// PANEL STYLE = HUD: drawn straight onto the screen, on the lines of the game's fight HUD (hudframe.cpp)
static hudf::Fonts HudFonts() { return hudf::Fonts{{g_uiFont, g_valueFont, g_menuFont, g_bigFont}}; }
static void DrawFrameHud(float sw, float sh) {
    hudf::Names names[2];
    for (int p = 0; p < 2; ++p) {
        const PlayerMeter& pm = g_game.meter[p];
        const MoveStats ms = Shown(pm);
        if (ms.valid) names[p].move = ms.name;
        if (ms.valid && ms.off) names[p].type = movelist::TypeName(ms.offType);
        if (names[p].move.empty() && !pm.segs.empty() && (pm.inMove || ms.valid)) names[p].move = pm.segs.back().name;
    }
    hudf::Draw(ImGui::GetBackgroundDrawList(), sw, sh, g_game, names, HudFonts(), (g_game.paused || ij2::Frozen()) && !rp::Taken(), rp::Playing());
}

static void DrawMeterPanel(float sw, float sh) {
    if (g_ui.panelStyle == 3) { DrawFrameHud(sw, sh); return; }
    if (g_ui.panelStyle == 1) DrawFrameMeterAdvanced(sw, sh);
    else if (g_ui.panelStyle == 2) DrawFrameMeter(sw, sh);
    else DrawFrameMeterGame(sw, sh);
}

static void DrawFrameMeter(float sw, float sh) {
    const int cells = 80;
    const float cw = 9.f, chh = 16.f, gap = 1.f;
    float width = cells * (cw + gap) + 16;
    PanelPlace(ImVec2((sw - width) * 0.5f, sh * 0.80f));
    ImGui::SetNextWindowBgAlpha(0.72f);
    ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing |
                          ImGuiWindowFlags_NoNav;
    if (!PanelMouse()) fl |= ImGuiWindowFlags_NoInputs;
    ImGui::Begin("##framemeter", nullptr, fl);
    PanelSeen();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int p = 0; p < 2; ++p) {
        const PlayerMeter& m = g_game.meter[p];
        ImGui::TextColored(p == 0 ? ImVec4(1, .86f, .25f, 1) : ImVec4(.25f, .86f, 1, 1), "P%d", p + 1);
        ImGui::SameLine(34);
        ImVec2 o = ImGui::GetCursorScreenPos();
        size_t n = m.history.size();
        size_t start = n > (size_t)cells ? n - cells : 0;
        for (int i = 0; i < cells; ++i) {
            size_t idx = start + i;
            FState s = idx < n ? m.history[idx] : FState::None;
            ImVec2 a(o.x + i * (cw + gap), o.y), b(a.x + cw, a.y + chh);
            dl->AddRectFilled(a, b, StateColor(s));
        }
        ImGui::Dummy(ImVec2(cells * (cw + gap), chh));
    }

    // move line (live while the move runs)
    const PlayerMeter& pm = g_game.meter[0];
    const MoveStats ms = Shown(pm);
    char buf[256];
    // During strings / combos keep showing the last move that finished (or was chained into the next),
    // with the move currently in progress as a short tail.
    char cur[96] = "";
    if (pm.inMove) {
        if (pm.seenActive) snprintf(cur, sizeof(cur), "   [now %d/%d/%d...]", pm.startupFrames - 1, pm.activeFrames, pm.recoveryFrames + 1);
        else snprintf(cur, sizeof(cur), "   [now startup %d...]", pm.moveFrames);
    }
    // move line: labels coloured like the bars (Startup / Active / Recovery)
    auto colOf = [](FState f) { return ImGui::ColorConvertU32ToFloat4(StateColor(f)); };
    ImGui::TextUnformatted("P1 move ");
    ImGui::SameLine(0, 4);
    if (ms.valid) {
        ImGui::TextColored(colOf(FState::Startup), "Startup %d", ms.startup - 1); ImGui::SameLine(0, 14);
        if (ms.hitOn > 0) ImGui::TextColored(colOf(FState::Active), "Active %d (connected on %d)", ms.active, ms.hitOn);
        else ImGui::TextColored(colOf(FState::Active), "Active %d", ms.active);
        ImGui::SameLine(0, 14);
        ImGui::TextColored(colOf(FState::Recovery), "Recovery %d", ms.recovery + 1); ImGui::SameLine(0, 14);
        ImGui::Text("Total %d%s%s%s", ms.total, ms.chained ? " (chained)" : "", ms.fromCache ? "  (whiff/block data)" : "", cur);
    } else if (pm.noHitbox && ms.total > 0) {
        ImGui::Text("Total %d   (no hitbox found - throw, stance or movement?)%s", ms.total, cur);
    } else {
        ImGui::Text("-%s", cur);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("   P1 %s | P2 %s%s", FStateName(g_game.p[0].fstate), FStateName(g_game.p[1].fstate),
                        (g_game.paused || ij2::Frozen()) ? "   [FROZEN]" : "");
    // official move-list values for the identified move
    if (ms.valid && ms.off) {
        ImGui::TextDisabled("Move list: %s (%s)  %d / %d / %d   block %+d   hit %+d   cancel %s", ms.name.c_str(), movelist::TypeName(ms.offType),
                            ms.offStartup, ms.offActive, ms.offRecovery, ms.offBlock, ms.offHit,
                            ms.offCancel ? std::to_string(ms.offCancel).c_str() : "N/A");
        if (ms.offMismatch) { ImGui::SameLine(); ImGui::TextColored(ImVec4(1, .55f, .2f, 1), "  measured differs"); }
    } else if (movelist::Scanning()) {
        ImGui::TextDisabled("Move list: loading...");
    }

    // advantage line: Hit / Block / Cancel
    auto advCol = [](int a) { return a > 0 ? ImVec4(.4f, 1, .5f, 1) : a < 0 ? ImVec4(1, .45f, .45f, 1) : ImVec4(1, 1, 1, 1); };
    // show either hit or block advantage - whichever the latest (or live) interaction was
    bool showBlock = pm.liveCell == 1 || (pm.liveCell != 0 && pm.blockValid);
    bool showHit = pm.liveCell == 0 || (pm.liveCell != 1 && pm.hitValid);
    if (showHit) {
        ImGui::TextColored(colOf(FState::Hitstun), "Hit advantage");
        ImGui::SameLine();
        ImGui::TextColored(advCol(pm.liveCell == 0 ? pm.liveAdv : pm.hitAdv), "%s", HitText(pm).c_str());
        ImGui::SameLine(0, 24);
    } else if (showBlock) {
        ImGui::TextColored(colOf(FState::Blockstun), "Block advantage");
        ImGui::SameLine();
        if (pm.liveCell == 1) ImGui::TextColored(advCol(pm.liveAdv), "%s...", Adv(pm.liveAdv).c_str());
        else ImGui::TextColored(advCol(pm.blockAdv), "%s", Adv(pm.blockAdv).c_str());
        ImGui::SameLine(0, 24);
    } else {
        ImGui::TextDisabled("Advantage -");
        ImGui::SameLine(0, 24);
    }
    ImGui::TextUnformatted("Cancel");
    ImGui::SameLine();
    if (ms.valid && ms.off) ImGui::Text("%s", ms.offCancel ? Adv(ms.offCancel).c_str() : "N/A");
    else if (pm.cancelValid) ImGui::TextColored(advCol(pm.cancelAdv), "%s", Adv(pm.cancelAdv).c_str());
    else ImGui::TextDisabled("-");
    // gaps in the last string / multi-hit special: free frames the defender had between hits
    if (!pm.gaps.empty()) {
        ImGui::TextUnformatted(pm.gapsBlocked ? "Gaps on block:" : "Gaps on hit:");
        for (int gp : pm.gaps) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(.8f, .8f, .8f, 1), "%df", gp);
        }
    } else if (pm.blockValid || pm.hitValid) {
        ImGui::TextDisabled("No gaps in the last string");
    }
    ImGui::End();
}

// ------------------------------------------------------------------ struct explorer
struct Watch { std::string label; uintptr_t addr; int type; }; // 0 int32, 1 float, 2 u8, 3 ptr
static std::vector<Watch> g_watches;

static char g_exAddrText[256] = "p1";
static int g_exSize = 0x400;
static int g_exView = 0; // 0 int32, 1 float, 2 hex
static std::vector<uint8_t> g_exCur, g_exPrev, g_snapA, g_snapB;
static std::vector<uint32_t> g_exLastChange; // frame index of last change per dword
static uintptr_t g_exAddr = 0;
static std::string g_exErr;
static bool g_onlyChanged = false, g_onlyDiff = false;

static uintptr_t EvalText(const char* text, std::string* err) {
    auto e = mem::Expr::Parse(text, err);
    if (!e) return 0;
    mem::EvalCtx c;
    if (g_cfg.p1) c.p1 = g_cfg.p1->Eval(c);
    if (g_cfg.p2) c.p2 = g_cfg.p2->Eval(c);
    c.self = c.p1;
    uintptr_t a = e->Eval(c);
    if (!a && err) *err = "expression evaluated to 0 (unresolved pointer?)";
    return a;
}

static void ExplorerRead() {
    g_exAddr = EvalText(g_exAddrText, &g_exErr);
    if (!g_exAddr) return;
    g_exErr.clear();
    size_t n = (size_t)g_exSize;
    std::vector<uint8_t> buf(n);
    if (!mem::ReadRaw(g_exAddr, buf.data(), n)) {
        // read what we can, dword by dword
        for (size_t i = 0; i + 4 <= n; i += 4) if (!mem::ReadRaw(g_exAddr + i, &buf[i], 4)) memset(&buf[i], 0xCD, 4);
    }
    if (g_exCur.size() != n) { g_exCur = buf; g_exPrev = buf; g_exLastChange.assign(n / 4, 0); return; }
    g_exPrev = g_exCur;
    g_exCur = buf;
    for (size_t i = 0; i + 4 <= n; i += 4)
        if (memcmp(&g_exCur[i], &g_exPrev[i], 4) != 0) g_exLastChange[i / 4] = (uint32_t)g_game.logicalFrame;
}

static void DrawExplorer() {
    ImGui::SetNextWindowSize(ImVec2(560, 600), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Struct Explorer", &g_ui.showExplorer)) { ImGui::End(); return; }
    ImGui::TextWrapped("Live view of memory at an address expression. Use p1 / p2 for the player objects, "
                       "e.g. p1, [p1+40], rva:1234. Green rows changed in the last 30 frames.");
    ImGui::SetNextItemWidth(260);
    ImGui::InputText("Address", g_exAddrText, sizeof(g_exAddrText));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::InputInt("Size", &g_exSize, 0x100, 0x400, ImGuiInputTextFlags_CharsHexadecimal);
    if (g_exSize < 0x10) g_exSize = 0x10;
    if (g_exSize > 0x4000) g_exSize = 0x4000;
    ImGui::RadioButton("int32", &g_exView, 0); ImGui::SameLine();
    ImGui::RadioButton("float", &g_exView, 1); ImGui::SameLine();
    ImGui::RadioButton("hex", &g_exView, 2); ImGui::SameLine();
    ImGui::Checkbox("Only changing", &g_onlyChanged);

    if (ImGui::Button("Snapshot A")) g_snapA = g_exCur;
    ImGui::SameLine();
    if (ImGui::Button("Snapshot B")) g_snapB = g_exCur;
    ImGui::SameLine();
    ImGui::Checkbox("Only A != B", &g_onlyDiff);
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Snapshot A while idle, do a move and freeze (F5) on an active frame, Snapshot B.\n"
                          "Offsets that differ are candidates for state / active-flag fields.");

    ExplorerRead();
    if (!g_exErr.empty()) ImGui::TextColored(ImVec4(1, .4f, .4f, 1), "%s", g_exErr.c_str());
    else ImGui::Text("Base: %llX", (unsigned long long)g_exAddr);

    bool diffMode = g_onlyDiff && g_snapA.size() == g_exCur.size() && g_snapB.size() == g_exCur.size();
    if (ImGui::BeginTable("ex", diffMode ? 5 : 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders,
                          ImVec2(0, ImGui::GetContentRegionAvail().y))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Offset", ImGuiTableColumnFlags_WidthFixed, 60);
        ImGui::TableSetupColumn("Value");
        if (diffMode) ImGui::TableSetupColumn("A -> B");
        ImGui::TableSetupColumn("Ptr?", ImGuiTableColumnFlags_WidthFixed, 50);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 50);
        ImGui::TableHeadersRow();
        for (size_t off = 0; off + 4 <= g_exCur.size(); off += 4) {
            bool recent = g_game.logicalFrame - g_exLastChange[off / 4] < 30 && g_exLastChange[off / 4] != 0;
            if (g_onlyChanged && !recent) continue;
            if (diffMode && memcmp(&g_snapA[off], &g_snapB[off], 4) == 0) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("+%03zX", off);
            ImGui::TableNextColumn();
            int32_t iv; float fv; memcpy(&iv, &g_exCur[off], 4); memcpy(&fv, &g_exCur[off], 4);
            ImVec4 col = recent ? ImVec4(.4f, 1, .5f, 1) : ImVec4(.85f, .85f, .85f, 1);
            if (g_exView == 0) ImGui::TextColored(col, "%d", iv);
            else if (g_exView == 1) ImGui::TextColored(col, "%.4f", fv);
            else ImGui::TextColored(col, "%08X", (uint32_t)iv);
            if (diffMode) {
                ImGui::TableNextColumn();
                int32_t a, b; memcpy(&a, &g_snapA[off], 4); memcpy(&b, &g_snapB[off], 4);
                if (g_exView == 1) { float fa, fb; memcpy(&fa, &a, 4); memcpy(&fb, &b, 4); ImGui::Text("%.3f -> %.3f", fa, fb); }
                else ImGui::Text("%d -> %d", a, b);
            }
            ImGui::TableNextColumn();
            ImGui::PushID((int)off);
            if (off % 8 == 0 && off + 8 <= g_exCur.size()) {
                uint64_t pv; memcpy(&pv, &g_exCur[off], 8);
                if (mem::LooksLikePointer(pv) && ImGui::SmallButton("go")) {
                    std::string t = std::string("[") + g_exAddrText + "+" ;
                    char h[32]; snprintf(h, sizeof(h), "%zX]", off);
                    t += h;
                    strncpy(g_exAddrText, t.c_str(), sizeof(g_exAddrText) - 1);
                    g_exCur.clear();
                }
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("watch")) {
                char lbl[300]; snprintf(lbl, sizeof(lbl), "%s+%zX", g_exAddrText, off);
                g_watches.push_back({lbl, g_exAddr + off, g_exView == 1 ? 1 : 0});
                g_ui.showWatches = true;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

static void DrawWatches() {
    ImGui::SetNextWindowSize(ImVec2(460, 260), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Watches", &g_ui.showWatches)) { ImGui::End(); return; }
    ImGui::TextDisabled("Pinned addresses. Copy the label into IJ2FrameLab.ini (replace the p1 prefix with self for [Fields]).");
    int remove = -1;
    for (size_t i = 0; i < g_watches.size(); ++i) {
        Watch& w = g_watches[i];
        ImGui::PushID((int)i);
        const char* types[] = {"int32", "float", "u8", "ptr"};
        ImGui::SetNextItemWidth(70);
        ImGui::Combo("##t", &w.type, types, 4);
        ImGui::SameLine();
        switch (w.type) {
        case 0: ImGui::Text("%-12d", mem::ReadOr<int32_t>(w.addr, 0)); break;
        case 1: ImGui::Text("%-12.4f", mem::ReadOr<float>(w.addr, 0)); break;
        case 2: ImGui::Text("%-12u", (unsigned)mem::ReadOr<uint8_t>(w.addr, 0)); break;
        case 3: ImGui::Text("%llX", (unsigned long long)mem::ReadOr<uint64_t>(w.addr, 0)); break;
        }
        ImGui::SameLine(220);
        ImGui::TextUnformatted(w.label.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("copy")) ImGui::SetClipboardText(w.label.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) remove = (int)i;
        ImGui::PopID();
    }
    if (remove >= 0) g_watches.erase(g_watches.begin() + remove);
    ImGui::End();
}

static void DrawCollList() {
    ImGui::SetNextWindowSize(ImVec2(620, 380), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Collision objects", &g_ui.showCollList)) { ImGui::End(); return; }
    ij2::Snapshot sn = ij2::GetSnapshot();
    for (const auto& t : sn.live)
        ImGui::Text("%-24s %llX  born tick %llu  caller %llX  args %llX %llX", ij2::KindName(t.kind), (unsigned long long)t.ptr,
                    (unsigned long long)t.createdTick, (unsigned long long)t.callerRva, (unsigned long long)t.arg1,
                    (unsigned long long)t.arg2);
    ImGui::Separator();
    for (const auto& sh : sn.shapes)
        ImGui::Text("%-22s type %d state %d owner P%d  r %.1f w %.1f l %.1f  pos %.0f %.0f %.0f %s", ij2::KindName(sh.kind), sh.type, sh.state,
                    sh.owner + 1, sh.radius, sh.width, sh.length, sh.pos.x, sh.pos.y, sh.pos.z, sh.hasMat ? "mat" : "");
    ImGui::Separator();
    auto ev = ij2::RecentEvents();
    for (int i = (int)ev.size() - 1; i >= 0 && i >= (int)ev.size() - 40; --i) ImGui::TextUnformatted(ev[i].c_str());
    ImGui::End();
}

// ------------------------------------------------------------------ main menu
static void DrawMenu() {
    // after every (re)load the window starts at the top left, expanded and sized to its contents
    static bool placed = false;
    if (!placed) {
        placed = true;
        ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always);
        ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Always);
    }
    ImGui::Begin("IJ2 Frame Lab", &g_ui.menuOpen);
    ImGui::TextDisabled("Build %s %s", __DATE__, __TIME__);
    ImGui::SameLine();
    if (ImGui::SmallButton("Reload mod")) g_reloadRequested = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Unloads the mod and loads the newest IJ2FrameLab_core.dll (also Ctrl+F5).\nNo game restart needed.");
    ImGui::TextColored(ImVec4(1, .8f, .3f, 1), "Offline / Practice mode only. Do not use online.");
    if (g_game.locked) ImGui::TextColored(ImVec4(1, .4f, .4f, 1), "%s", g_game.lockReason.c_str());
    if (g_cfg.demo) ImGui::TextColored(ImVec4(.5f, .8f, 1, 1), "DEMO MODE: meter shows a scripted pattern (Demo=1 in ini).");


    if (ImGui::CollapsingHeader("Injustice 2 link", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("%s", ij2::Status().c_str());
        if (ij2::Ready()) {
            ij2::Snapshot sn = ij2::GetSnapshot();
            ImGui::Text("Tick %llu   %s", (unsigned long long)sn.tick, ij2::Frozen() ? "[FROZEN]" : "");
            for (int i = 0; i < 2; ++i) {
                const auto& p = sn.p[i];
                if (p.valid)
                    ImGui::Text("P%d state %04X move %d attack %d  hurt %d strike %d  pos %.0f %.0f %.0f", i + 1, p.stateFlags, p.moveId,
                                p.meleeState, (int)p.hurt.size(), (int)p.strike.size(), p.pos.x, p.pos.y, p.pos.z);
                else
                    ImGui::TextDisabled("P%d not in a fight", i + 1);
            }
            if (sn.camValid)
                ImGui::Text("Camera %.0f %.0f %.0f  rot %d %d %d  fov %.1f", sn.camPos.x, sn.camPos.y, sn.camPos.z, sn.camRot.pitch,
                            sn.camRot.yaw, sn.camRot.roll, sn.camFov);
            else
                ImGui::TextDisabled("Camera not captured yet");
            ImGui::Checkbox("Hurtboxes", &g_ui.showHurtPts); ImGui::SameLine();
            ImGui::Checkbox("Hitboxes", &g_ui.showStrike); ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::SliderInt("Hitbox linger", &g_ui.strikeLinger, 0, 30, "%d f");
            ImGui::Checkbox("Projectiles / shaped attacks", &g_ui.showShapes); ImGui::SameLine();
            ImGui::Checkbox("incl. inactive (faint)", &g_ui.shapesInactive);
            ImGui::Text("Shaped collision objects: %d", (int)sn.shapes.size());
            ImGui::Checkbox("Part ids", &g_ui.hurtLabels); ImGui::SameLine();
            ImGui::SetNextItemWidth(80);
            ImGui::DragFloat("r=0 size", &g_ui.zeroRadius, 0.25f, 0.f, 30.f, "%.1f");
            ImGui::Checkbox("Show bones", &g_ui.showBones); ImGui::SameLine();
            ImGui::Checkbox("Bone names", &g_ui.boneLabels); ImGui::SameLine();
            ImGui::SetNextItemWidth(80);
            ImGui::DragFloat("Joint radius", &g_ui.boneRadius, 0.25f, 0.f, 40.f, "%.1f");
            if (ImGui::Button(ij2::Frozen() ? "Unfreeze (F5)" : "Freeze (F5)")) ij2::SetFrozen(!ij2::Frozen());
            ImGui::SameLine();
            if (ImGui::Button("Step (F6)")) ij2::StepOnce();
            ImGui::Separator();
            ImGui::SetNextItemWidth(120);
            ImGui::InputText("Label", g_ui.recLabel, sizeof(g_ui.recLabel));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::InputInt("Ticks", &g_ui.recTicks, 60, 120);
            if (g_ui.recTicks < 10) g_ui.recTicks = 10;
            if (g_ui.recTicks > 900) g_ui.recTicks = 900;
            if (ij2::Recording()) ImGui::Text("Recording... %d%%", ij2::RecordProgress());
            else if (ImGui::Button("Record (Ctrl+F9)")) ij2::StartRecording(g_ui.recTicks, g_ui.recLabel);
            std::string last = ij2::LastRecordingPath();
            if (!last.empty()) ImGui::TextWrapped("Last: %s", last.c_str());
            if (trace::Active()) ImGui::TextColored(ImVec4(1, .8f, .3f, 1), "Tracing hit-test reads... attack now!");
            else if (ImGui::Button("Trace hit test (Ctrl+F10)")) UiStartTrace();
            ImGui::SameLine();
            if (ij2::MeleeTraceArmed()) ImGui::TextColored(ImVec4(1, .8f, .3f, 1), "Armed: attack now");
            else if (ImGui::Button("Trace next attack (Ctrl+F11)")) ij2::ArmMeleeTrace();
            if (!trace::LastFile().empty()) ImGui::TextWrapped("Trace: %s", trace::LastFile().c_str());
            ImGui::Text("Live collision objects: %d", (int)sn.live.size());
            ImGui::SameLine();
            ImGui::Checkbox("List", &g_ui.showCollList);
        }
    }
    if (ImGui::CollapsingHeader("Input buffer")) {
        ImGui::TextDisabled("%s", ibuf::Status().c_str());
        int slot = ibuf::GameBufferSlot();
        if (slot >= 0) ImGui::TextColored(ImVec4(.4f, 1, .5f, 1), "Game buffered-move slot: move #%d", slot);
        else ImGui::TextDisabled("Game buffered-move slot: empty");
        ImGui::Checkbox("Extended buffer (offline only)", &ibuf::g_enabled);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        ImGui::SliderInt("window", &ibuf::g_window, 1, 15, "%d frames");
        ImGui::TextDisabled("Pad 1 (XInput). Presses made while busy are re-pressed on your first free frame.");
        ImGui::Checkbox("Probe log", &ibuf::g_probe);
        if (ImGui::BeginTable("probe", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Pressed early");
            ImGui::TableSetupColumn("Came out");
            ImGui::TableSetupColumn("Game buffered");
            ImGui::TableSetupColumn("Our buffer");
            ImGui::TableSetupColumn("Buttons");
            ImGui::TableHeadersRow();
            auto rows = ibuf::Rows();
            for (size_t i = 0; i < rows.size() && i < 12; ++i) {
                const auto& r = rows[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%d f", r.framesEarly);
                ImGui::TableNextColumn(); ImGui::TextColored(r.cameOut ? ImVec4(.4f, 1, .5f, 1) : ImVec4(1, .45f, .45f, 1), r.cameOut ? "yes" : "no");
                ImGui::TableNextColumn(); ImGui::TextUnformatted(r.gameBuffered ? "yes" : "-");
                ImGui::TableNextColumn(); ImGui::TextUnformatted(r.injected ? "re-pressed" : "-");
                ImGui::TableNextColumn();
                char b[64] = "";
                if (r.buttons & 0x4000) strcat(b, "X ");
                if (r.buttons & 0x8000) strcat(b, "Y ");
                if (r.buttons & 0x2000) strcat(b, "B ");
                if (r.buttons & 0x1000) strcat(b, "A ");
                if (r.buttons & 0x0100) strcat(b, "LB ");
                if (r.buttons & 0x0200) strcat(b, "RB ");
                ImGui::TextUnformatted(b);
            }
            ImGui::EndTable();
        }
    }
    if (ImGui::CollapsingHeader("Display")) {
        ImGui::Checkbox("Frame meter (F4)", &g_ui.showMeter);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130);
        ImGui::Combo("Style", &g_ui.panelStyle, "Game\0Advanced\0Classic\0HUD\0");
        ImGui::Combo("Panel shows", &g_ui.panelView, "P1\0P2\0P1 + P2\0");
        ImGui::SliderFloat("Panel size", &g_ui.hudScale, 0.7f, 1.6f, "%.2f");
        ImGui::Checkbox("Hit / hurt shapes (F3)", &g_ui.showBoxes);
        ImGui::Indent();
        ImGui::Checkbox("Hurt", &g_ui.showHurt); ImGui::SameLine();
        ImGui::Checkbox("Hit", &g_ui.showHit); ImGui::SameLine();
        ImGui::Checkbox("Throw", &g_ui.showThrow); ImGui::SameLine();
        ImGui::Checkbox("Push", &g_ui.showPush); ImGui::SameLine();
        ImGui::Checkbox("Other", &g_ui.showOther);
        ImGui::SliderFloat("Hitbox opacity", &g_ui.hitAlpha, 0.1f, 4.f, "%.2f");
        ImGui::SliderFloat("Hurtbox opacity", &g_ui.hurtAlpha, 0.1f, 4.f, "%.2f");
        ImGui::Checkbox("Filled", &g_ui.fill); ImGui::SameLine();
        ImGui::Checkbox("Player position markers", &g_ui.showMarkers);
        ImGui::Unindent();
        if (ImGui::Button(g_game.paused ? "Resume (F5)" : "Pause (F5)")) GameTogglePause();
        ImGui::SameLine();
        if (ImGui::Button("Step 1 frame (F6)")) GameStep();
        if (!g_cfg.gameSpeed) { ImGui::SameLine(); ImGui::TextDisabled("(meter-only: set GameSpeed)"); }
    }

    if (ImGui::CollapsingHeader("Live values")) {
        for (int i = 0; i < 2; ++i) {
            const PlayerSample& p = g_game.p[i];
            ImGui::Text("P%d obj %llX %s", i + 1, (unsigned long long)p.object, p.valid ? "" : "(unresolved)");
            if (!p.valid) continue;
            ImGui::Text("  pos %.1f %.1f %.1f  state %d  moveFrame %d", p.pos[0], p.pos[1], p.pos[2], p.state, p.moveFrame);
            ImGui::Text("  actionable %d  active %d  hitstun %d  blockstun %d  -> %s", p.actionable, p.attackActive,
                        p.hitstun, p.blockstun, FStateName(p.fstate));
        }
        ImGui::Text("Logical frame %llu   Camera %s", (unsigned long long)g_game.logicalFrame, g_cam.valid ? "OK" : "not set");
    }

    if (ImGui::CollapsingHeader("Reverse-engineering tools")) {
        ImGui::Checkbox("Struct Explorer", &g_ui.showExplorer); ImGui::SameLine();
        ImGui::Checkbox("Watches", &g_ui.showWatches);
        static char sig[256] = "";
        static char res[128] = "";
        ImGui::SetNextItemWidth(280);
        ImGui::InputText("##sig", sig, sizeof(sig));
        ImGui::SameLine();
        if (ImGui::Button("Find pattern")) {
            uintptr_t a = mem::FindPattern(sig);
            if (a) snprintf(res, sizeof(res), "match at rva:%llX", (unsigned long long)(a - mem::ModuleBase()));
            else snprintf(res, sizeof(res), "no match");
        }
        ImGui::TextUnformatted(res);
        ImGui::Text("Module base %llX  size %llX", (unsigned long long)mem::ModuleBase(), (unsigned long long)mem::ModuleSize());
    }

    if (ImGui::CollapsingHeader("Config")) {
        ImGui::TextWrapped("%s", g_cfg.path.c_str());
        ImGui::Text("%d shape sources configured", (int)g_cfg.boxes.size());
        for (auto& e : g_cfg.errors) ImGui::TextColored(ImVec4(1, .5f, .4f, 1), "%s", e.c_str());
        if (ImGui::Button("Reload IJ2FrameLab.ini")) {
            std::string p = g_cfg.path;
            g_cfg.Load(p);
            g_game = GameState();
        }
    }
    ImGui::End();
}

// ------------------------------------------------------------------ FRAME LAB options: rows and values
// Laid out like the game's practice pause menu, mirrored on the right: white caps items on a thin arc of
// bullets, a pointer line from the screen edge to the selected one. Pad / keyboard belong to it while open.
namespace dib { void SetBlock(bool on); }
// The keyboard stays ours a little longer than the options screen: until the key that closed it (Esc, Enter ...) is up
// again, so the game does not take the same press as "back" or "select".
static bool g_kbHold = false;
bool UiCapturesInput() { return !gin::Available() && (g_ui.gameMenu || g_kbHold); }

struct Repeat { bool prev = false; ULONGLONG next = 0; };
static bool Fire(bool down, Repeat& r) {
    ULONGLONG now = GetTickCount64();
    bool f = false;
    if (down && !r.prev) { f = true; r.next = now + 320; }
    else if (down && now >= r.next) { f = true; r.next = now + 85; }
    r.prev = down;
    return f;
}

enum class GmKind { Toggle, Choice, Slider, Action };
enum GmId { GmFrameData, GmPanelStyle, GmPanelView, GmPanelSize, GmLayout, GmHitText, GmHitboxes, GmHurtboxes, GmHitAlpha, GmHurtAlpha, GmLinger, GmFill, GmBuffer, GmBufWindow, GmRevNormals, GmResetKeys, GmScreenshot, GmAdvanced, GmReload };
struct GmItem { GmId id; const char* label; GmKind kind; };
static const GmItem kGm[] = {
    {GmFrameData, "FRAME DATA", GmKind::Toggle},   {GmPanelStyle, "PANEL STYLE", GmKind::Choice}, {GmPanelView, "PANEL SHOWS", GmKind::Choice}, {GmPanelSize, "PANEL SIZE", GmKind::Slider},
    {GmLayout, "MOVE / RESIZE PANEL", GmKind::Action}, {GmHitText, "HIT TEXT ADVANTAGE", GmKind::Toggle},
    {GmHitboxes, "HITBOXES", GmKind::Toggle},      {GmHurtboxes, "HURTBOXES", GmKind::Toggle},    {GmHitAlpha, "HITBOX OPACITY", GmKind::Slider},
    {GmHurtAlpha, "HURTBOX OPACITY", GmKind::Slider},
    {GmLinger, "HITBOX LINGER", GmKind::Slider},
    {GmFill, "FILLED SHAPES", GmKind::Toggle},     {GmBuffer, "INPUT BUFFER", GmKind::Toggle},    {GmBufWindow, "BUFFER WINDOW", GmKind::Slider},
    {GmRevNormals, "DUMMY NORMALS", GmKind::Toggle}, {GmResetKeys, "RESET SHORTCUTS", GmKind::Toggle},
    {GmScreenshot, "TAKE SCREENSHOT", GmKind::Action}, {GmAdvanced, "ADVANCED SETTINGS", GmKind::Action}, {GmReload, "RELOAD MOD", GmKind::Action},
};
static const int kGmN = (int)(sizeof(kGm) / sizeof(kGm[0]));

// sliders: range and step
struct GmRange { float lo, hi, step; };
static GmRange GmRangeOf(GmId id) {
    switch (id) {
    case GmPanelSize: return {0.7f, 1.6f, 0.05f};
    case GmHitAlpha: case GmHurtAlpha: return {0.1f, 4.f, 0.05f};   // above 100% = stronger than the default look
    case GmLinger: return {0.f, 30.f, 1.f};
    case GmBufWindow: return {1.f, 15.f, 1.f};
    default: return {0.f, 1.f, 1.f};
    }
}
static float GmGet(GmId id) {
    switch (id) {
    case GmPanelSize: return g_ui.hudScale;
    case GmHitAlpha: return g_ui.hitAlpha;
    case GmHurtAlpha: return g_ui.hurtAlpha;
    case GmLinger: return (float)g_ui.strikeLinger;
    case GmBufWindow: return (float)ibuf::g_window;
    default: return 0.f;
    }
}
static void GmSet(GmId id, float v) {
    GmRange r = GmRangeOf(id);
    v = r.lo + std::round((v - r.lo) / r.step) * r.step;
    v = v < r.lo ? r.lo : v > r.hi ? r.hi : v;
    switch (id) {
    case GmPanelSize: g_ui.hudScale = v; break;
    case GmHitAlpha: g_ui.hitAlpha = v; break;
    case GmHurtAlpha: g_ui.hurtAlpha = v; break;
    case GmLinger: g_ui.strikeLinger = (int)std::lround(v); break;
    case GmBufWindow: ibuf::g_window = (int)std::lround(v); break;
    default: break;
    }
}

static std::string GmValue(GmId id) {
    char b[32];
    switch (id) {
    case GmFrameData: return g_ui.showMeter ? "ON" : "OFF";
    case GmPanelStyle: return g_ui.panelStyle == 1 ? "ADVANCED" : g_ui.panelStyle == 2 ? "CLASSIC" : g_ui.panelStyle == 3 ? "HUD" : "GAME";
    case GmHitText: return !hittext::Available() ? "NOT AVAILABLE" : g_ui.hitText ? "ON" : "OFF";
    case GmPanelView: return g_ui.panelStyle == 3 ? "P1 + P2" : g_ui.panelView == 2 ? "P1 + P2" : g_ui.panelView == 1 ? "P2" : "P1";
    case GmPanelSize: snprintf(b, sizeof(b), "%.2f", g_ui.hudScale); return b;
    case GmHitAlpha: snprintf(b, sizeof(b), "%d%%", (int)std::lround(g_ui.hitAlpha * 100)); return b;
    case GmHurtAlpha: snprintf(b, sizeof(b), "%d%%", (int)std::lround(g_ui.hurtAlpha * 100)); return b;
    case GmHitboxes: return (g_ui.showBoxes && g_ui.showStrike) ? "ON" : "OFF";
    case GmHurtboxes: return (g_ui.showBoxes && g_ui.showHurtPts) ? "ON" : "OFF";
    case GmLinger: snprintf(b, sizeof(b), "%d F", g_ui.strikeLinger); return b;
    case GmFill: return g_ui.fill ? "ON" : "OFF";
    case GmBuffer: return ibuf::g_enabled ? "ON" : "OFF";
    case GmRevNormals: return revn::g_enabled ? "ON" : "OFF";
    case GmResetKeys: return !rkeys::Available() ? "NOT AVAILABLE" : rkeys::g_enabled ? "ON" : "OFF";
    case GmBufWindow: snprintf(b, sizeof(b), "%d F", ibuf::g_window); return b;
    case GmAdvanced: return g_ui.menuOpen ? "OPEN" : "CLOSED";
    case GmLayout: return "EDIT";
    case GmScreenshot: return "F8";
    case GmReload: return "CTRL + F5";
    default: return "";
    }
}
static void LayoutBegin();
// the HUD style has its place, its size and both fighters: these rows are shown grey and do nothing
static bool GmFixed(GmId id) { return g_ui.panelStyle == 3 && (id == GmPanelView || id == GmPanelSize || id == GmLayout); }
// dir: -1 / +1 = left / right, 0 = select (A / Enter / click)
static void GmChange(int i, int dir) {
    GmId id = kGm[i].id;
    if (GmFixed(id)) return;
    if (kGm[i].kind == GmKind::Slider) {
        GmRange r = GmRangeOf(id);
        float v = GmGet(id) + (dir < 0 ? -r.step : r.step);
        if (dir == 0 && v > r.hi + r.step * 0.01f) v = r.lo;   // A on a slider steps up and wraps
        GmSet(id, v);
        return;
    }
    switch (id) {
    case GmFrameData: g_ui.showMeter = !g_ui.showMeter; break;
    case GmPanelStyle: {
        static const int next[4] = {1, 3, 0, 2}, prev[4] = {2, 0, 3, 1};   // GAME, ADVANCED, HUD, CLASSIC (saved as 0, 1, 3, 2)
        g_ui.panelStyle = (dir < 0 ? prev : next)[g_ui.panelStyle & 3];
        break;
    }
    case GmHitText: g_ui.hitText = !g_ui.hitText; break;
    case GmPanelView: g_ui.panelView = (g_ui.panelView + (dir < 0 ? 2 : 1)) % 3; break;
    case GmHitboxes: {
        bool on = !(g_ui.showBoxes && g_ui.showStrike);
        g_ui.showStrike = g_ui.showShapes = on;
        if (on) g_ui.showBoxes = true;
        break;
    }
    case GmHurtboxes: {
        bool on = !(g_ui.showBoxes && g_ui.showHurtPts);
        g_ui.showHurtPts = on;
        if (on) g_ui.showBoxes = true;
        break;
    }
    case GmFill: g_ui.fill = !g_ui.fill; break;
    case GmBuffer: ibuf::g_enabled = !ibuf::g_enabled; break;
    case GmRevNormals: revn::g_enabled = !revn::g_enabled; break;
    case GmResetKeys: rkeys::g_enabled = !rkeys::g_enabled; break;
    case GmAdvanced: if (dir == 0) g_ui.menuOpen = !g_ui.menuOpen; break;
    case GmReload: if (dir == 0) g_reloadRequested = true; break;
    case GmScreenshot: if (dir == 0) shot::Request(); break;
    case GmLayout: if (dir == 0) LayoutBegin(); break;
    default: break;
    }
}

// ----------------------------------------------------------------------------- FRAME LAB options screen
// Opened from the FRAME LAB row of the practice pause menu and laid out like the game's AI OPTIONS screen. Pad, keyboard
// and mouse: up / down or hover pick a row, left / right, a click or the wheel change its value, A / Enter keeps the
// changes (on an action row it runs the action), B / Esc puts back what was there when the screen opened, Y sets the
// defaults. MOVE / RESIZE PANEL switches to the layout editor further down.
static UiState g_labSaved;
static bool g_labSavedBuf = false;
static bool g_labSavedRev = true, g_labSavedKeys = false;
static int g_labSavedWin = 6;
static bool g_labFresh = true;
static void LabCopyOptions(UiState& to, const UiState& from) {   // only what the screen's rows change
    to.showMeter = from.showMeter; to.panelStyle = from.panelStyle; to.panelView = from.panelView; to.hudScale = from.hudScale; to.hitText = from.hitText;
    to.showBoxes = from.showBoxes; to.showStrike = from.showStrike; to.showShapes = from.showShapes; to.showHurtPts = from.showHurtPts;
    to.hitAlpha = from.hitAlpha; to.hurtAlpha = from.hurtAlpha; to.strikeLinger = from.strikeLinger; to.fill = from.fill;
}
// ---- the screen's options are kept in IJ2FrameLab_options.ini next to the mod: written when the screen (or the layout
//      editor) is left with ACCEPT / DONE, read once when the mod starts. The panel's place is ImGui's own layout file.
static std::string OptionsPath() { return g_cfg.dir + "IJ2FrameLab_options.ini"; }
static void OptionsSave() {
    const std::string path = OptionsPath();
    auto put = [&](const char* key, float v, const char* fmt = "%.0f") { char b[32]; snprintf(b, sizeof(b), fmt, v); WritePrivateProfileStringA("Options", key, b, path.c_str()); };
    put("FrameData", g_ui.showMeter); put("PanelStyle", (float)g_ui.panelStyle); put("PanelShows", (float)g_ui.panelView); put("PanelSize", g_ui.hudScale, "%.2f"); put("HitTextAdvantage", g_ui.hitText);
    put("Boxes", g_ui.showBoxes); put("Hitboxes", g_ui.showStrike); put("Shapes", g_ui.showShapes); put("Hurtboxes", g_ui.showHurtPts);
    put("HitboxOpacity", g_ui.hitAlpha, "%.2f"); put("HurtboxOpacity", g_ui.hurtAlpha, "%.2f"); put("HitboxLinger", (float)g_ui.strikeLinger); put("FilledShapes", g_ui.fill);
    put("InputBuffer", ibuf::g_enabled); put("BufferWindow", (float)ibuf::g_window); put("DummyNormals", revn::g_enabled); put("ResetShortcuts", rkeys::g_enabled);
    put("PlayWhen", (float)(int)drec::GetOptions().when); put("PauseBetween", (float)(int)drec::GetOptions().gap);
    put("ResetBetween", drec::GetOptions().reset);
    put("ShowPlayed", (float)(int)drec::GetOptions().show); put("RecordButton", (float)(int)drec::GetOptions().rec); put("PlayButton", (float)(int)drec::GetOptions().play);
}
void UiLoadOptions() {
    const std::string path = OptionsPath();
    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    auto get = [&](const char* key, float def, float lo, float hi) {
        char b[32] = "";
        GetPrivateProfileStringA("Options", key, "", b, sizeof(b), path.c_str());
        if (!b[0]) return def;
        float v = (float)atof(b);
        return v < lo ? lo : v > hi ? hi : v;
    };
    g_ui.showMeter = get("FrameData", 1, 0, 1) != 0; g_ui.panelStyle = (int)get("PanelStyle", 0, 0, 3); g_ui.panelView = (int)get("PanelShows", 0, 0, 2);
    g_ui.hudScale = get("PanelSize", 1, 0.7f, 1.6f); g_ui.hitText = get("HitTextAdvantage", 0, 0, 1) != 0;
    g_ui.showBoxes = get("Boxes", 1, 0, 1) != 0; g_ui.showStrike = get("Hitboxes", 1, 0, 1) != 0; g_ui.showShapes = get("Shapes", 1, 0, 1) != 0; g_ui.showHurtPts = get("Hurtboxes", 1, 0, 1) != 0;
    g_ui.hitAlpha = get("HitboxOpacity", 1, 0.1f, 4); g_ui.hurtAlpha = get("HurtboxOpacity", 1, 0.1f, 4); g_ui.strikeLinger = (int)get("HitboxLinger", 8, 0, 30); g_ui.fill = get("FilledShapes", 1, 0, 1) != 0;
    ibuf::g_enabled = get("InputBuffer", 0, 0, 1) != 0; ibuf::g_window = (int)get("BufferWindow", 6, 1, 15); revn::g_enabled = get("DummyNormals", 1, 0, 1) != 0; rkeys::g_enabled = get("ResetShortcuts", 0, 0, 1) != 0;
    {
        drec::Options o; o.when = (rmix::When)(int)get("PlayWhen", 0, 0, 3); o.gap = (rmix::Gap)(int)get("PauseBetween", 3, 0, 3); o.show = (drec::Show)(int)get("ShowPlayed", 0, 0, 2); o.reset = get("ResetBetween", 0, 0, 1) != 0;
        o.rec = (drec::Btn)(int)get("RecordButton", 0, 0, 6); o.play = (drec::Btn)(int)get("PlayButton", 1, 0, 6);
        if (o.rec == o.play && o.rec != drec::Btn::Off) { o.rec = drec::Btn::L3; o.play = drec::Btn::R3; }
        drec::SetOptions(o);
    }
    Log("options: loaded (panel style %d, shows %d, size %.2f, frame data %d, hitboxes %d, buffer %d/%d, dummy normals %d)", g_ui.panelStyle, g_ui.panelView, g_ui.hudScale,
        (int)g_ui.showMeter, (int)(g_ui.showBoxes && g_ui.showStrike), (int)ibuf::g_enabled, ibuf::g_window, (int)revn::g_enabled);
}

static void LabOpen() {
    g_labSaved = g_ui;
    g_labSavedBuf = ibuf::g_enabled; g_labSavedWin = ibuf::g_window; g_labSavedRev = revn::g_enabled; g_labSavedKeys = rkeys::g_enabled;
    g_ui.labScreen = true; g_ui.gameMenu = true; g_ui.labSel = 0;
    g_labFresh = true;
    g_pl.edit = false;
}
static void LabClose(bool keep) {
    if (!keep) { LabCopyOptions(g_ui, g_labSaved); ibuf::g_enabled = g_labSavedBuf; ibuf::g_window = g_labSavedWin; revn::g_enabled = g_labSavedRev; rkeys::g_enabled = g_labSavedKeys; }
    else OptionsSave();
    g_ui.gameMenu = false; g_ui.labScreen = false;
    g_pl.edit = false;
    Log("pausemenu: options screen closed (%s): frame data %d, panel shows %d, size %.2f, hitboxes %d, buffer %d/%d", keep ? "accepted" : "cancelled",
        (int)g_ui.showMeter, g_ui.panelView, g_ui.hudScale, (int)(g_ui.showBoxes && g_ui.showStrike), (int)ibuf::g_enabled, ibuf::g_window);
}
static void LabDefaults() {
    LabCopyOptions(g_ui, UiState());
    ibuf::g_enabled = false; ibuf::g_window = 6;
    revn::g_enabled = true; rkeys::g_enabled = false;
}
void UiToggleLabScreen() { if (g_ui.labScreen) LabClose(false); else LabOpen(); }

static void LayoutBegin() {
    g_pl.edit = true; g_pl.savedValid = false; g_pl.drag = 0; g_pl.fresh = true;
    Log("layout: editing the %s panel", g_ui.panelStyle == 1 ? "advanced" : g_ui.panelStyle == 2 ? "classic" : "game");
}
static void LayoutEnd(bool keep) {
    if (!keep && g_pl.savedValid) { g_pl.newPos = g_pl.savedPos; g_pl.setPos = true; g_ui.hudScale = g_pl.savedScale; }
    if (keep) {   // a size set here stays, also when the options screen is cancelled afterwards
        g_labSaved.hudScale = g_ui.hudScale;
        char b[16]; snprintf(b, sizeof(b), "%.2f", g_ui.hudScale);
        WritePrivateProfileStringA("Options", "PanelSize", b, OptionsPath().c_str());
    }
    g_pl.edit = false; g_pl.drag = 0;
    g_labFresh = true;
    Log("layout: %s, panel at %.0f,%.0f size %.0f%%", keep ? "kept" : "cancelled", keep ? g_pl.pos.x : g_pl.savedPos.x, keep ? g_pl.pos.y : g_pl.savedPos.y, g_ui.hudScale * 100);
}

// Returns the prompt's clickable rectangle in r0 / r1.
// a button of the device in use (Xbox, PlayStation, keyboard) and what it does
static void PadPrompt(ImDrawList* dl, ImFont* f, float k, ImVec2& p, glyph::Button b, const char* text, ImVec2* r0 = nullptr, ImVec2* r1 = nullptr) {
    const float h = 21 * k, fs = 20 * k;
    const glyph::Family fam = gin::Current();
    const std::string key = gin::Label(b);
    const float w = padicons::Width(f, h, fam, b, key);
    if (r0) *r0 = ImVec2(p.x - 4 * k, p.y - 6 * k);
    padicons::Draw(dl, f, ImVec2(p.x, p.y + fs * 0.5f), h, fam, b, key);
    dl->AddText(f, fs, ImVec2(p.x + w + 9 * k, p.y), IM_COL32(232, 236, 240, 255), text);
    p.x += w + 9 * k + f->CalcTextSizeA(fs, FLT_MAX, 0, text).x + 20 * k;
    if (r1) *r1 = ImVec2(p.x - 14 * k, p.y + fs + 6 * k);
}
static float PromptWidth(ImFont* f, float k, glyph::Button b, const char* text) {
    return padicons::Width(f, 21 * k, gin::Current(), b, gin::Label(b)) + 9 * k + f->CalcTextSizeA(20 * k, FLT_MAX, 0, text).x + 20 * k;
}
static bool In(ImVec2 p, ImVec2 a, ImVec2 b) { return p.x >= a.x && p.x < b.x && p.y >= a.y && p.y < b.y; }

struct LabInput {
    bool up, dn, lf, rt, ok, back, def, alt, smaller, bigger;
    bool mouse;          // the mouse is ours (not over the advanced window)
    ImVec2 mp;
    bool click, down, moved;
    float wheel;
};
// Pad 1 as the game would have seen it (the game itself gets a neutral pad while the screen is open), the keyboard, and
// the mouse. An invisible window over the whole screen keeps clicks away from the pause menu underneath.
static LabInput LabReadInput(float sw, float sh) {
    LabInput in{};
    uint16_t pb = 0; int16_t lx = 0, ly = 0;
    ibuf::RealPad(pb, lx, ly);
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    const bool focused = pid == GetCurrentProcessId();
    auto key = [&](int vk) { return focused && (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (gin::Available()) {   // every pad and the keyboard, as the game's own menus read them
        const uint32_t w = gin::Held();
        in.up = w & 1; in.dn = w & 2; in.lf = w & 4; in.rt = w & 8;
        in.ok = w & gin::kA; in.back = w & gin::kB; in.def = w & gin::kY; in.alt = w & gin::kX;
        in.smaller = (w & gin::kLB) || key(VK_OEM_MINUS) || key(VK_SUBTRACT); in.bigger = (w & gin::kRB) || key(VK_OEM_PLUS) || key(VK_ADD);
    } else {
    in.up = (pb & 0x0001) || ly > 16000 || key(VK_UP); in.dn = (pb & 0x0002) || ly < -16000 || key(VK_DOWN);
    in.lf = (pb & 0x0004) || lx < -16000 || key(VK_LEFT); in.rt = (pb & 0x0008) || lx > 16000 || key(VK_RIGHT);
    in.ok = (pb & 0x1000) || key(VK_RETURN); in.back = (pb & 0x2000) || key(VK_ESCAPE); in.def = (pb & 0x8000) != 0 || key('Y'); in.alt = (pb & 0x4000) != 0 || key('X');
    in.smaller = (pb & 0x0100) || key(VK_OEM_MINUS) || key(VK_SUBTRACT); in.bigger = (pb & 0x0200) || key(VK_OEM_PLUS) || key(VK_ADD);
    }
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::Begin("##labblock", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
    in.mouse = ImGui::IsWindowHovered();
    ImGui::End();
    ImGuiIO& io = ImGui::GetIO();
    in.mp = io.MousePos;
    in.click = in.mouse && io.MouseClicked[0];
    if (io.MouseClicked[0] && g_cfg.verboseLog) Log("lab: click at %.0f,%.0f%s (active id %s)", io.MousePos.x, io.MousePos.y, in.mouse ? "" : " - not ours, another window is under the mouse", ImGui::IsAnyItemActive() ? "set" : "none");
    in.down = io.MouseDown[0];
    in.moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    in.wheel = in.mouse ? io.MouseWheel : 0.f;
    return in;
}

// ---- MOVE / RESIZE PANEL: the panel of the style that is showing, with a frame and a corner handle. Drag it to move,
// drag the corner (or the wheel) to resize; pad / keyboard: directions move, LB / RB or - / + resize.
static void DrawLayoutEditor(float sw, float sh, const LabInput& in) {
    const float k = sh / 720.f;
    ImFont* f = g_menuFont ? g_menuFont : ImGui::GetFont();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    static Repeat rUp, rDn, rLf, rRt, rSm, rBg;
    static bool pOk = false, pBack = false, pDef = false;
    if (g_pl.fresh) { rUp.prev = in.up; rDn.prev = in.dn; rLf.prev = in.lf; rRt.prev = in.rt; rSm.prev = in.smaller; rBg.prev = in.bigger; pOk = in.ok; pBack = in.back; pDef = in.def; g_pl.fresh = false; }
    if (g_pl.have && !g_pl.savedValid) { g_pl.savedPos = g_pl.pos; g_pl.savedScale = g_ui.hudScale; g_pl.savedValid = true; }
    const bool okF = in.ok && !pOk, backF = in.back && !pBack, defF = in.def && !pDef;
    pOk = in.ok; pBack = in.back; pDef = in.def;

    const GmRange sr = GmRangeOf(GmPanelSize);
    auto setScale = [&](float v) { g_ui.hudScale = v < sr.lo ? sr.lo : v > sr.hi ? sr.hi : std::round(v * 100.f) / 100.f; };
    auto moveTo = [&](ImVec2 q) {
        const float mx = sw - g_pl.size.x, my = sh - g_pl.size.y;
        q.x = q.x > mx ? mx : q.x; q.y = q.y > my ? my : q.y;
        q.x = q.x < 0 ? 0 : q.x; q.y = q.y < 0 ? 0 : q.y;
        g_pl.newPos = ImVec2(std::floor(q.x), std::floor(q.y)); g_pl.setPos = true;
    };

    // prompts along the bottom (also clickable)
    const std::string how = "DRAG THE PANEL TO MOVE IT  -  DRAG ITS CORNER TO RESIZE  -  " +
        (gin::Current() == glyph::Family::Keyboard ? std::string("ARROW KEYS MOVE  -  MINUS / PLUS RESIZE") : "D-PAD MOVES  -  " + gin::Label(glyph::Button::LB) + " / " + gin::Label(glyph::Button::RB) + " RESIZE");
    const char* line = how.c_str();
    const float fsL = 16 * k;
    ImVec2 lsz = f->CalcTextSizeA(fsL, FLT_MAX, 0, line);
    // the help bar sits along the bottom, or along the top while the panel is down there
    const float barH = 78 * k;
    static bool barTop = false;
    if (g_pl.have && !g_pl.drag) {
        const float bottom = g_pl.pos.y + g_pl.size.y;
        if (!barTop && bottom > sh - barH - 8 * k) barTop = true;
        else if (barTop && g_pl.pos.y < barH + 8 * k && bottom <= sh - barH - 8 * k) barTop = false;
        else if (barTop && bottom < sh * 0.5f) barTop = false;
    }
    const float barY = barTop ? 0 : sh - barH;
    dl->AddRectFilled(ImVec2(0, barY), ImVec2(sw, barY + barH), IM_COL32(9, 15, 21, 226));
    dl->AddLine(ImVec2(0, barTop ? barH : barY), ImVec2(sw, barTop ? barH : barY), IM_COL32(34, 58, 78, 255), 1.f);
    dl->AddText(f, fsL, ImVec2((sw - lsz.x) * 0.5f, barY + 10 * k), IM_COL32(170, 182, 194, 255), line);
    ImVec2 a0, a1, b0, b1, y0r, y1r;
    {
        float w = PromptWidth(f, k, glyph::Button::A, "DONE") + PromptWidth(f, k, glyph::Button::B, "CANCEL") + PromptWidth(f, k, glyph::Button::Y, "DEFAULT") - 20 * k;
        ImVec2 p((sw - w) * 0.5f, barY + 42 * k);
        PadPrompt(dl, f, k, p, glyph::Button::A, "DONE", &a0, &a1);
        PadPrompt(dl, f, k, p, glyph::Button::B, "CANCEL", &b0, &b1);
        PadPrompt(dl, f, k, p, glyph::Button::Y, "DEFAULT", &y0r, &y1r);
    }
    const bool clickA = in.click && In(in.mp, a0, a1), clickB = in.click && In(in.mp, b0, b1), clickY = in.click && In(in.mp, y0r, y1r);
    if (okF || clickA) { LayoutEnd(true); return; }
    if (backF || clickB) { LayoutEnd(false); return; }
    if (defF || clickY) { g_pl.reset = true; g_ui.hudScale = 1.f; g_pl.drag = 0; }

    if (!g_pl.have) return;   // the panel has not been drawn yet
    const ImVec2 p0 = g_pl.pos, p1(g_pl.pos.x + g_pl.size.x, g_pl.pos.y + g_pl.size.y);
    const float grip = 26 * k;
    const ImVec2 g0(p1.x - grip, p1.y - grip);
    const bool overGrip = in.mouse && In(in.mp, ImVec2(g0.x - 6 * k, g0.y - 6 * k), ImVec2(p1.x + 10 * k, p1.y + 10 * k));
    const bool overPanel = in.mouse && In(in.mp, p0, p1);
    if (in.click && !clickA && !clickB && !clickY) {
        if (overGrip) { g_pl.drag = 2; g_pl.startScale = g_ui.hudScale; g_pl.startW = g_pl.size.x > 1 ? g_pl.size.x : 1; g_pl.startX = in.mp.x; }
        else if (overPanel) { g_pl.drag = 1; g_pl.grab = ImVec2(in.mp.x - p0.x, in.mp.y - p0.y); }
    }
    if (!in.down) g_pl.drag = 0;
    if (g_pl.drag == 1) moveTo(ImVec2(in.mp.x - g_pl.grab.x, in.mp.y - g_pl.grab.y));
    else if (g_pl.drag == 2) setScale(g_pl.startScale * (g_pl.startW + (in.mp.x - g_pl.startX)) / g_pl.startW);
    if (in.wheel != 0 && (overPanel || overGrip)) setScale(g_ui.hudScale + (in.wheel > 0 ? sr.step : -sr.step));
    const float step = 12 * k;
    ImVec2 q = p0;
    bool nudged = false;
    if (Fire(in.up, rUp)) { q.y -= step; nudged = true; }
    if (Fire(in.dn, rDn)) { q.y += step; nudged = true; }
    if (Fire(in.lf, rLf)) { q.x -= step; nudged = true; }
    if (Fire(in.rt, rRt)) { q.x += step; nudged = true; }
    if (nudged) moveTo(q);
    if (Fire(in.smaller, rSm)) setScale(g_ui.hudScale - sr.step);
    if (Fire(in.bigger, rBg)) setScale(g_ui.hudScale + sr.step);

    // frame, corner handle, size read-out
    const ImU32 cFrame = (g_pl.drag || overPanel || overGrip) ? IM_COL32(110, 226, 250, 255) : IM_COL32(72, 190, 230, 210);
    dl->AddRect(ImVec2(p0.x - 2, p0.y - 2), ImVec2(p1.x + 2, p1.y + 2), cFrame, 0.f, 0, 2.f * k);
    dl->AddTriangleFilled(ImVec2(p1.x + 2, g0.y), ImVec2(p1.x + 2, p1.y + 2), ImVec2(g0.x, p1.y + 2), (g_pl.drag == 2 || overGrip) ? IM_COL32(150, 236, 255, 255) : cFrame);
    char b[48];
    snprintf(b, sizeof(b), "PANEL SIZE %d%%", (int)std::lround(g_ui.hudScale * 100));
    ImVec2 bs = f->CalcTextSizeA(16 * k, FLT_MAX, 0, b);
    float ty = p0.y - bs.y - 8 * k;
    if (ty < 2) ty = p1.y + 8 * k;
    dl->AddRectFilled(ImVec2(p0.x - 2, ty - 3 * k), ImVec2(p0.x + bs.x + 14 * k, ty + bs.y + 3 * k), IM_COL32(9, 15, 21, 226));
    dl->AddText(f, 16 * k, ImVec2(p0.x + 6 * k, ty), IM_COL32(206, 226, 240, 255), b);
}

// ---- the look shared by the options and the recordings screen, measured from the game's AI OPTIONS screen at 1280 x 720
struct LabGeo { float k, W, H, titleH, rowH, x0, y0, rowsY, labelRight, valueMid, fs, axL, axR; };
static LabGeo LabGeometry(float sw, float sh, int rows) {
    LabGeo g;
    g.k = sh / 720.f;
    g.W = 702 * g.k; g.titleH = 36 * g.k; g.rowH = 32.8f * g.k; g.fs = 18 * g.k;
    if (rows > 18) g.rowH *= 18.f / rows;   // the page and its prompts have to fit the screen
    g.H = g.titleH + 12 * g.k + rows * g.rowH + 10 * g.k;
    g.x0 = (sw - g.W) * 0.5f; g.y0 = (sh - g.H) * 0.5f - 18 * g.k;
    g.rowsY = g.y0 + g.titleH + 12 * g.k;
    g.labelRight = g.x0 + g.W * 0.455f; g.valueMid = g.x0 + g.W * 0.736f;
    g.axL = g.x0 + g.W * 0.495f; g.axR = g.x0 + g.W * 0.982f;
    return g;
}
static int LabHover(const LabGeo& g, const LabInput& in, int rows) {
    if (!in.mouse || in.mp.x < g.x0 || in.mp.x >= g.x0 + g.W || in.mp.y < g.rowsY) return -1;
    const int r = (int)((in.mp.y - g.rowsY) / g.rowH);
    return r < rows ? r : -1;
}
static void LabFrame(ImDrawList* dl, ImFont* f, const LabGeo& g, const char* title) {
    dl->AddRectFilled(ImVec2(g.x0, g.y0), ImVec2(g.x0 + g.W, g.y0 + g.H), IM_COL32(9, 15, 21, 236));
    dl->AddRectFilled(ImVec2(g.x0, g.y0), ImVec2(g.x0 + g.W, g.y0 + g.titleH), IM_COL32(24, 44, 60, 255));
    dl->AddRect(ImVec2(g.x0, g.y0), ImVec2(g.x0 + g.W, g.y0 + g.H), IM_COL32(34, 58, 78, 255), 0.f, 0, 1.f);
    ImVec2 ts = f->CalcTextSizeA(26 * g.k, FLT_MAX, 0, title);
    dl->AddText(f, 26 * g.k, ImVec2(g.x0 + (g.W - ts.x) * 0.5f, g.y0 + (g.titleH - ts.y) * 0.5f), IM_COL32(206, 214, 222, 255), title);
}
static void LabRow(ImDrawList* dl, ImFont* f, const LabGeo& g, int i, const char* name, const char* value, bool sel, bool arrows, ImU32 valueCol = 0) {
    const float ry = g.rowsY + i * g.rowH, k = g.k;
    if (sel) {   // highlight bar fading out towards both ends, with the change arrows
        const ImU32 c0 = IM_COL32(120, 140, 160, 0), c1 = IM_COL32(120, 140, 160, 70);
        dl->AddRectFilledMultiColor(ImVec2(g.x0, ry), ImVec2(g.x0 + g.W * 0.5f, ry + g.rowH), c0, c1, c1, c0);
        dl->AddRectFilledMultiColor(ImVec2(g.x0 + g.W * 0.5f, ry), ImVec2(g.x0 + g.W, ry + g.rowH), c1, c0, c0, c1);
        if (arrows) {
            const float ay = ry + g.rowH * 0.5f, a = 6 * k;
            dl->AddTriangleFilled(ImVec2(g.axL - a, ay), ImVec2(g.axL, ay - a), ImVec2(g.axL, ay + a), IM_COL32(70, 84, 98, 255));
            dl->AddTriangleFilled(ImVec2(g.axR + a, ay), ImVec2(g.axR, ay - a), ImVec2(g.axR, ay + a), IM_COL32(150, 162, 174, 255));
        }
    }
    char label[64];
    snprintf(label, sizeof(label), "%s:", name);
    ImVec2 ls = f->CalcTextSizeA(g.fs, FLT_MAX, 0, label);
    dl->AddText(f, g.fs, ImVec2(g.labelRight - ls.x, ry + (g.rowH - ls.y) * 0.5f), sel ? IM_COL32(240, 244, 248, 255) : IM_COL32(150, 158, 166, 255), label);
    ImVec2 vs = f->CalcTextSizeA(g.fs, FLT_MAX, 0, value);
    if (!valueCol) valueCol = sel ? IM_COL32(126, 190, 240, 255) : IM_COL32(84, 142, 196, 255);
    dl->AddText(f, g.fs, ImVec2(g.valueMid - vs.x * 0.5f, ry + (g.rowH - vs.y) * 0.5f), valueCol, value);
}

// beside the RESET SHORTCUTS row while the cursor is on it: what each direction does
static void LabResetKeys(ImDrawList* dl, ImFont* f, const LabGeo& g, int row) {
    const float k = g.k, W = 252 * k, line = 25 * k, H = 5 * line + 46 * k, x = g.x0 - 14 * k - W;
    if (x < 4 * k) return;                                         // no room beside the panel on a narrow screen
    float y = g.rowsY + (row + 0.5f) * g.rowH - H * 0.5f;
    if (y + H > g.y0 + g.H) y = g.y0 + g.H - H;
    const ImU32 dim = IM_COL32(150, 158, 166, 255), blue = IM_COL32(126, 190, 240, 255);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + W, y + H), IM_COL32(9, 15, 21, 236));
    dl->AddRect(ImVec2(x, y), ImVec2(x + W, y + H), IM_COL32(34, 58, 78, 255), 0.f, 0, 1.f);
    dl->AddText(f, 16 * k, ImVec2(x + 14 * k, y + 10 * k), IM_COL32(206, 214, 222, 255), "HOLD A DIRECTION + RESET");
    static const struct { float dx, dy; const char* what; } keys[] = {{-1, 0, "LEFT END OF THE STAGE"}, {0, 1, "MIDDLE"}, {1, 0, "RIGHT END OF THE STAGE"}, {0, -1, "SWAP P1 AND P2"}, {0, 0, "RESET ALONE: LAST PLACE"}};
    for (int i = 0; i < 5; ++i) {
        const float ty = y + 36 * k + i * line, cx = x + 24 * k, cy = ty + 7.5f * k, a = 6.5f * k, dx = keys[i].dx, dy = keys[i].dy;
        const bool arrow = dx || dy;
        if (arrow) {
            const ImVec2 tip(cx + dx * a, cy + dy * a), l(cx - dx * a * 0.6f - dy * a, cy - dy * a * 0.6f + dx * a), r(cx - dx * a * 0.6f + dy * a, cy - dy * a * 0.6f - dx * a);
            dl->AddTriangleFilled(tip, l, r, blue);
        }
        dl->AddText(f, 15 * k, ImVec2(arrow ? x + 44 * k : x + 14 * k, ty), dim, keys[i].what);
    }
}

static void DrawLabScreen(float sw, float sh) {
    const LabInput in = LabReadInput(sw, sh);
    if (g_pl.edit) { DrawLayoutEditor(sw, sh, in); return; }
    const int n = kGmN;

    const LabGeo g = LabGeometry(sw, sh, n);
    const float k = g.k;
    ImFont* f = g_menuFont ? g_menuFont : ImGui::GetFont();

    // ---- input
    static Repeat rUp, rDn, rLf, rRt;
    static bool pOk = false, pBack = false, pDef = false;
    if (g_labFresh) { rUp.prev = in.up; rDn.prev = in.dn; rLf.prev = in.lf; rRt.prev = in.rt; pOk = in.ok; pBack = in.back; pDef = in.def; g_labFresh = false; }   // ignore what was held when it opened
    int& sel = g_ui.labSel;
    if (sel < 0 || sel >= n) sel = 0;
    if (Fire(in.up, rUp)) sel = (sel + n - 1) % n;
    if (Fire(in.dn, rDn)) sel = (sel + 1) % n;
    const int hover = LabHover(g, in, n);
    if (hover >= 0 && in.moved) sel = hover;
    const bool action = kGm[sel].kind == GmKind::Action;
    if (!action && Fire(in.lf, rLf)) GmChange(sel, -1);
    if (!action && Fire(in.rt, rRt)) GmChange(sel, +1);
    if (action) { rLf.prev = in.lf; rRt.prev = in.rt; }
    const bool okF = in.ok && !pOk, backF = in.back && !pBack, defF = in.def && !pDef;
    pOk = in.ok; pBack = in.back; pDef = in.def;
    if (hover >= 0 && in.click) {
        sel = hover;
        if (kGm[hover].kind == GmKind::Action) GmChange(hover, 0);
        else GmChange(hover, in.mp.x >= g.labelRight && in.mp.x < (g.axL + g.valueMid) * 0.5f ? -1 : +1);   // left end of the value: one step back
        if (g_pl.edit || !g_ui.labScreen) return;
    } else if (hover >= 0 && in.wheel != 0 && kGm[hover].kind != GmKind::Action) {
        GmChange(hover, in.wheel > 0 ? +1 : -1);
    }
    if (defF) LabDefaults();
    if (okF && action) { GmChange(sel, 0); if (g_pl.edit) return; }
    else if (okF) { LabClose(true); return; }
    if (backF) { LabClose(false); return; }

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    LabFrame(dl, f, g, "FRAME LAB");
    for (int i = 0; i < n; ++i) {
        std::string v = GmValue(kGm[i].id);
        if (kGm[i].id == GmPanelSize) { char b[16]; snprintf(b, sizeof(b), "%d%%", (int)std::lround(g_ui.hudScale * 100)); v = b; }
        const bool fixed = GmFixed(kGm[i].id);
        if (fixed && kGm[i].id != GmPanelView) v = "FITS THE HUD";
        LabRow(dl, f, g, i, kGm[i].label, v.c_str(), i == sel, kGm[i].kind != GmKind::Action && !fixed, fixed ? IM_COL32(92, 100, 108, 255) : 0);
    }
    if (kGm[sel].id == GmResetKeys) LabResetKeys(dl, f, g, sel);
    if (g_ui.panelStyle == 3 && g_ui.showMeter) hudf::DrawLegendList(dl, sw, sh, HudFonts());
    // ---- button prompts under the panel (clickable)
    {
        const char* aText = action ? "SELECT" : "ACCEPT";
        float w = PromptWidth(f, k, glyph::Button::A, aText) + PromptWidth(f, k, glyph::Button::B, "CANCEL") + PromptWidth(f, k, glyph::Button::Y, "DEFAULT") - 20 * k;
        ImVec2 p((sw - w) * 0.5f, g.y0 + g.H + 16 * k);
        ImVec2 a0, a1, b0, b1, d0, d1;
        PadPrompt(dl, f, k, p, glyph::Button::A, aText, &a0, &a1);
        PadPrompt(dl, f, k, p, glyph::Button::B, "CANCEL", &b0, &b1);
        PadPrompt(dl, f, k, p, glyph::Button::Y, "DEFAULT", &d0, &d1);
        if (in.click && hover < 0) {
            if (In(in.mp, a0, a1)) { if (action) GmChange(sel, 0); else LabClose(true); }
            else if (In(in.mp, b0, b1)) LabClose(false);
            else if (In(in.mp, d0, d1)) LabDefaults();
        }
    }
}

// ---- CHANGE CHARACTERS and CHANGE STAGE (pause menu > PLAYER SELECT): the names in the look of the game's option panels
static struct { bool open = false, fresh = false; ULONGLONG heldAt = 0; pick::Picker p; } g_pick;
static const ImU32 kP1Col = IM_COL32(110, 190, 250, 255), kP2Col = IM_COL32(240, 116, 98, 255);

static void PickOpen(bool stage) {
    psel::Locks(g_pick.p.lockedChar, g_pick.p.hiddenChar, g_pick.p.lockedStage);
    const int p1 = pick::CharIndex(ql::CharName(0)), p2 = pick::CharIndex(ql::CharName(1)), st = pick::StageIndex(ql::StageName());
    if (stage) g_pick.p.OpenStages(p1, p2, st); else g_pick.p.OpenChars(p1, p2, st);
    g_pick.open = g_pick.fresh = true;
    g_ui.gameMenu = true;
    Log("pick: %s opened (%s, %s, %s)", stage ? "stages" : "characters", ql::CharName(0).c_str(), ql::CharName(1).c_str(), ql::StageName().c_str());
}
static void PickClose() { g_pick.open = false; g_ui.gameMenu = false; }
static void PickAccept(bool stageToo) {
    pick::Picker& p = g_pick.p;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (p.Accept(stageToo, (uint32_t)(t.QuadPart ^ (t.QuadPart >> 16))) != pick::Result::Load) return;
    ql::Request r;
    if (p.chosen[0] >= 0) r.p1 = pick::kChars[p.chosen[0]].id;
    if (p.chosen[1] >= 0) r.p2 = pick::kChars[p.chosen[1]].id;
    if (p.chosen[2] >= 0) r.stage = pick::kStages[p.chosen[2]].id;
    PickClose();
    if (!ql::Start(r)) Log("pick: the fight cannot be loaded now");
}
static void DrawPickScreen(float sw, float sh) {
    const LabInput in = LabReadInput(sw, sh);
    pick::Picker& p = g_pick.p;
    ImFont* f = g_menuFont ? g_menuFont : ImGui::GetFont();
    static Repeat rUp, rDn, rLf, rRt;
    static bool pOk = false, pBack = false, pAlt = false;
    if (g_pick.fresh) { rUp.prev = in.up; rDn.prev = in.dn; rLf.prev = in.lf; rRt.prev = in.rt; pOk = in.ok; pBack = in.back; pAlt = in.alt; g_pick.fresh = false; g_pick.heldAt = GetTickCount64(); }

    auto layout = [&](LabGeo& g, int& rows, float& cellW) {
        rows = (p.Count() + p.Cols() - 1) / p.Cols();
        g = LabGeometry(sw, sh, rows + 1);                         // one line more: who fights whom
        if (p.Cols() > 1) { g.W = 880 * g.k; g.x0 = (sw - g.W) * 0.5f; }
        cellW = g.W / p.Cols();
    };
    LabGeo g; int rows; float cellW;
    layout(g, rows, cellW);
    const float top = g.rowsY + g.rowH;                            // of the first row of names

    // ---- input
    if (Fire(in.up, rUp)) p.Move(0, -1);
    if (Fire(in.dn, rDn)) p.Move(0, +1);
    if (Fire(in.lf, rLf)) p.Move(-1, 0);
    if (Fire(in.rt, rRt)) p.Move(+1, 0);
    int hover = -1;
    if (in.mouse && in.mp.x >= g.x0 && in.mp.x < g.x0 + g.W && in.mp.y >= top) {
        const int c = (int)((in.mp.y - top) / g.rowH) * p.Cols() + (int)((in.mp.x - g.x0) / cellW);
        if (c < p.Count() && in.mp.y < top + rows * g.rowH) hover = c;
    }
    if (hover >= 0 && (in.moved || in.click)) p.Set(hover);
    if (g_pick.heldAt) {   // the press that opened the screen counts until the buttons have been up for a moment
        const ULONGLONG t = GetTickCount64();
        if (in.ok || in.back || in.alt) g_pick.heldAt = t;
        else if (t - g_pick.heldAt >= 80) g_pick.heldAt = 0;
        pOk = pBack = pAlt = true;
    }
    const bool okF = in.ok && !pOk, backF = in.back && !pBack, altF = in.alt && !pAlt;
    pOk = in.ok; pBack = in.back; pAlt = in.alt;
    auto back = [&] { if (p.Back() == pick::Result::Close) PickClose(); };
    if (okF || (hover >= 0 && in.click)) PickAccept(false);
    else if (altF && p.step == pick::Step::P2) PickAccept(true);
    else if (backF) back();
    if (!g_pick.open) return;
    layout(g, rows, cellW);
    const float y0 = g.rowsY + g.rowH, k = g.k;

    // ---- the panel
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const bool stage = p.step == pick::Step::Stage;
    LabFrame(dl, f, g, stage ? "CHANGE STAGE" : p.step == pick::Step::P1 ? "CHANGE CHARACTERS  -  PLAYER 1" : "CHANGE CHARACTERS  -  PLAYER 2");
    auto text = [&](float fs, float x, float y, ImU32 c, const char* s) { dl->AddText(f, fs, ImVec2(x, y), c, s); };
    auto width = [&](float fs, const char* s) { return f->CalcTextSizeA(fs, FLT_MAX, 0, s).x; };
    {   // P1  VS  P2, as they will be
        auto who = [&](int i) { const int c = (int)p.step == i && !p.Locked(p.cur) ? p.cur : p.chosen[i] >= 0 ? p.chosen[i] : p.now[i]; return c < 0 ? "?" : pick::kChars[c].name; };
        const float fs = 18 * k, mid = sw * 0.5f, ty = g.rowsY + (g.rowH - fs) * 0.5f - 4 * k, vs = width(fs, "VS");
        const ImU32 dim = IM_COL32(120, 128, 136, 255);
        text(fs, mid - vs * 0.5f, ty, dim, "VS");
        text(fs, mid - vs * 0.5f - 16 * k - width(fs, who(0)), ty, !stage && p.step != pick::Step::P1 ? dim : kP1Col, who(0));
        text(fs, mid + vs * 0.5f + 16 * k, ty, !stage && p.step != pick::Step::P2 ? dim : kP2Col, who(1));
        dl->AddLine(ImVec2(g.x0 + 24 * k, y0 - 3 * k), ImVec2(g.x0 + g.W - 24 * k, y0 - 3 * k), IM_COL32(52, 72, 90, 255), 1.f);
    }
    for (int i = 0; i < p.Count(); ++i) {
        const float x = g.x0 + (i % p.Cols()) * cellW, y = y0 + (i / p.Cols()) * g.rowH;
        const bool sel = i == p.cur, locked = p.Locked(i);
        const char* name = !stage ? pick::kChars[i].name : i < pick::kStageCount ? pick::kStages[i].name : "RANDOM";
        if (!stage && p.hiddenChar[i] && i != p.now[(int)p.step]) name = "-";
        if (sel) {
            const ImU32 c0 = IM_COL32(120, 140, 160, 0), c1 = IM_COL32(120, 140, 160, 96);
            dl->AddRectFilledMultiColor(ImVec2(x, y), ImVec2(x + cellW * 0.5f, y + g.rowH), c0, c1, c1, c0);
            dl->AddRectFilledMultiColor(ImVec2(x + cellW * 0.5f, y), ImVec2(x + cellW, y + g.rowH), c1, c0, c0, c1);
        }
        const float fs = g.fs, ty = y + (g.rowH - fs) * 0.5f, w = width(fs, name);
        const ImU32 c = locked ? IM_COL32(70, 76, 82, 255) : sel ? IM_COL32(240, 244, 248, 255) : IM_COL32(150, 158, 166, 255);
        const float tx = x + (cellW - w) * 0.5f;
        text(fs, tx, ty, c, name);
        float ax = tx + w + 7 * k;                                 // small tags: who is in the fight now
        auto tag = [&](const char* t, ImU32 tc) { const float ts = 12 * k; text(ts, ax, ty + 1 * k, tc, t); ax += width(ts, t) + 5 * k; };
        if (!stage && i == p.now[0]) tag("P1", kP1Col);
        if (!stage && i == p.now[1]) tag("P2", kP2Col);
        if (stage && i == p.now[2]) tag("NOW", kP1Col);
        if (locked && !p.hiddenChar[stage ? 0 : i]) tag("LOCKED", IM_COL32(92, 98, 104, 255));
    }
    // ---- button prompts under the panel (clickable)
    const bool alt = p.step == pick::Step::P2;
    const float w = PromptWidth(f, k, glyph::Button::A, "SELECT") + (alt ? PromptWidth(f, k, glyph::Button::X, "SELECT + STAGE") : 0) + PromptWidth(f, k, glyph::Button::B, "BACK") - 20 * k;
    ImVec2 at((sw - w) * 0.5f, g.y0 + g.H + 16 * k), a0, a1, x0, x1, b0, b1;
    PadPrompt(dl, f, k, at, glyph::Button::A, "SELECT", &a0, &a1);
    if (alt) PadPrompt(dl, f, k, at, glyph::Button::X, "SELECT + STAGE", &x0, &x1);
    PadPrompt(dl, f, k, at, glyph::Button::B, "BACK", &b0, &b1);
    if (in.click && hover < 0) {
        if (In(in.mp, a0, a1)) PickAccept(false);
        else if (alt && In(in.mp, x0, x1)) PickAccept(true);
        else if (In(in.mp, b0, b1)) back();
    }
}

void UiDraw(float sw, float sh) {
    trace::Poll();
    if (ij2::Ready()) ij2::PollStep();
    mem::EvalCtx ctx;
    if (!g_cfg.demo) {
        if (g_cfg.p1) ctx.p1 = g_cfg.p1->Eval(ctx);
        if (g_cfg.p2) ctx.p2 = g_cfg.p2->Eval(ctx);
    }
    ij2::Snapshot snap;
    bool haveIJ2 = ij2::Ready();
    if (haveIJ2) snap = ij2::GetSnapshot();
    if (!(haveIJ2 && CameraFromIJ2(g_cam, snap, sw, sh))) CameraUpdate(g_cam, ctx, sw, sh);

    bool hideForPause = haveIJ2 && ij2::GamePaused();   // pause menu open: keep the menu readable
    // in a fight = both fighters exist and the match clock is running (or deliberately stopped: pause menu /
    // freeze). Main menu, character select, loading and intros show nothing.
    bool inFight = false;
    {
        static uint64_t lastFrame = 0;
        static ULONGLONG lastAdvance = 0;
        ULONGLONG now = GetTickCount64();
        // practice mode and match replays only: anywhere else (versus, online, story, towers ...) the overlay stays off
        const bool practice = haveIJ2 && snap.gameMode == "practice_mode", replay = haveIJ2 && rp::Playing();
        {
            static std::string lastMode = "?";
            if (haveIJ2 && snap.gameMode != lastMode) { lastMode = snap.gameMode; Log("ui: game mode '%s'", lastMode.c_str()); }
        }
        ibuf::SetAllowed(practice);
        // test scripts may also drive menus (character select between practice sessions) and replays: no fight is running
        // there. Any other fight outside practice mode stays locked.
        ibuf::SetBotMenus(haveIJ2 && (replay || rp::MatchDecided() || !(snap.p[0].valid && snap.p[1].valid)));   // decided: the menu after a replay
        g_game.locked = haveIJ2 && !practice && !replay && !g_cfg.demo;
        if (g_game.locked) g_game.lockReason = "Overlay off: practice mode and replays only (" + (snap.gameMode.empty() ? std::string("menus") : snap.gameMode) + ")";
        bool both = practice && snap.p[0].valid && snap.p[1].valid;
        pm::Tick(both, hideForPause, !psel::InSubmenu());   // FRAME LAB row in the practice pause menu
        revn::Tick(both);               // basic attacks as REVERSAL ATTACK choices
        drec::Tick(both, snap.p[0].charName, snap.p[1].charName, g_game.meter, g_game.logicalFrame);   // dummy recordings
        ql::Tick(both, hideForPause);
        rkeys::Tick(both);
        aiopt::Tick(both);              // their rows in AI OPTIONS
        if (aiopt::TakeSave()) OptionsSave();
        const bool fight = both || (replay && snap.p[0].valid && snap.p[1].valid);
        if (fight && snap.frame != lastFrame) { lastFrame = snap.frame; lastAdvance = now; }
        if (!fight) lastAdvance = 0;
        inFight = fight && (hideForPause || ij2::Frozen() || (lastAdvance && now - lastAdvance < 1500));
        static int logged = -1;
        if ((int)inFight != logged) {
            logged = inFight;
            Log("ui: in fight %d (P1 %d P2 %d, paused %d, frame %llu)", (int)inFight, haveIJ2 && snap.p[0].valid, haveIJ2 && snap.p[1].valid,
                (int)hideForPause, (unsigned long long)snap.frame);
        }
    }
    {
        // diagnostics: log pause-flag candidates and camera changes
        static int lastP[3] = {-1, -1, -1};
        static uintptr_t lastCam = 0;
        uintptr_t gi = haveIJ2 ? ij2::GameInfo() : 0;
        if (gi) {
            int v[3] = {mem::ReadOr<int>(gi + 0x10, 0), mem::ReadOr<int>(gi + 0x14, 0), mem::ReadOr<int>(gi + 0x148, 0)};
            if (v[0] != lastP[0] || v[1] != lastP[1] || v[2] != lastP[2]) {
                Log("pauseflags GI+10 %d GI+14 %X GI+148 %d (P1 %X P2 %X)", v[0], v[1], v[2], snap.p[0].stateFlags, snap.p[1].stateFlags);
                for (int i = 0; i < 3; ++i) lastP[i] = v[i];
            }
        }
        if (haveIJ2 && snap.camPtr != lastCam) { Log("camera object %llX -> %llX", (unsigned long long)lastCam, (unsigned long long)snap.camPtr); lastCam = snap.camPtr; }
    }
    if (!g_game.locked && (!hideForPause || g_ui.labScreen) && (inFight || g_cfg.demo)) {   // paused: only as a preview behind the options screen
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        if (g_ui.showBoxes)
            BoxesDraw(bg, g_cam, ctx, g_ui.showHurt, g_ui.showHit, g_ui.showThrow, g_ui.showPush, g_ui.showOther, g_ui.fill);
        if (g_ui.showMarkers) DrawPlayerMarkers(bg, g_cam);
        if (haveIJ2 && g_ui.showBones) DrawBones(bg, g_cam, snap, g_ui.boneRadius, g_ui.boneLabels);
        const int hurtV0 = bg->VtxBuffer.Size;   // vertex ranges: hurtboxes, then hitboxes (strike + shaped / projectiles)
        if (haveIJ2 && g_ui.showHurtPts && g_ui.showBoxes) DrawHurt(bg, g_cam, snap, g_ui.zeroRadius, g_ui.fill, g_ui.hurtLabels);
        const int hitV0 = bg->VtxBuffer.Size;
        if (haveIJ2 && g_ui.showStrike && g_ui.showBoxes) DrawStrike(bg, g_cam, snap, g_ui.strikeLinger, g_ui.fill);
        if (haveIJ2 && g_ui.showShapes && g_ui.showBoxes) DrawShapes(bg, g_cam, snap, g_ui.shapesInactive, g_ui.fill);
        const int hitV1 = bg->VtxBuffer.Size;
        auto scaleAlpha = [&](int v0, int v1, float a) {
            if (a > 0.999f && a < 1.001f) return;
            if (a < 0.05f) a = 0.05f;
            for (int i = v0; i < v1; ++i) {
                ImU32& c = bg->VtxBuffer[i].col;
                float fa = ((c >> IM_COL32_A_SHIFT) & 0xFF) * a + 0.5f;
                ImU32 al = (ImU32)(fa > 255.f ? 255.f : fa);   // above 100%: fills get denser; outlines are already opaque
                c = (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
            }
        };
        scaleAlpha(hurtV0, hitV0, g_ui.hurtAlpha);
        scaleAlpha(hitV0, hitV1, g_ui.hitAlpha);
        if (g_cfg.demo && g_ui.showBoxes) {
            // demo shapes so rendering can be verified with no offsets
            float cx = sw * 0.5f, cy = sh * 0.5f;
            bool active = g_game.p[0].fstate == FState::Active;
            bg->AddCircle(ImVec2(cx - 140, cy), 60, IM_COL32(60, 140, 255, 255), 32, 2.f);
            bg->AddCircleFilled(ImVec2(cx - 140, cy), 60, IM_COL32(60, 140, 255, 70), 32);
            bg->AddCircle(ImVec2(cx + 140, cy), 60, IM_COL32(60, 140, 255, 255), 32, 2.f);
            bg->AddCircleFilled(ImVec2(cx + 140, cy), 60, IM_COL32(60, 140, 255, 70), 32);
            if (active) {
                bg->AddCircleFilled(ImVec2(cx - 30, cy - 10), 30, IM_COL32(255, 48, 48, 110), 24);
                bg->AddCircle(ImVec2(cx - 30, cy - 10), 30, IM_COL32(255, 48, 48, 255), 24, 2.f);
            }
        }
        {
            static uint32_t seen = 0;
            if (g_game.adv.seq != seen) { seen = g_game.adv.seq; if (g_ui.hitText) hittext::Advantage(g_game.adv.attacker, g_game.adv.value, g_game.adv.kd); }
        }
        g_pl.have = false;
        if (g_ui.showMeter || g_pl.edit) DrawMeterPanel(sw, sh);   // the layout editor always shows the panel it edits
    }
    {
        // which menus are open survives a hot reload (kept in the process environment)
        static bool restored = false;
        static int saved = -1;
        if (!restored) {
            restored = true;
            char b[8] = "";
            if (GetEnvironmentVariableA("IJ2FL_MENUS", b, sizeof(b)) && b[0]) {
                int v = atoi(b);
                g_ui.menuOpen = (v & 1) != 0;
                saved = v;
            }
        }
        int cur = g_ui.menuOpen ? 1 : 0;
        if (cur != saved) { saved = cur; char b[8]; snprintf(b, sizeof(b), "%d", cur); SetEnvironmentVariableA("IJ2FL_MENUS", b); }
    }
    {
        // the FRAME LAB row of the pause menu: pad A, Enter or a mouse click on it opens the options screen
        static bool prevA = false, prevL = false;
        static ULONGLONG lastClick = 0;
        uint16_t pb = 0; int16_t lx = 0, ly = 0;
        ibuf::RealPad(pb, lx, ly);
        DWORD fgPid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
        const bool focused = fgPid == GetCurrentProcessId();
        const bool enter = focused && (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
        bool lmb = focused && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (lmb) {   // only clicks on the menu's side of the screen count (the game keeps a row lit after the mouse has left it)
            POINT mp{};
            HWND fgw = GetForegroundWindow();
            if (GetCursorPos(&mp) && ScreenToClient(fgw, &mp) && mp.x > (LONG)(sw * 0.45f)) lmb = false;
        }
        const bool a = gin::Available() ? (gin::Held() & gin::kA) != 0 : (pb & 0x1000) != 0 || enter;
        const ULONGLONG nowT = GetTickCount64();
        if (lmb && !prevL) lastClick = nowT;
        static bool wasOn = false;
        if (pm::TakeStarted() && inFight && hideForPause && !g_ui.gameMenu) { LabOpen(); Log("pausemenu: options screen opened"); }
        const bool on = !pm::HasSignal() && inFight && hideForPause && !g_ui.gameMenu && pm::RowHighlighted();
        // the game moves its cursor to the row under the mouse; a click counts whether that happened before or with it
        const bool clicked = on && ((lmb && !prevL) || (!wasOn && nowT - lastClick < 300));
        if (on != wasOn) { wasOn = on; if (g_cfg.verboseLog) Log("pausemenu: cursor %s FRAME LAB", on ? "on" : "off"); }
        if (on && ((a && !prevA) || clicked)) { LabOpen(); Log("pausemenu: options screen opened (%s)", clicked ? "mouse" : "button"); }
        prevA = a; prevL = lmb;
        const psel::Open open = psel::TakeOpen();
        if (open != psel::Open::None && inFight && hideForPause && !g_ui.gameMenu) PickOpen(open == psel::Open::Stage);
        if (g_pick.open && (!inFight || !hideForPause)) g_pick.open = false;
        if (!g_ui.labScreen && !g_pick.open) g_ui.gameMenu = false;
        if (!g_ui.gameMenu) { g_ui.labScreen = false; g_pl.edit = false; g_pick.open = false; }
    }
    if (g_ui.gameMenu) g_kbHold = true;
    else if (g_kbHold) {
        bool any = false;
        for (int vk : {VK_RETURN, VK_ESCAPE, VK_SPACE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, (int)'Y'}) any = any || (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (!any) g_kbHold = false;
    }
    if (gin::Available()) { gin::SetCapture(g_ui.gameMenu); gin::SetMenuKeys(g_ui.gameMenu); }   // the game goes on reading the devices, so its button prompts and ours stay right
    else { ibuf::SetCapture(g_ui.gameMenu); dib::SetBlock(g_ui.gameMenu || g_kbHold); }
    bool hideMenus = shot::HidingMenus();   // a screenshot is being taken: only the overlay itself
    if (g_ui.gameMenu && !hideMenus) { if (g_pick.open) DrawPickScreen(sw, sh); else DrawLabScreen(sw, sh); }
    if (g_ui.menuOpen && !hideMenus) DrawMenu();
    {
        // once per game session: tell new users where the menu is
        static ULONGLONG hintUntil = 0;
        static bool hinted = false;
        if (!hinted && inFight) {
            hinted = true;
            char b[4] = "";
            if (!GetEnvironmentVariableA("IJ2FL_HINTED", b, sizeof(b))) { hintUntil = GetTickCount64() + 7000; SetEnvironmentVariableA("IJ2FL_HINTED", "1"); }
        }
        if (!hideMenus && !g_ui.gameMenu && GetTickCount64() < hintUntil && shot::Status().empty() && drec::GetView().kind == drec::View::Kind::None) {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            ImFont* f = g_uiFont ? g_uiFont : ImGui::GetFont();
            float k = sh / 1440.f, fs = 26 * k;
            const char* t = pm::RowUnavailable() ? "IJ2 FRAME LAB  -  press F2 for the options" : "IJ2 FRAME LAB  -  options: pause menu > FRAME LAB";
            ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, t);
            ImVec2 p(sw * 0.5f - ts.x * 0.5f, 60 * k);
            fg->AddRectFilled(ImVec2(p.x - 18 * k, p.y - 10 * k), ImVec2(p.x + ts.x + 18 * k, p.y + ts.y + 10 * k), IM_COL32(12, 20, 30, 220));
            fg->AddRect(ImVec2(p.x - 18 * k, p.y - 10 * k), ImVec2(p.x + ts.x + 18 * k, p.y + ts.y + 10 * k), IM_COL32(64, 200, 236, 200), 0, 0, 1.5f * k);
            fg->AddText(f, fs, p, IM_COL32(235, 242, 248, 255), t);
        }
    }
    if (!hideMenus) {
        std::string st = shot::Status();
        if (inFight && !hideForPause && rp::Playing()) recui::DrawTakeover(ImGui::GetBackgroundDrawList(), sw, sh, rp::GetView(), HudFonts());
        else if (inFight && !hideForPause) recui::DrawBox(ImGui::GetBackgroundDrawList(), sw, sh, drec::GetView(), HudFonts());   // recording the dummy / random playback
        if (!st.empty()) {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            ImFont* f = g_uiFont ? g_uiFont : ImGui::GetFont();
            float k = sh / 1440.f, fs = 26 * k;
            ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, st.c_str());
            ImVec2 p(sw * 0.5f - ts.x * 0.5f, 60 * k);
            fg->AddRectFilled(ImVec2(p.x - 18 * k, p.y - 10 * k), ImVec2(p.x + ts.x + 18 * k, p.y + ts.y + 10 * k), IM_COL32(12, 20, 30, 220));
            fg->AddRect(ImVec2(p.x - 18 * k, p.y - 10 * k), ImVec2(p.x + ts.x + 18 * k, p.y + ts.y + 10 * k), IM_COL32(64, 200, 236, 200), 0, 0, 1.5f * k);
            fg->AddText(f, fs, p, IM_COL32(235, 242, 248, 255), st.c_str());
        }
    }
    if (g_ui.showExplorer && g_ui.menuOpen && !hideMenus) DrawExplorer();
    if (g_ui.showWatches && g_ui.menuOpen && !hideMenus) DrawWatches();
    if (g_ui.showCollList && g_ui.menuOpen && !hideMenus) DrawCollList();
}
