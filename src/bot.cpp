#include "quickload.h"
#include "dummyrec.h"
#include "bot.h"
#include "replay.h"
#include "revnorm.h"
#include "config.h"
#include "memory.h"
#include "buffer.h"
#include "movelist.h"
#include "ij2.h"
#include "screenshot.h"
#include "log.h"
#include "ui.h"
#include <windows.h>
#include <xinput.h>
#include <atomic>
#include <mutex>
#include <deque>
#include <map>
#include <vector>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <cmath>
#include <cstring>

/*  Command file (one command per line, '#' comments):
      pad <frames> <input>   hold an input for N simulation frames.  <input> = numpad direction relative to
                             P1's facing (1-9, 5 = neutral, 6 = forward, 4 = back, 2 = down) optionally joined
                             with buttons by '+': A B X Y LB RB LT RT BACK START.  e.g.  pad 2 2   pad 3 3+X   pad 2 X
      wait <frames>          neutral for N frames
      waitfree [max]         neutral until both fighters are free (state 0) for 10 frames (default max 600)
      mark <text>            write a marker line into IJ2FrameLab.log
      reload                 hot-reload the mod
      stop                   abort the running script
    A new file replaces the running script. The file is deleted once read.                                   */

bool GameReallyInFront();   // dllmain.cpp

namespace bot {

struct Step { enum K { Pad, Wait, WaitFree, Mark, Reload, Dump, RPad, RWait, Rec, Find, Geo, Peek, Names, PtrScan, Sweep, Require, Scan, Poke, Shot, DRec, Freeze, RKey, RClick, QL, Replay } k; int frames = 0; int dir = 5; uint16_t buttons = 0; std::string text; };

static std::mutex g_mtx;
static std::deque<Step> g_steps;
static std::atomic<bool> g_active{false};
static std::atomic<uint16_t> g_out{0};
static int g_left = 0;          // frames left in the current step
static int g_freeRun = 0;
static bool g_stepStarted = false;
static ULONGLONG g_clickAt = 0;
static std::string g_status = "idle";
static bool g_facingRight = true;

static bool SendKey(int vk, bool down) {
    if (down && !GameReallyInFront()) { Log("bot: key %02X refused: the game window is not in front", vk); return false; }
    INPUT in{}; in.type = INPUT_KEYBOARD;
    in.ki.wVk = (WORD)vk; in.ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (vk >= VK_PRIOR && vk <= VK_DOWN) in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    if (!down) in.ki.dwFlags |= KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(INPUT));
    return true;
}
static bool MoveMouse(int x, int y) {   // in the game window, sent as the mouse driver would report it
    if (!GameReallyInFront()) { Log("bot: mouse refused: the game window is not in front"); return false; }
    POINT sp{x, y};
    ClientToScreen(GetForegroundWindow(), &sp);
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN), vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT in{}; in.type = INPUT_MOUSE; in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    in.mi.dx = (LONG)(((sp.x - vx) * 65535LL + (vw - 1) / 2) / (vw - 1)); in.mi.dy = (LONG)(((sp.y - vy) * 65535LL + (vh - 1) / 2) / (vh - 1));
    SendInput(1, &in, sizeof(in));
    return true;
}
static void MouseButton(bool down) { INPUT in{}; in.type = INPUT_MOUSE; in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; SendInput(1, &in, sizeof(in)); }

static uint16_t ButtonBit(const std::string& t) {
    if (t == "A") return XINPUT_GAMEPAD_A;
    if (t == "B") return XINPUT_GAMEPAD_B;
    if (t == "X") return XINPUT_GAMEPAD_X;
    if (t == "Y") return XINPUT_GAMEPAD_Y;
    if (t == "LB") return XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (t == "RB") return XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (t == "BACK") return XINPUT_GAMEPAD_BACK;
    if (t == "START") return XINPUT_GAMEPAD_START;
    if (t == "UP") return XINPUT_GAMEPAD_DPAD_UP;       // as on the screen; the digits are relative to P1's facing
    if (t == "DOWN") return XINPUT_GAMEPAD_DPAD_DOWN;
    if (t == "LEFT") return XINPUT_GAMEPAD_DPAD_LEFT;
    if (t == "RIGHT") return XINPUT_GAMEPAD_DPAD_RIGHT;
    if (t == "L3") return XINPUT_GAMEPAD_LEFT_THUMB;
    if (t == "R3") return XINPUT_GAMEPAD_RIGHT_THUMB;
    if (t == "LT") return 0x0400;   // triggers are analog - flagged in unused bits, applied in Override
    if (t == "RT") return 0x0800;
    return 0;
}

static bool ParseInput(const std::string& s, int& dir, uint16_t& btn) {
    dir = 5; btn = 0;
    std::stringstream ss(s);
    std::string tok;
    while (std::getline(ss, tok, '+')) {
        if (tok.size() == 1 && tok[0] >= '1' && tok[0] <= '9') { dir = tok[0] - '0'; continue; }
        uint16_t b = ButtonBit(tok);
        if (!b) return false;
        btn |= b;
    }
    return true;
}

