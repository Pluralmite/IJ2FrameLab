// IJ2FrameLab - row and menu of the game's menu scripts (MenuScreen.mko; the native at rva D4FDD0 fills the menu and numbers its rows).
#pragma once
#include <cstdint>

namespace psel {

struct Menu;
struct Item {
    const char* name; uint32_t function, pad0; int32_t text = 1, visible = 1, enabled = 1, category = 0;
    const char* description; Menu* menu; int32_t index = -1, selectable = 1, z0 = 0, textD = 1;
    uint64_t z1[3] = {};
};
struct Menu { const char* name; Item** items; int32_t count, z0; void* z1; void* parent; int32_t from, title; };
static_assert(sizeof(Item) == 88 && sizeof(Menu) == 48, "layout of the game's menu structures");

}
