#pragma once
struct UiState {
    int panelStyle = 0;          // frame data panel: 0 = game-styled, 1 = advanced (both players, finer detail), 2 = classic plain ImGui, 3 = built into the fight HUD
    bool hitText = false;        // the advantage in the game's own hit text ("64.53  MID  +17")
    float hudScale = 1.f;
    int panelView = 0;           // whose numbers the frame data panel shows: 0 = P1, 1 = P2, 2 = both
    bool menuOpen = false;       // advanced settings window (ImGui)
    bool gameMenu = false;       // the FRAME LAB options screen is open (owns pad / keyboard / mouse while it is)
    bool labScreen = false;      // same thing, set and cleared together with gameMenu
    int labSel = 0;
    bool showMeter = true;
    bool showP2Panel = false;
    bool showBoxes = true;
    bool showHurt = true, showHit = true, showThrow = true, showPush = false, showOther = true;
    bool fill = true;
    float hitAlpha = 1.f;        // opacity of hitboxes / projectile shapes (0.1 - 4, 1 = default)
    float hurtAlpha = 1.f;       // opacity of hurtboxes
    bool showMarkers = false;
    bool showExplorer = false;
    bool showWatches = false;
    bool showBones = false;
    bool showHurtPts = true;
    bool showStrike = true;
    int strikeLinger = 8;
    bool showShapes = true;
    bool shapesInactive = true;
    bool hurtLabels = false;
    float zeroRadius = 0.f;
    bool boneLabels = false;
    float boneRadius = 0.f;
    bool showCollList = false;
    int recTicks = 240;
    char recLabel[64] = "move";
};
extern UiState g_ui;
struct ImFont;
extern ImFont* g_hudFont;
extern ImFont* g_uiFont;     // game-like sans (Bahnschrift) for labels / menu
extern ImFont* g_valueFont;  // large numbers
extern ImFont* g_bigFont;    // the largest size: capitals and digits only
extern ImFont* g_menuFont;   // FRAME LAB menu items (game pause-menu size)
bool UiCapturesInput();

void UiLoadOptions();        // once at start: the options saved by the FRAME LAB screen
void UiHotkeys();
void UiToggleLabScreen();   // open / cancel the FRAME LAB options screen (F2 fallback, tests)
void UiDraw(float screenW, float screenH);

extern volatile bool g_reloadRequested;   // polled by the loader (hot reload)