static std::string g_dir;
// RE helper: write the game's writable module memory + GameInfo to IJ2FrameLab_dump_<label>.bin
// format: repeated { uint64 address, uint64 size, bytes }
static void DumpMemory(const std::string& label) {
    std::string path = g_dir + "IJ2FrameLab_dump_" + label + ".bin";
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    auto put = [&](uintptr_t a, size_t n) {
        std::vector<uint8_t> b(n);
        SIZE_T got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), (void*)a, b.data(), n, &got) || got != n) return;
        uint64_t h[2] = {a, n};
        fwrite(h, 8, 2, f);
        fwrite(b.data(), 1, n, f);
    };
    uintptr_t base = ij2::Base();
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = base;
    size_t total = 0;
    while (VirtualQuery((void*)a, &mbi, sizeof(mbi)) && (uintptr_t)mbi.AllocationBase == base) {
        if (mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY))) { put(a, mbi.RegionSize); total += mbi.RegionSize; }
        a += mbi.RegionSize;
    }
    uintptr_t gi = ij2::GameInfo();
    if (gi) put(gi, 0x4000);
    fclose(f);
    Log("bot: dump '%s' written (%zu KB module data, GameInfo %llX)", label.c_str(), total / 1024, (unsigned long long)gi);
}

// RE helper: search all readable private/image memory for a value sequence; log up to 200 hits
static void FindSeq(const std::string& spec) {
    std::stringstream ss(spec);
    std::string type;
    ss >> type;
    std::vector<uint8_t> pat;
    double v;
    while (ss >> v) {
        if (type == "f32") { float f = (float)v; uint8_t b[4]; memcpy(b, &f, 4); pat.insert(pat.end(), b, b + 4); }
        else if (type == "i16") { int16_t x = (int16_t)v; uint8_t b[2]; memcpy(b, &x, 2); pat.insert(pat.end(), b, b + 2); }
        else if (type == "i8") { pat.push_back((uint8_t)(int8_t)v); }
        else { int32_t x = (int32_t)v; uint8_t b[4]; memcpy(b, &x, 4); pat.insert(pat.end(), b, b + 4); }
    }
    if (pat.empty()) return;
    std::string out = g_dir + "IJ2FrameLab_find.txt";
    FILE* f = fopen(out.c_str(), "a");
    if (f) fprintf(f, "== find %s\n", spec.c_str());
    int hits = 0;
    uintptr_t base = ij2::Base();
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = 0x10000;
    std::vector<uint8_t> buf;
    while (a < 0x7FFFFFFF0000ull && VirtualQuery((void*)a, &mbi, sizeof(mbi))) {
        uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        bool ok = mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                  (mbi.Protect & (PAGE_READWRITE | PAGE_READONLY | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_READ)) &&
                  mbi.RegionSize < (512u << 20);
        if (ok) {
            buf.resize(mbi.RegionSize);
            SIZE_T got = 0;
            if (ReadProcessMemory(GetCurrentProcess(), mbi.BaseAddress, buf.data(), mbi.RegionSize, &got) && got > pat.size()) {
                for (size_t i = 0; i + pat.size() <= got; i += (type == "i8" ? 1 : 2)) {
                    if (buf[i] == pat[0] && memcmp(&buf[i], pat.data(), pat.size()) == 0) {
                        uintptr_t at = (uintptr_t)mbi.BaseAddress + i;
                        if (f) {
                            fprintf(f, "%llX %s", (unsigned long long)at, (at >= base && at < base + 0x10000000) ? "module" : "heap");
                            // context: 64 bytes before, 64 after as int32
                            int32_t ctx[48]; size_t s0 = i >= 64 ? i - 64 : 0;
                            if (s0 + sizeof(ctx) <= got) { memcpy(ctx, &buf[s0], sizeof(ctx)); fprintf(f, "  ctx:"); for (int k = 0; k < 48; ++k) fprintf(f, " %d", ctx[k]); }
                            fprintf(f, "\n");
                        }
                        if (++hits >= 200) break;
                    }
                }
            }
        }
        if (hits >= 200) break;
        a = next;
    }
    if (f) { fprintf(f, "== %d hits\n", hits); fclose(f); }
    Log("bot: find '%s' -> %d hits", spec.c_str(), hits);
}

