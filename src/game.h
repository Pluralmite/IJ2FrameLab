// IJ2FrameLab - per-frame game state sampling and the frame meter
#pragma once
#include <cstdint>
#include <vector>
#include <deque>
#include <string>
#include <map>
#include "framecells.h"
#include "movename.h"

enum class FState : uint8_t { None, Idle, Startup, Active, Recovery, Hitstun, Blockstun };

struct PlayerSample {
    uintptr_t object = 0;
    bool valid = false;
    float pos[3] = {0, 0, 0};
    int state = 0, moveFrame = 0, hitstun = 0, blockstun = 0;
    bool actionable = true, attackActive = false;
    bool hasState = false, hasMoveFrame = false, hasActionable = false, hasActive = false;
    int moveId = -1;
    FState fstate = FState::None;
};

struct MoveStats {
    bool valid = false;
    int startup = 0;     // frame of first active frame (1-based, counts that frame)
    int active = 0;
    int recovery = 0;
    int total = 0;
    int hitOn = 0;       // when the move connected: the active frame it connected on (1 = first), else 0
    bool fromCache = false;
    bool chained = false;    // ended by chaining / canceling into another move
    // official move-list data for this move (from the game's own table), when identified
    std::string name;        // for the screen, "" = not known (movename)
    bool off = false;
    std::string offName;
    int offType = 0, offStartup = 0, offActive = 0, offRecovery = 0, offBlock = 0, offHit = 0, offCancel = 0;
    bool offMismatch = false;
};

struct MeterSeg { uint32_t frame = 0; std::string name; };   // a move on the advanced meter: its first frame and its name

struct PlayerMeter {
    std::deque<FState> history;   // newest at back
    // advanced meter: one richer cell per frame (same length as history), and where the recent moves began
    std::deque<fc::Cell> cells;
    fc::Tracker kt;
    uint8_t pendFlags = 0;        // cell flags for the frame being classified
    fc::Cell stage;               // this frame's cell, added to `cells` once both fighters are classified
    int stageBack = 0;            // earlier Idle cells that turned out to be knockdown
    bool staged = false;
    std::deque<MeterSeg> segs;
    // current move tracking
    bool inMove = false;
    bool hitThisMove = false;
    bool windup = false;          // (unused)
    std::map<uintptr_t, int> objState;   // this fighter's attack objects -> last state (segmentation)
    int sinceActive = 0;
    int firstActive = 0, lastActive = 0;   // frame numbers (within the segment) of the first / last active frame
    bool contactThisMove = false;
    uint32_t pressAtStart = 0;    // input press number that started the current busy period
    int segIndex = 0;             // hit number within the busy period (0 = first)          // non-active frames since the last active frame of the current move
    // --- the game's animation clock (ij2::PlayerSnap::animT)
    float prevClock = -1.f;       // clock on the previous frame
    bool clockSeen = false;       // clock was readable during this move
    bool clockReset = false;      // a new animation started since this hit's active frames
    int resetAt = 0;              // frames of the current segment that belong to the old animation
    bool multiHit = false;        // further hitboxes appeared inside the same animation
    uintptr_t segSpec = 0;        // melee attack bound to the current segment
    float segSpecStart = 0, segSpecEnd = 0;
    int clockActive = 0;          // frames the clock spent inside that attack's active window (exact, also on hit)
    float clockCounted = -1.f;
    float clockT0 = -1.f;
    bool clockClosed = false;     // the clock has left the attack window (or restarted): stop counting
    std::string clkTrace;         // diagnostic: clock value + state letter per frame of the current move
    uintptr_t prevSpec = 0;       // attack of the previous segment
    float prevSpecStart = 0, prevSpecEnd = 0;
    int segWindowEnd = -1;        // official end of the current hit's active window (frames into the segment), -1 unknown
    MoveStats cur;                // move in progress: official move-list data, identified at its first active frame
    mvn::Stretch stretch;         // which move the current segment is
    bool noHitbox = false;        // last move ended without any active frame detected
    int lastTotal = 0;
    bool seenActive = false;
    int moveFrames = 0, activeFrames = 0, recoveryFrames = 0, startupFrames = 0;
    MoveStats last;
    uint64_t actionableSince = 0; // logical frame index when this player last became actionable
    bool wasActionable = true;
    int moveId = -1;              // move id of the move being tracked
    // per-interaction (attacker side)
    bool attacked = false;        // started a move during the current interaction
    int firstMoveId = -1;
    bool canceled = false;
    int cancelFrom = -1, cancelFrame = 0;
    MoveStats firstMove;          // stats of the first move of the interaction (before any cancel)
    // last results shown in the HUD (from this player's point of view)
    bool hitValid = false, blockValid = false, cancelValid = false, cancelUnknown = false;
    int hitAdv = 0, blockAdv = 0, cancelAdv = 0;
    int liveCell = -1;            // 0 hit, 1 block while counting
    int liveAdv = 0;
    std::vector<int> gaps;        // free frames for the defender between hits of the last string / special
    bool gapsBlocked = false;
    bool liveKD = false;          // counting through a knockdown
    bool hitKD = false;           // last hit was a knockdown
    int kdDelay = 0;              // frames the defender delayed their wakeup
    // defender-side knockdown tracking
    bool inKnockdown = false, sawGetup = false;
    int zeroRun = 0, groundFrames = 0;
};

struct MoveCacheEntry { int total = 0; bool hasHit = false, hasBlock = false; int hitAdv = 0, blockAdv = 0; };

// the last advantage that was reported. seq goes up with each one
struct AdvReport {
    uint32_t seq = 0;
    int attacker = 0;             // player index
    int value = 0;                // from the attacker's side: + = the attacker acts first
    bool blocked = false, kd = false;
    uint64_t attackerFree = 0;    // logical frame the attacker was free
    uint64_t frame = 0;           // logical frame it was reported on
};

struct GameState {
    uint64_t logicalFrame = 0;
    AdvReport adv;
    PlayerSample p[2];
    PlayerMeter meter[2];
    bool locked = false;  // practice-mode lock active
    std::string lockReason;
    // pause / step
    bool paused = false;
    int stepPending = 0;
    float savedSpeed = 1.f;
    bool demoMode = false;
    std::map<int, MoveCacheEntry> moveCache[2];
    bool cellsHeld = false;   // advanced meter: both fighters have been free for a while, the timeline is standing still
    bool cellsCut = false;    // ... the exchange is longer than the timeline keeps: its beginning has been dropped
    int minGround = 0;   // shortest ground time seen (= no delayed wakeup)
};

extern GameState g_game;

// Call once per rendered frame. Detects new gameplay frames and samples them.
void GameTick();
void GameTogglePause();
void GameStep();
const char* FStateName(FState s);
