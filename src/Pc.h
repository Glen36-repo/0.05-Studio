// How busy the whole PC is, every program counted, for the health bar.
#pragma once
#include <atomic>

struct Pc
{
    void look();                                         // about once a second
    std::atomic<int> cpu { -1 }, memory { -1 };          // percent, -1 until it's known
private:
    unsigned long long idle = 0, all = 0;
};