void PollCommandFile(const std::string& dir) {
    g_dir = dir;
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 250;
    std::string path = dir + "IJ2FrameLab_cmd.txt";
    std::ifstream f(path);
    if (!f) return;
    std::deque<Step> steps;
    std::string line;
    int ln = 0;
    while (std::getline(f, line)) {
        ++ln;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t h = line.find('#');
        std::string body = h == std::string::npos ? line : line.substr(0, h);
        std::stringstream ss(body);
        std::string cmd;
        if (!(ss >> cmd)) continue;
        Step st{};
        if (cmd == "pad") {
            std::string in;
            ss >> st.frames >> in;
            st.k = Step::Pad;
            if (st.frames <= 0 || !ParseInput(in, st.dir, st.buttons)) { Log("bot: line %d bad pad command '%s'", ln, line.c_str()); continue; }
        } else if (cmd == "wait") { st.k = Step::Wait; ss >> st.frames; }
        else if (cmd == "waitfree") { st.k = Step::WaitFree; st.frames = 600; ss >> st.frames; }
        else if (cmd == "mark") { st.k = Step::Mark; std::getline(ss, st.text); }
        else if (cmd == "drec" && g_cfg.testCommands) { st.k = Step::DRec; std::getline(ss, st.text); }   // dummy recordings, see drec::Command
        else if (cmd == "rp" && g_cfg.testCommands) { st.k = Step::Replay; std::getline(ss, st.text); }   // match replay takeover, see rp::Command
        else if (cmd == "ql" && g_cfg.testCommands) { st.k = Step::QL; std::getline(ss, st.text); }   // ql <stage|-> <p1|-> <p2|->: load the fight again (pause menu open)
        else if (cmd == "freeze" && g_cfg.testCommands) { st.k = Step::Freeze; std::getline(ss, st.text); }   // freeze 0|1, as F5
        else if (cmd == "reload") { st.k = Step::Reload; }
        else if (cmd == "shot") { st.k = Step::Shot; ss >> st.text; }   // screenshot at this point of the script ("screenshot" fires when the script loads)
        else if (cmd == "traceshape") { ij2::ArmShapeTrace(); continue; }
        else if (cmd == "screenshot") { std::string w; ss >> w; shot::Request(w == "menus"); continue; }   // "screenshot menus" keeps the mod's menus in the picture
        else if (cmd == "projdump") { ij2::ArmProjDump(); continue; }
        else if (cmd == "mlscan") { movelist::RequestScan(); continue; }   // rescan the move-list tables now
        else if (cmd == "rpad") {   // real-time press (works while the game is paused): rpad <ms> <input>
            std::string in;
            ss >> st.frames >> in;
            st.k = Step::RPad;
            if (st.frames <= 0 || !ParseInput(in, st.dir, st.buttons)) { Log("bot: line %d bad rpad command", ln); continue; }
        }
        else if (cmd == "rkey" && g_cfg.testCommands) { st.k = Step::RKey; ss >> st.frames >> std::hex >> st.dir >> std::dec; }   // rkey <ms> <vk hex>: a real key, game window in front only
        else if (cmd == "rclick" && g_cfg.testCommands) { st.k = Step::RClick; st.frames = 80; std::getline(ss, st.text); }          // rclick <x> <y>: move the real mouse there and click ("rclick x y -": move only)
        else if (cmd == "rwait") { st.k = Step::RWait; ss >> st.frames; }
        else if (cmd == "sweep") { st.k = Step::Sweep; ss >> st.text; }     // sweep [opponent prefix]: test every move of P1's character
        else if (cmd == "require") { st.k = Step::Require; }                // abort the script unless a practice fight is running
        else if (cmd == "scan") { st.k = Step::Scan; }                      // rescan the move-list tables (in sequence, unlike mlscan)
        else if (cmd == "geo") { st.k = Step::Geo; ss >> st.frames >> st.text; }   // geo <frames> <label>: per-frame geometry log (runs alongside)
        else if (cmd == "rec") { st.k = Step::Rec; ss >> st.frames >> st.text; }   // rec <frames> <label>: start per-frame object recording (runs alongside next steps)
        else if (cmd == "ptrscan") { st.k = Step::PtrScan; std::getline(ss, st.text); }   // ptrscan <lo> <hi> <label>
        else if (cmd == "names") { st.k = Step::Names; std::getline(ss, st.text); }   // names <label>: log string pointers reachable from P1 (sim-frame step)
        else if (cmd == "peek") { st.k = Step::Peek; std::getline(ss, st.text); }   // peek <hexaddr> <bytes> <label>
        else if ((cmd == "poke" || cmd == "pinfo" || cmd == "winmin" || cmd == "winback" || cmd == "mouse" || cmd == "mdown" || cmd == "mup" || cmd == "key" || cmd == "keyup" || cmd == "labtoggle" || cmd == "padslot" || cmd == "padfirst" || cmd == "drec") && !g_cfg.testCommands) { Log("bot: line %d: '%s' is a development command (TestCommands=1 in the ini)", ln, cmd.c_str()); continue; }
        else if (cmd == "poke") { st.k = Step::Poke; std::getline(ss, st.text); }   // RE helper: poke <hexaddr> <hexbytes> (writable heap memory only)
        else if (cmd == "winmin" || cmd == "winback") {   // test helper: send the game window away and bring it back (what alt-tab does)
            static HWND w = nullptr;
            if (cmd == "winmin") {
                HWND fg = GetForegroundWindow(); DWORD pid = 0;
                if (fg) GetWindowThreadProcessId(fg, &pid);
                if (pid == GetCurrentProcessId()) {
                    w = fg;
                    HWND shell = GetShellWindow();
                    BOOL ok = shell ? SetForegroundWindow(shell) : FALSE;
                    Log("bot: focus given to the desktop (%d), in front now %p (game %p)", (int)ok, GetForegroundWindow(), w);
                }
                else Log("bot: winmin: the game window is not in front");
            } else if (w) {
                HWND before = GetForegroundWindow();
                if (IsIconic(w)) ShowWindowAsync(w, SW_RESTORE);
                SwitchToThisWindow(w, TRUE);
                Log("bot: game window brought back (in front before %p, now %p, game %p)", before, GetForegroundWindow(), w);
            }
            continue;
        }
        else if (cmd == "mouse" || cmd == "mdown" || cmd == "mup" || cmd == "key" || cmd == "keyup") {
            // test helpers: the real mouse and keyboard, so only while the game window really is in front
            if (!GameReallyInFront()) { Log("bot: '%s' refused: the game window is not in front", cmd.c_str()); continue; }
            if (cmd == "mouse") { int x = 0, y = 0; ss >> x >> y; MoveMouse(x, y); }      // mouse <x> <y>
            else if (cmd == "key" || cmd == "keyup") { int vk = 0; ss >> std::hex >> vk >> std::dec; SendKey(vk, cmd == "key"); }   // press and hold / release
            else MouseButton(cmd == "mdown");
            Log("bot: %s", line.c_str());
            continue;
        }
        // test helpers for controllers that are not in the first XInput slot: padslot <0-3> moves the first pad (real or
        // scripted) there, padfirst <0|1> makes the mod listen to the first slot only, as 1.1 did
        else if (cmd == "padslot") { unsigned v = 0; ss >> v; ibuf::SetTestSlot(v); Log("bot: first pad now in XInput slot %u", v < 4 ? v : 0); continue; }
        else if (cmd == "padbuffer") { int v = 0; ss >> v; ibuf::SetBotBuffer(v != 0); Log("bot: scripted presses %s the extended buffer", v ? "go through" : "skip"); continue; }
        else if (cmd == "padfirst") { int v = 0; ss >> v; ibuf::SetTestFirstSlotOnly(v != 0); Log("bot: menus listen to %s", v ? "the first slot only" : "all slots"); continue; }
        else if (cmd == "labtoggle") { UiToggleLabScreen(); continue; }   // test helper: what F2 does when the pause-menu row is unavailable
        else if (cmd == "revdbg") { int a = 0; ss >> a; revn::DebugLog(a); continue; }   // test helper
        else if (cmd == "pinfo") { unsigned o = 0, v = 0; ss >> std::hex >> o >> std::dec >> v; revn::DebugSet(o, v); continue; }   // test helper: pinfo <offset hex> <byte>
        else if (cmd == "panelstyle") { int v = 0; ss >> v; g_ui.panelStyle = v < 0 || v > 3 ? 0 : v; continue; }   // test helper: 0 game, 1 advanced, 2 classic, 3 HUD
        else if (cmd == "hittext") { int v = 0; ss >> v; g_ui.hitText = v != 0; continue; }   // test helper
        else if (cmd == "panelview") { int v = 0; ss >> v; g_ui.panelView = v; continue; }   // test helper: 0 P1, 1 P2, 2 both
        else if (cmd == "loclog") { int v = 0; ss >> v; ij2::LocLog(v); continue; }            // log the next N text lookups
        else if (cmd == "find") { st.k = Step::Find; std::getline(ss, st.text); }   // find i32|f32|i16|i8 v1 v2 ... : scan memory for the sequence
        else if (cmd == "dump") { st.k = Step::Dump; ss >> st.text; }
        else if (cmd == "stop") { steps.clear(); break; }
        else { Log("bot: line %d unknown command '%s'", ln, cmd.c_str()); continue; }
        steps.push_back(st);
    }
    f.close();
    DeleteFileA(path.c_str());
    std::lock_guard<std::mutex> l(g_mtx);
    g_steps.swap(steps);
    g_stepStarted = false;
    g_active = !g_steps.empty();
    g_out = 0;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    ibuf::SetVirtualPad(true);
    Log("bot: script loaded (%d steps), game window %s", (int)g_steps.size(),
        pid == GetCurrentProcessId() ? "focused" : "NOT focused (the game ignores pad input while in the background)");
}

