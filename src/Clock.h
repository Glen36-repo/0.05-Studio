// Spots sound that was lost at the card, from when each block turns up and when it's handed back. The sums only: no JUCE, no clock of its own.
// The driver doesn't say, so this goes by the time. Each block should come one block after the last. Late now and then is
// normal and catches up. If it never catches up, blocks were missed.
#pragma once
#include <algorithm>
#include <cmath>

struct BlockClock
{
    struct Lost { bool in = false, out = false; };       // a new gap. A run of late blocks is one gap

    void restart() { *this = {}; }

    // A block of `secs` came at `came` and its sound was handed back at `gave`, in seconds on any steady clock
    Lost block (double came, double gave, double secs)
    {
        Lost lost;
        if (! going) { going = true; start = came; }
        const double behind = came - start - due;        // against a perfect clock that started with the first block
        due += secs;
        least = std::min (least, behind);
        if (due < settle) { usual += (behind - usual) * std::min (1.0, secs / 0.2); if (due + secs >= settle) { base = before = least; least = none; from = due; } return lost; }

        // the card takes the sound one block after it usually asks for it
        const double over = gave - start - (due - secs) - usual - secs;
        lost.out = over > 0 && ! late;
        late = over > (late ? -secs / 2 : 0);            // it has to get well clear of late before another one counts
        lateFor = late ? lateFor + secs : 0;
        if (! late) usual += (behind - usual) * std::min (1.0, secs);        // averaged over about a second
        else if (lateFor > 2) { usual = behind; late = false; }              // this is how it comes now

        if (due - from >= look)
        {
            const double now = std::min (before, least), up = now - base;    // the earliest any block came in the last two looks
            if (up > std::max (secs / 2, 0.00025)) { lost.in = true; usual += up; }
            base = now; before = least; least = none; from = due;            // the two clocks drift apart slowly, so start again from here
        }
        return lost;
    }

private:
    static constexpr double settle = 1.0, look = 0.25, none = 1e9;
    bool going = false, late = false;
    double start = 0, due = 0, lateFor = 0, usual = 0, least = none, before = none, base = 0, from = 0;
};
