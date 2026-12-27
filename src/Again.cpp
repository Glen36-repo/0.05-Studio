#include "Again.h"
#include "Json.h"
#include <atomic>
#if JUCE_WINDOWS
 #include <windows.h>
 #include <psapi.h>
#else
 #include <cerrno>
 #include <signal.h>
 #include <unistd.h>
#endif
using juce::File; using juce::String; using juce::var;
using namespace json;

static constexpr double shortly = 10 * 60 * 1000;       // crashes this close together count as one after another
static constexpr int mostTimes = 3;                      // after that it stays closed

static File program() { return File::getSpecialLocation (File::currentExecutableFile); }

// On its own, with none of our files or ports held open by it.
static bool start (const juce::StringArray& args)
{
    String line;
    for (auto& a : args) line << " " << (a.containsAnyOf (" \t") || a.isEmpty() ? a.quoted() : a);
   #if JUCE_WINDOWS
    STARTUPINFOW si {};
    si.cb = sizeof (si);
    PROCESS_INFORMATION pi {};
    String all = program().getFullPathName().quoted() + line;
    std::vector<wchar_t> text (all.toWideCharPointer(), all.toWideCharPointer() + all.length() + 1);
    if (! CreateProcessW (program().getFullPathName().toWideCharPointer(), text.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle (pi.hThread); CloseHandle (pi.hProcess);
    return true;
   #else
    return program().startAsProcess (line.trimStart());
   #endif
}

//---------------------------------------------------------------- the last thing it does
#if JUCE_WINDOWS
static wchar_t crashLog[1024] {};

// The program is in a bad way here, so nothing of ours and no memory: only Windows, straight to the file.
static void crashed (void* info)
{
    static std::atomic<bool> once { false };
    if (once.exchange (true)) { Sleep (3000); return; }
    const auto* r = static_cast<EXCEPTION_POINTERS*> (info)->ExceptionRecord;
    char where[MAX_PATH] = "somewhere unknown", text[MAX_PATH + 200];
    MEMORY_BASIC_INFORMATION m {};
    if (VirtualQuery (r->ExceptionAddress, &m, sizeof (m)) != 0) GetMappedFileNameA (GetCurrentProcess(), m.AllocationBase, where, MAX_PATH);
    const char* name = where;
    for (const char* c = where; *c != 0; ++c) if (*c == '\\') name = c + 1;
    SYSTEMTIME t;
    GetLocalTime (&t);
    const int n = wsprintfA (text, "%02d/%02d/%04d %02d:%02d:%02d  |  %s  |  0x%08lX\r\n", t.wDay, t.wMonth, t.wYear, t.wHour, t.wMinute, t.wSecond, name, r->ExceptionCode);
    const auto f = CreateFileW (crashLog, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD did = 0; WriteFile (f, text, (DWORD) n, &did, nullptr); CloseHandle (f); }
    TerminateProcess (GetCurrentProcess(), r->ExceptionCode);
}
#endif

//---------------------------------------------------------------- the mixer's side
Again::Again (Mixer& m, const File& folder) : mixer (m), running (folder.getChildFile ("running.json"))
{
    crashes = juce::JSON::parse (running)["crashes"];
    timerCallback();
   #if JUCE_WINDOWS
    lstrcpynW (crashLog, folder.getChildFile ("crash.txt").getFullPathName().toWideCharPointer(), (int) std::size (crashLog));
    SetErrorMode (GetErrorMode() | SEM_NOGPFAULTERRORBOX);      // or Windows holds on to it to say it stopped working
    juce::SystemStats::setApplicationCrashHandler (crashed);
    const auto pid = (int) GetCurrentProcessId();
   #else
    const auto pid = (int) getpid();
   #endif
    start ({ "--watch", String (pid), "--data", folder.getFullPathName() });
    startTimer (50);
}

void Again::timerCallback()
{
    // as it is now, for the next one. Rewritten only when it changes
    auto now = mixer.asItIs();
    if (juce::JSON::toString (now) == juce::JSON::toString (wrote)) return;
    wrote = now.clone();
    auto args = juce::JUCEApplicationBase::getCommandLineParameterArray();
    args.removeString ("--after-crash");
    put (now, "args", var (args));
    if (crashes.isArray()) put (now, "crashes", crashes);
    running.replaceWithText (juce::JSON::toString (now));
}

void Again::closing() { stopTimer(); running.deleteFile(); }

void Again::comeBack()
{
    const auto was = juce::JSON::parse (running.getSiblingFile ("again.json"));
    running.getSiblingFile ("again.json").deleteFile();
    if (! was.isObject()) return;
    crashes = was["crashes"];
    // which file it crashed in, if that was written just now
    String where;
    const auto log = running.getSiblingFile ("crash.txt");
    if (log.existsAsFile() && juce::Time::getCurrentTime() - log.getLastModificationTime() < juce::RelativeTime::minutes (2))
    {
        const auto lines = juce::StringArray::fromLines (log.loadFileAsString().trim());
        where = lines[lines.size() - 1].fromFirstOccurrenceOf ("|", false, false).upToFirstOccurrenceOf ("|", false, false).trim();
        if (where.startsWithIgnoreCase (program().getFileName())) where = {};
    }
    mixer.comeBack (was, where);
    timerCallback();
}

//---------------------------------------------------------------- the second copy's side
void Again::watch (int pid, const File& folder)
{
    const auto stop = [] { return juce::Thread::currentThreadShouldExit(); };
    bool closed = false;
   #if JUCE_WINDOWS
    if (const auto h = OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD) pid))
    {
        while (! stop() && WaitForSingleObject (h, 250) == WAIT_TIMEOUT) {}
        DWORD code = 0;
        GetExitCodeProcess (h, &code);
        CloseHandle (h);
        closed = code == 1 || code == 0xffffffff;        // Task Manager and PowerShell end programs with these
    }
   #else
    const auto there = [pid]
    {
        if (kill (pid, 0) != 0 && errno == ESRCH) return false;
        return ! File ("/proc/" + String (pid) + "/stat").loadFileAsString().fromLastOccurrenceOf (")", false, false).trim().startsWith ("Z");
    };
    while (! stop() && there()) juce::Thread::sleep (100);
   #endif
    if (stop()) return;

    const auto file = folder.getChildFile ("running.json");
    auto was = juce::JSON::parse (file);
    if (! was.isObject()) return;                        // it closed by itself
    file.deleteFile();
    if (closed) return;

    const double now = (double) juce::Time::currentTimeMillis();
    juce::Array<var> times;
    if (auto* old = was["crashes"].getArray()) for (auto& t : *old) if (now - (double) t < shortly && (double) t <= now) times.add (t);
    times.add (now);
    if (times.size() > mostTimes) return;
    put (was, "crashes", times);
    put (was, "sound", (bool) was["sound"] && times.size() == 1);
    juce::StringArray args;
    if (auto* a = was["args"].getArray()) for (auto& x : *a) args.add (x.toString());
    args.add ("--after-crash");
    folder.getChildFile ("again.json").replaceWithText (juce::JSON::toString (was));
    juce::Thread::sleep (500);                           // for the sound card and the port to be let go
    start (args);
}