// a line in the log, with where the fighters stand along the screen (P1, P2; to the right is more)
static void LogMark(const std::string& text) {
    const ij2::Snapshot sn = ij2::GetSnapshot();
    char at[64] = "";
    if (sn.p[0].valid && sn.p[1].valid && sn.camValid) {
        const float yaw = sn.camRot.yaw * (6.2831853f / 65536.f), rx = -sinf(yaw), ry = cosf(yaw);
        snprintf(at, sizeof(at), " (P1 %.0f, P2 %.0f)", sn.p[0].pos.x * rx + sn.p[0].pos.y * ry, sn.p[1].pos.x * rx + sn.p[1].pos.y * ry);
    }
    Log("mark:%s%s", text.c_str(), at);
}
static uint16_t DirBits(int d) {
    // numpad relative to facing -> d-pad
    bool up = d >= 7, down = d <= 3;
    int h = (d - 1) % 3;   // 0 back-ish(1,4,7) 1 neutral 2 forward
    bool fwd = h == 2, back = h == 0;
    bool right = g_facingRight ? fwd : back;
    bool left = g_facingRight ? back : fwd;
    uint16_t b = 0;
    if (up) b |= XINPUT_GAMEPAD_DPAD_UP;
    if (down) b |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (left) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (right) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    return b;
}


