#include "Pc.h"
#if defined (_WIN32)
 #include <windows.h>
#else
 #include <fstream>
 #include <string>
#endif

void Pc::look()
{
    unsigned long long i = 0, a = 0;
#if defined (_WIN32)
    FILETIME fi, fk, fu;
    if (GetSystemTimes (&fi, &fk, &fu))
    {
        auto n = [] (FILETIME t) { return ((unsigned long long) t.dwHighDateTime << 32) | t.dwLowDateTime; };
        i = n (fi); a = n (fk) + n (fu);                 // the kernel's time has the idle time in it
    }
    MEMORYSTATUSEX m {};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx (&m)) memory = (int) m.dwMemoryLoad;
#else
    std::ifstream stat ("/proc/stat"), mem ("/proc/meminfo");
    std::string word;
    stat >> word;
    for (int n = 0; n < 8; ++n) { unsigned long long v = 0; stat >> v; a += v; if (n == 3 || n == 4) i += v; }
    double total = 0, left = 0, v = 0;
    while (mem >> word >> v) { if (word == "MemTotal:") total = v; if (word == "MemAvailable:") left = v; mem.ignore (100, '\n'); }
    if (total > 0) memory = (int) (100 * (1 - left / total) + 0.5);
#endif
    if (all != 0 && a > all && i >= idle) cpu = (int) (100.0 * (1.0 - (double) (i - idle) / (double) (a - all)) + 0.5);
    if (cpu < 0 && all != 0) cpu = 0;
    idle = i; all = a;
}
