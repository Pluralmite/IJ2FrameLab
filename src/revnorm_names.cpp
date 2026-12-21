#include "revnorm.h"

namespace revn {

// <PREFIX>_ATTACK<1|2|3><direction words>, where the direction part is any run of AWAY / TOWARDS / DOWN / UP.
// (Button 4 is the character power, which the game's own list already covers where it applies.)
bool IsOfferedNormal(const std::string& name) {
    size_t us = name.find('_');
    if (us == std::string::npos || us == 0) return false;
    std::string r = name.substr(us + 1);
    if (r.compare(0, 6, "ATTACK") != 0 || r.size() < 7) return false;
    if (r[6] < '1' || r[6] > '3') return false;
    size_t i = 7;
    static const char* const words[] = {"TOWARDS", "AWAY", "DOWN", "UP"};
    while (i < r.size()) {
        bool hit = false;
        for (const char* w : words) {
            size_t n = std::char_traits<char>::length(w);
            if (r.compare(i, n, w) == 0) { i += n; hit = true; break; }
        }
        if (!hit) return false;
    }
    return true;
}

}