// ---- "sweep": every normal, string, jump attack and (by trying the standard motions) special of P1's
// character, on whiff, on hit and on block. Built from the live move-list table, so it works for whoever is
// loaded. The opponent's AI block mode is switched through the practice pause menu (Y = defaults puts the
// cursor on the first row, which makes the menu deterministic).
static void BuildSweep(const std::string& oppArg, std::deque<Step>& q) {
    // "SU" = hit + block passes; "SU+w" adds the whiff pass (clean recovery), about half as long again
    std::string oppPrefix = oppArg.substr(0, oppArg.find('+'));
    std::string passes = oppArg.find('+') == std::string::npos ? "" : oppArg.substr(oppArg.find('+') + 1);
    auto add = [&](Step::K k, int frames, const char* in, const std::string& text) {
        Step st{}; st.k = k; st.frames = frames; st.text = text;
        if (in) ParseInput(in, st.dir, st.buttons);
        q.push_back(st);
    };
    auto P = [&](int f, const std::string& in) { add(Step::Pad, f, in.c_str(), ""); };
    auto W = [&](int f) { add(Step::Wait, f, nullptr, ""); };
    auto WF = [&](int f) { add(Step::WaitFree, f, nullptr, ""); };
    auto M = [&](const std::string& t) { add(Step::Mark, 0, nullptr, " " + t); };
    auto RP = [&](int ms, const char* in) { add(Step::RPad, ms, in, ""); };
    auto RW = [&](int ms) { add(Step::RWait, ms, nullptr, ""); };
    auto ai = [&](int blockMode) {   // 0 = everything default (block off), 3 = block always
        WF(600);
        RP(120, "START"); RW(1000);
        RP(100, "2"); RW(220); RP(100, "2"); RW(220);
        RP(100, "A"); RW(800);
        RP(100, "Y"); RW(450);
        if (blockMode) { RP(100, "2"); RW(220); for (int i = 0; i < blockMode; ++i) { RP(100, "6"); RW(220); } }
        RW(300); RP(100, "A"); RW(800);
        RP(120, "START"); RW(900);
        add(Step::Require, 0, nullptr, "");
    };
    auto reset = [&]() { RP(120, "BACK"); RW(800); WF(300); };

    std::map<std::string, movelist::Entry> tab = movelist::Table();
    std::map<std::string, int> prefixes;
    for (auto& kv : tab) {
        size_t u = kv.first.find('_');
        if (u == std::string::npos || u > 4) continue;
        prefixes[kv.first.substr(0, u)]++;
    }
    std::string pre;
    for (auto& kv : prefixes) if (kv.first != oppPrefix) pre = kv.first;
    if (pre.empty() && prefixes.count(oppPrefix)) pre = oppPrefix;   // mirror match
    struct Mv { std::string name; std::vector<std::string> seq; bool air; };
    std::vector<Mv> mvs;
    static const char* kBtn[5] = {"", "X", "Y", "A", "B"};
    for (auto& kv : tab) {
        const std::string& n = kv.first;
        if (pre.empty() || n.compare(0, pre.size() + 1, pre + "_") != 0) continue;
        std::string body = n.substr(pre.size() + 1);
        if (body.find("MB") != std::string::npos || body.find("BOUNCE") != std::string::npos) continue;
        Mv m; m.name = n; m.air = false;
        if (body.compare(0, 10, "AIR_ATTACK") == 0 && body.size() == 11 && body[10] >= '1' && body[10] <= '4') {
            m.air = true; m.seq.push_back(kBtn[body[10] - '0']);
        } else if (body.compare(0, 6, "ATTACK") == 0) {
            std::stringstream ss(body.substr(6));
            std::string t; bool ok = true;
            while (ok && std::getline(ss, t, '_')) {
                if (t.empty() || t[0] < '1' || t[0] > '4') { ok = false; break; }
                std::string d = t.substr(1), dir;
                if (d == "AWAY") dir = "4"; else if (d == "TOWARDS") dir = "6"; else if (d == "DOWN") dir = "2"; else if (d == "UP") dir = "8";
                else if (!d.empty()) { ok = false; break; }
                m.seq.push_back(dir.empty() ? std::string(kBtn[t[0] - '0']) : dir + "+" + kBtn[t[0] - '0']);
            }
            if (!ok || m.seq.empty()) continue;
        } else continue;
        mvs.push_back(m);
    }
    Log("bot: sweep - prefix '%s', %d normals/strings/air attacks (opponent '%s')", pre.c_str(), (int)mvs.size(), oppPrefix.c_str());
    if (mvs.empty()) { M("SWEEPSKIP no move list"); return; }
    auto doMove = [&](const Mv& m, const char* mode) {
        reset();
        if (!strcmp(mode, "whiff")) P(40, "4"); else P(50, "6");
        W(4);
        M(std::string("SW ") + mode + " " + m.name);
        if (m.air) { P(4, "8"); W(7); P(3, m.seq[0]); }
        else for (size_t i = 0; i < m.seq.size(); ++i) { P(3, m.seq[i]); if (i + 1 < m.seq.size()) W(4); }
        WF(400); W(12);
    };
    auto doSpecials = [&](const char* mode) {
        static const char* kMot[4][2] = {{"2", "4"}, {"2", "6"}, {"4", "6"}, {"2", "2"}};
        for (auto& mo : kMot) for (int b = 1; b <= 3; ++b) {
            reset();
            P(30, "6"); W(4);
            M(std::string("SW ") + mode + " " + pre + "_SP" + mo[0] + mo[1] + kBtn[b]);
            P(2, mo[0]); P(2, mo[1]); P(2, kBtn[b]);
            WF(500); W(12);
        }
    };
    M("SWEEPCHAR " + pre);
    ai(0);
    if (passes.find('w') != std::string::npos) for (auto& m : mvs) doMove(m, "whiff");
    for (auto& m : mvs) doMove(m, "hit");
    doSpecials("hit");
    ai(3);
    for (auto& m : mvs) doMove(m, "block");
    doSpecials("block");
    ai(0);
    M("SWEEPDONE " + pre);
}
static ULONGLONG g_rtEnd = 0;
static bool g_rtStarted = false;
// Real-time steps (menus, game paused): driven from the render thread.
void OnRenderFrame() {
    std::lock_guard<std::mutex> l(g_mtx);
    ULONGLONG now = GetTickCount64();
    while (!g_steps.empty()) {
        Step& s = g_steps.front();
        bool rt = s.k == Step::Replay || s.k == Step::QL || s.k == Step::DRec || s.k == Step::Freeze || s.k == Step::RPad || s.k == Step::RWait || s.k == Step::RKey || s.k == Step::RClick || s.k == Step::Dump || s.k == Step::Mark || s.k == Step::Shot || s.k == Step::Reload || s.k == Step::Find || s.k == Step::Peek || s.k == Step::Poke ||
                  s.k == Step::Sweep || s.k == Step::Require || s.k == Step::Scan;
        if (!rt || (g_stepStarted && !g_rtStarted)) return;   // a frame-based step is running
        if (s.k == Step::Mark) { LogMark(s.text); g_steps.pop_front(); continue; }
        if (s.k == Step::Freeze) { ij2::SetFrozen(atoi(s.text.c_str()) != 0); g_steps.pop_front(); continue; }
        if (s.k == Step::QL) {
            std::istringstream a(s.text); ql::Request r; a >> r.stage >> r.p1 >> r.p2;
            for (std::string* x : {&r.stage, &r.p1, &r.p2}) if (*x == "-") x->clear();
            Log("bot: ql %s", ql::Start(r) ? "started" : "not possible now"); g_steps.pop_front(); continue;
        }
        if (s.k == Step::Replay) { rp::Command(s.text); g_steps.pop_front(); continue; }
        if (s.k == Step::DRec) { drec::Command(s.text); g_steps.pop_front(); continue; }
        if (s.k == Step::Shot) { shot::Request(s.text == "menus"); g_steps.pop_front(); continue; }
        if (s.k == Step::Reload) { g_reloadRequested = true; g_steps.clear(); break; }
        if (s.k == Step::Dump) { DumpMemory(s.text); g_steps.pop_front(); continue; }
        if (s.k == Step::Find) { FindSeq(s.text); g_steps.pop_front(); continue; }
        if (s.k == Step::Scan) { movelist::RequestScan(); g_steps.pop_front(); continue; }
        if (s.k == Step::Require) {
            if (!ibuf::Allowed()) { Log("bot: ABORT - not in a practice fight (%d steps dropped)", (int)g_steps.size()); g_steps.clear(); break; }
            g_steps.pop_front(); continue;
        }
        if (s.k == Step::Sweep) {
            std::string opp = s.text;
            g_steps.pop_front();
            std::deque<Step> ex;
            BuildSweep(opp, ex);
            g_steps.insert(g_steps.begin(), ex.begin(), ex.end());
            continue;
        }
        if (s.k == Step::Poke) {
            std::stringstream ps(s.text);
            std::string a, hex;
            ps >> a >> hex;
            uintptr_t addr = (uintptr_t)strtoull(a.c_str(), nullptr, 16);
            std::vector<uint8_t> b;
            for (size_t i = 0; i + 1 < hex.size(); i += 2) b.push_back((uint8_t)strtoul(hex.substr(i, 2).c_str(), nullptr, 16));
            MEMORY_BASIC_INFORMATION mbi{};
            bool ok = !b.empty() && VirtualQuery((void*)addr, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
                      (mbi.Protect & PAGE_READWRITE) && addr + b.size() <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
            if (ok) memcpy((void*)addr, b.data(), b.size());
            Log("bot: poke %llX %zu bytes -> %s", (unsigned long long)addr, b.size(), ok ? "written" : "REFUSED");
            g_steps.pop_front(); continue;
        }
        if (s.k == Step::Peek) {
            std::stringstream ps(s.text);
            std::string a, label; size_t n = 0;
            ps >> a >> n >> label;
            // address: hex, or +RVA (game module), then any number of >OFF steps: addr = *(addr + OFF)
            uintptr_t addr = 0;
            {
                std::stringstream as(a);
                std::string tok;
                bool first = true, ok = true;
                while (ok && std::getline(as, tok, '>')) {
                    if (first) { addr = tok.size() && tok[0] == '+' ? mem::ModuleBase() + (uintptr_t)strtoull(tok.c_str() + 1, nullptr, 16) : (uintptr_t)strtoull(tok.c_str(), nullptr, 16); first = false; continue; }
                    uintptr_t q = 0; SIZE_T g = 0;
                    ok = ReadProcessMemory(GetCurrentProcess(), (void*)(addr + (uintptr_t)strtoull(tok.c_str(), nullptr, 16)), &q, 8, &g) && g == 8;
                    addr = ok ? q : 0;
                }
            }
            std::vector<uint8_t> b(n);
            SIZE_T got = 0;
            if (addr) ReadProcessMemory(GetCurrentProcess(), (void*)addr, b.data(), n, &got);
            FILE* f = fopen((g_dir + "IJ2FrameLab_peek_" + label + ".bin").c_str(), "wb");
            if (f) { uint64_t h = addr; fwrite(&h, 8, 1, f); fwrite(b.data(), 1, got, f); fclose(f); }
            Log("bot: peek %llX %zu bytes -> %zu read", (unsigned long long)addr, n, (size_t)got);
            g_steps.pop_front(); continue;
        }
        static bool pressed = false;
        if (!g_rtStarted) {
            g_rtStarted = true; g_stepStarted = true; g_rtEnd = now + (ULONGLONG)s.frames;
            pressed = false;
            if (s.k == Step::RKey) pressed = SendKey(s.dir, true);
            if (s.k == Step::RClick) { int x = 0, y = 0; char c = 0; std::istringstream v(s.text); v >> x >> y >> c; pressed = MoveMouse(x, y) && c != '-'; if (pressed) { g_rtEnd += 120; Sleep(1); } g_clickAt = pressed ? now + 120 : 0; }
        }
        if (s.k == Step::RClick && g_clickAt && now >= g_clickAt) { g_clickAt = 0; MouseButton(true); }   // the game sees the pointer arrive first
        g_out = s.k == Step::RPad ? (uint16_t)(DirBits(s.dir) | s.buttons) : 0;
        if (now < g_rtEnd) return;
        g_out = 0;
        if (pressed && s.k == Step::RKey) SendKey(s.dir, false);
        if (pressed && s.k == Step::RClick) MouseButton(false);
        g_steps.pop_front();
        g_rtStarted = false; g_stepStarted = false;
    }
    if (g_active && g_steps.empty()) { g_active = false; g_out = 0; Log("bot: script finished"); }
}

// per-frame raw recording of both fighters' objects (RE helper)
static FILE* g_rec = nullptr;
static int g_recLeft = 0;
static void RecFrame(const ij2::Snapshot& sn) {
    if (!g_rec) return;
    uint64_t h[2] = {sn.frame, 0};
    fwrite(h, 8, 2, g_rec);
    for (int p = 0; p < 2; ++p) {
        uint32_t hdr[2] = {sn.p[p].stateFlags, (uint32_t)sn.p[p].meleeState};
        fwrite(hdr, 4, 2, g_rec);
        static uint8_t b[0x3000 + 0x1000];
        memset(b, 0, sizeof(b));
        SIZE_T got;
        if (sn.p[p].obj) ReadProcessMemory(GetCurrentProcess(), (void*)sn.p[p].obj, b, 0x3000, &got);
        if (sn.p[p].info) ReadProcessMemory(GetCurrentProcess(), (void*)sn.p[p].info, b + 0x3000, 0x1000, &got);
        fwrite(b, 1, sizeof(b), g_rec);
    }
    if (--g_recLeft <= 0) { fclose(g_rec); g_rec = nullptr; Log("bot: recording finished"); }
}

static FILE* g_geo = nullptr;
static int g_geoLeft = 0;
static void GeoFrame(const ij2::Snapshot& sn) {
    if (!g_geo) return;
    fprintf(g_geo, "F %llu p1 %X ms %d c %d p2 %X ms %d id %X melee %llX proj %d str %d\n", (unsigned long long)sn.frame, sn.p[0].stateFlags,
            sn.p[0].meleeState, sn.p[0].contactNew ? 1 : 0, sn.p[1].stateFlags, sn.p[1].meleeState, (unsigned)sn.p[0].moveId,
            (unsigned long long)sn.p[0].melee, sn.p[0].projActive ? 1 : 0, sn.p[0].striking ? 1 : 0);
    for (int p = 0; p < 2; ++p) {
        fprintf(g_geo, "P %d %.3f %.3f %.3f\n", p, sn.p[p].pos.x, sn.p[p].pos.y, sn.p[p].pos.z);
        for (auto& h : sn.p[p].strike) fprintf(g_geo, "S %d %.3f %.3f %.3f %.3f\n", p, h.pos.x, h.pos.y, h.pos.z, h.radius);
        for (auto& h : sn.p[p].hurt) fprintf(g_geo, "H %d %d %.3f %.3f %.3f %.3f\n", p, h.bone, h.pos.x, h.pos.y, h.pos.z, h.radius);
    }
    for (auto& sh : sn.shapes) {
        fprintf(g_geo, "X %llX k %d t %d st %d o %d pos %.3f %.3f %.3f r %.3f w %.3f l %.3f m", (unsigned long long)sh.ptr, sh.kind, sh.type,
                sh.state, sh.owner, sh.pos.x, sh.pos.y, sh.pos.z, sh.radius, sh.width, sh.length);
        for (int i = 0; i < 16; ++i) fprintf(g_geo, " %.3f", sh.mat[i]);
        fprintf(g_geo, " poly");
        for (auto& v : sh.poly) fprintf(g_geo, " %.2f,%.2f,%.2f", v.x, v.y, v.z);
        fprintf(g_geo, "\n");
    }
    if (--g_geoLeft <= 0) { fclose(g_geo); g_geo = nullptr; Log("bot: geo log finished"); }
}

void OnSimFrame(const ij2::Snapshot& sn) {
    std::lock_guard<std::mutex> l(g_mtx);
    RecFrame(sn);
    GeoFrame(sn);
    if (!g_steps.empty() && (g_steps.front().k == Step::RPad || g_steps.front().k == Step::RWait || g_steps.front().k == Step::RKey || g_steps.front().k == Step::RClick)) return;
    if (sn.p[0].valid && sn.p[1].valid && sn.camValid) {
        // camera right vector (UE3 yaw, 65536 = 360 deg); P1 faces right if P2 is to the right on screen
        float yaw = sn.camRot.yaw * (6.2831853f / 65536.f);
        float rx = -sinf(yaw), ry = cosf(yaw);
        float d = (sn.p[1].pos.x - sn.p[0].pos.x) * rx + (sn.p[1].pos.y - sn.p[0].pos.y) * ry;
        if (fabsf(d) > 1.f) g_facingRight = d > 0;
    }
    while (!g_steps.empty()) {
        Step& s = g_steps.front();
        if (!g_stepStarted) {
            g_stepStarted = true;
            g_left = s.frames;
            g_freeRun = 0;
            if (s.k == Step::Mark) { LogMark(s.text); g_steps.pop_front(); g_stepStarted = false; continue; }
            if (s.k == Step::Shot) { shot::Request(s.text == "menus"); g_steps.pop_front(); g_stepStarted = false; continue; }
            if (s.k == Step::PtrScan) {
                std::stringstream ps(s.text);
                std::string a, b, label;
                ps >> a >> b >> label;
                uintptr_t lo = strtoull(a.c_str(), nullptr, 16), hi = strtoull(b.c_str(), nullptr, 16);
                FILE* f = fopen((g_dir + "IJ2FrameLab_ptrscan.txt").c_str(), "a");
                if (f) {
                    fprintf(f, "== %s frame %llu P1flags %X moveId %X\n", label.c_str(), (unsigned long long)sn.frame, sn.p[0].stateFlags, (unsigned)sn.p[0].moveId);
                    uintptr_t roots[2] = {sn.p[0].obj, sn.p[0].info};
                    const char* rn[2] = {"obj", "info"};
                    static uint8_t buf[0x4000], b2[0x400];
                    for (int r = 0; r < 2; ++r) {
                        SIZE_T got = 0;
                        if (!roots[r] || !ReadProcessMemory(GetCurrentProcess(), (void*)roots[r], buf, sizeof(buf), &got)) continue;
                        for (size_t o = 0; o + 8 <= got; o += 8) {
                            uintptr_t p; memcpy(&p, buf + o, 8);
                            if (p >= lo && p < hi) fprintf(f, "%s+%zX = %llX\n", rn[r], o, (unsigned long long)p);
                            if (p < 0x10000 || (p & 7)) continue;
                            SIZE_T g2 = 0;
                            if (!ReadProcessMemory(GetCurrentProcess(), (void*)p, b2, sizeof(b2), &g2)) continue;
                            for (size_t q = 0; q + 8 <= g2; q += 8) {
                                uintptr_t p2; memcpy(&p2, b2 + q, 8);
                                if (p2 >= lo && p2 < hi) fprintf(f, "[%s+%zX]+%zX = %llX\n", rn[r], o, q, (unsigned long long)p2);
                            }
                        }
                    }
                    fclose(f);
                }
                Log("bot: ptrscan '%s' written", label.c_str());
                g_steps.pop_front(); g_stepStarted = false; continue;
            }
            if (s.k == Step::Names) {
                FILE* f = fopen((g_dir + "IJ2FrameLab_names.txt").c_str(), "a");
                auto ascii = [](const uint8_t* b, int n) {
                    int k = 0;
                    while (k < n && b[k] >= 0x20 && b[k] < 0x7f) ++k;
                    return (k >= 5 && k < n && b[k] == 0) ? k : 0;
                };
                if (f) {
                    fprintf(f, "== %s frame %llu P1flags %X moveId %X\n", s.text.c_str(), (unsigned long long)sn.frame, sn.p[0].stateFlags, (unsigned)sn.p[0].moveId);
                    uintptr_t roots[2] = {sn.p[0].obj, sn.p[0].info};
                    const char* rn[2] = {"obj", "info"};
                    for (int r = 0; r < 2; ++r) {
                        static uint8_t buf[0x4000];
                        SIZE_T got = 0;
                        if (!roots[r] || !ReadProcessMemory(GetCurrentProcess(), (void*)roots[r], buf, sizeof(buf), &got)) continue;
                        for (size_t o = 0; o + 8 <= got; o += 8) {
                            uintptr_t p; memcpy(&p, buf + o, 8);
                            if (p < 0x10000 || (p & 3)) continue;
                            uint8_t t[64]; SIZE_T g2 = 0;
                            if (!ReadProcessMemory(GetCurrentProcess(), (void*)p, t, sizeof(t), &g2) || g2 != sizeof(t)) continue;
                            int k = ascii(t, 63);
                            if (k) fprintf(f, "%s+%zX -> \"%.*s\"\n", rn[r], o, k, (const char*)t);
                            // one more level: pointer to an object whose fields point to strings
                            for (int q = 0; q < 8; ++q) {
                                uintptr_t p2; memcpy(&p2, t + q * 8, 8);
                                if (p2 < 0x10000 || (p2 & 3)) continue;
                                uint8_t t2[48]; SIZE_T g3 = 0;
                                if (!ReadProcessMemory(GetCurrentProcess(), (void*)p2, t2, sizeof(t2), &g3) || g3 != sizeof(t2)) continue;
                                int k2 = ascii(t2, 47);
                                if (k2) fprintf(f, "[%s+%zX]+%X -> \"%.*s\"\n", rn[r], o, q * 8, k2, (const char*)t2);
                            }
                        }
                    }
                    fclose(f);
                }
                Log("bot: names '%s' written", s.text.c_str());
                g_steps.pop_front(); g_stepStarted = false; continue;
            }
            if (s.k == Step::Geo) {
                if (g_geo) fclose(g_geo);
                g_geo = fopen((g_dir + "IJ2FrameLab_geo_" + s.text + ".txt").c_str(), "w");
                g_geoLeft = s.frames;
                g_steps.pop_front(); g_stepStarted = false; continue;
            }
            if (s.k == Step::Rec) {
                if (g_rec) fclose(g_rec);
                g_rec = fopen((g_dir + "IJ2FrameLab_rec_" + s.text + ".bin").c_str(), "wb");
                g_recLeft = s.frames;
                Log("bot: recording %d frames to rec_%s", s.frames, s.text.c_str());
                g_steps.pop_front(); g_stepStarted = false; continue;
            }
            if (s.k == Step::Reload) { g_reloadRequested = true; g_steps.clear(); break; }
            if (s.k == Step::Dump) { DumpMemory(s.text); g_steps.pop_front(); g_stepStarted = false; continue; }
        }
        if (s.k == Step::Pad) {
            g_out = (uint16_t)(DirBits(s.dir) | s.buttons);
            if (--g_left <= 0) { g_steps.pop_front(); g_stepStarted = false; }
            g_status = "running";
            return;
        }
        if (s.k == Step::Wait) {
            g_out = 0;
            if (--g_left <= 0) { g_steps.pop_front(); g_stepStarted = false; }
            return;
        }
        if (s.k == Step::WaitFree) {
            g_out = 0;
            bool free = sn.p[0].stateFlags == 0 && sn.p[1].stateFlags == 0;
            g_freeRun = free ? g_freeRun + 1 : 0;
            if (g_freeRun >= 10 || --g_left <= 0) { g_steps.pop_front(); g_stepStarted = false; }
            return;
        }
        g_steps.pop_front(); g_stepStarted = false;
    }
    if (g_active) { g_active = false; g_out = 0; g_status = "idle"; Log("bot: script finished"); }
}

bool Running() { return g_active; }
std::string Status() { std::lock_guard<std::mutex> l(g_mtx); return g_active ? "running (" + std::to_string(g_steps.size()) + " steps left)" : "idle"; }

bool Override(uint16_t& buttons) {
    if (!g_active) return false;
    buttons = g_out;
    return true;
}

} // namespace bot
