// The automatic soundcheck: listens, decides, and says where each fader goes. No sound card and no clock in here.
// Ported from 0.05 AUTO MIX. A part is measured before its fader, so moving faders never changes the measurement.
// The band's 0 line is set once from the instruments, then held. Fader = line + target - level.
#pragma once
#include "Levels.h"
#include <array>
#include <deque>
#include <functional>
#include <string>

class Soundcheck
{
public:
    static constexpr float limitDb = 6, topDb = 6, downDb = -60, keepSecs = 120;
    enum State { running, locked, stopped };
    struct Part
    {
        std::string id, name;
        char kind = 'o';                    // v g b d o
        float fader = 0;                    // where it started
        bool skipped = false, byHand = false, checked = false, hiss = false, full = false;     // full: on the fly, heard for long enough to be sure of it
        std::optional<float> level, set;    // before the fader; and what it was set from
        double heard = 0;
        float offset = 0, goal = 0, missing = 0, top = -99;
        struct Frame { double t, dt; float db; bool band; };
        std::deque<Frame> frames;
        std::deque<float> second;
        double lastLoud = -99, fullFor = 0, jumpFor = 0;
        bool vocal() const { return kind == 'v'; }
        bool down() const { return fader <= downDb; }
        bool done() const { return skipped || byHand || (set && std::abs (goal - offset) < 0.05f); }
        void forget() { level.reset(); set.reset(); heard = 0; byHand = checked = full = false; missing = 0; goal = offset; top = -99; frames.clear(); }
    };
    struct Move { std::string id; float to; bool now; };         // now: straight away, not a glide
    struct Prompt { std::string over, big, under; char kind; };  // kind: a part's, a everyone, k ok, x bad
    struct Card { std::string id, state, note; char kind; double heard; float fader, goal; };
    struct Step { std::string what, id; };                       // inst, band, vox, mon, lock

    Soundcheck (std::vector<Part>, std::function<float (const std::string&)> target, bool stepByStep, bool monitors);

    std::vector<Move> frame (double t, const std::vector<float>& levels, const std::vector<float>& peaks);   // in the order of parts
    void touched (const std::string& id, float to);              // a hand on that fader
    std::string press (const std::string& button, const std::string& id = {}, int step = 0);   // returns what's wrong, or nothing
    void stop (const std::string& why) { state = stopped; reason = why; }
    std::vector<Move> feedback (const std::string& id);          // that part is howling: stops, and every fader that was turned up goes back

    // The monitor mixes are set by whoever owns the sends. Step by step: built in one go, once this says so.
    // On the fly: a small move each second while the band plays, then saying whether they've all got there.
    bool monitorsDue() const { return state == running && monitors && (steps_ ? ! built && monitorTurn() : t - followedAt >= 1); }
    void monitorsBuilt() { built = true; builtAt = t; }
    void monitorsFollowed (bool there) { followedAt = t; monitorsThere = there; }
    std::optional<float> knownLevel (const std::string& id) const { auto* p = find (id); return p && known (*p) ? p->level : std::nullopt; }
    bool everyoneKnown() const { for (auto& p : parts) if (! p.skipped && ! p.down() && ! known (p)) return false; return true; }
    static constexpr float slowDbSecs = 0.3f, driftDb = 1;       // on the fly: how slowly things move, and how far out they may be once they're there

    Prompt prompt() const;
    std::vector<Card> cards() const;
    std::vector<Step> steps() const;
    std::string stepState (int) const;                           // done, now, next
    int stepNow() const { return step; }
    bool byStep() const { return steps_; }
    std::optional<float> levelOf (const std::string& id) const { for (auto& p : parts) if (p.id == id) return p.level; return {}; }

    State state = running;
    std::string reason;
    std::vector<Part> parts;

private:
    double need (const std::string& what) const { return what == "fly" ? 20 : what == "inst" ? 8 : what == "band" ? 15 : what == "vox" ? 12 : 0; }
    std::vector<Part*> band(), singers(), active();
    bool bandOn() const;
    Part* find (const std::string& id) { for (auto& p : parts) if (p.id == id) return &p; return nullptr; }
    const Part* find (const std::string& id) const { for (auto& p : parts) if (p.id == id) return &p; return nullptr; }
    std::vector<Part*> focus (double& secs);
    void measure (Part&, double secs, double longer = 0);
    void follow();
    void unsettle() { steadyAt = -1; }
    static constexpr double firstSecs = 8, trackSecs = 60, steadySecs = 10, settleSecs = 45;     // settle: this long after everyone's been heard, it locks the next time everything is where it should be
    bool known (const Part& p) const { return p.level && (p.set || p.heard >= firstSecs); }
    bool sure (const Part& p) const { return p.full || p.skipped || p.byHand; }
    void setLine (const std::vector<Part*>&);
    void aim (const std::vector<Part*>&);
    void think();
    void next();
    void advance (bool skipDone);
    bool monitorTurn() const;
    std::vector<Move> glide (double dt);

    std::function<float (const std::string&)> target;
    bool steps_, monitors, built = false;
    std::optional<float> line;
    double t = 0, dt = 0, thought = -9, builtAt = 0, followedAt = 0, steadyAt = -1, allHeardAt = -1;
    bool monitorsThere = false;
    bool started = false;
    int step = 0, ticks = 0;
};

// What the levels say that ears might miss, over the last few minutes.
struct Heard { std::string id, name; char kind; float target, fader, pan; bool muted; levels::Vals frames; };
struct Find { std::string id, title, fix; std::vector<std::pair<std::string, float>> moves, now; };   // moves: dB on a fader. now: what Keep makes the target
struct Balance
{
    struct Row { std::string id, name; char kind; float target, level, quiet, loud, solo; };
    double seconds = 0;
    bool enough = false;
    std::vector<Row> rows;                                       // against the band's 0, faders included
    std::vector<Find> finds;
};
Balance analyse (std::vector<Heard>, double frameSecs);

// One monitor mix. levels: each source before its send. Returns each send in dB; what wasn't heard is left out.
struct Recipe { float me = 6, mine = 3, singers = -4, guitars = -3, low = -5; };
struct Source { std::string id; char kind; bool mine; std::optional<float> level; };
std::vector<std::pair<std::string, float>> monitorMix (const std::vector<Source>&, const Recipe&);
// A send from a mix that was learned: as loud in the speaker as it was then, whatever the part sends now.
float learnedSend (float send, std::optional<float> levelThen, std::optional<float> levelNow);
