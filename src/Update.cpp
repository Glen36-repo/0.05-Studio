#include "Update.h"
#include "Json.h"
#include <juce_cryptography/juce_cryptography.h>
#include <atomic>
#include <thread>
#if JUCE_WINDOWS
 #include <windows.h>
 #include <shellapi.h>
 #include <objbase.h>
 #include <wincrypt.h>
 #include <winhttp.h>
#else
 #include <httplib.h>
#endif
using juce::File; using juce::String; using juce::var;
using namespace json;

static const String repo = "https://api.github.com/repos/Glen36-repo/0.05-Studio/";
static const char* const damaged = "The download was damaged. Try again";

struct Update::State
{
    File folder;
    Hooks hooks;                                         // emptied when the program closes
    String from = repo + "releases?per_page=10", mayAsk = repo;      // where to look, and the only places the key is sent
    bool on = false;
    std::atomic<bool> stop { false };
    std::atomic<int> state { 0 };                        // 0 nothing, 1 downloading, 2 installing
    juce::CriticalSection lock;                          // everything below, and hooks
    String text, version, url, digest, name;             // version: empty if there's nothing newer
    bool hasKey = false;
   #if ! JUCE_WINDOWS
    String key;                                          // only kept on Windows
   #endif

    void say (const String& t) { const juce::ScopedLock l (lock); text = t; if (hooks.changed) hooks.changed(); }
    String inTheWay() { const juce::ScopedLock l (lock); return hooks.inTheWay ? hooks.inTheWay() : String ("Closing"); }
    void closing (bool on_) { const juce::ScopedLock l (lock); if (hooks.closing) hooks.closing (on_); }

    String loadKey();
    bool saveKey (const String&);
    int get (String at, const String& key, const char* kind, juce::OutputStream& to, juce::int64 most);      // the answer's number, 0 if there was none
    String look (const String& key);
    String download (const File& to);
    String handOver (const File& setup);
};

//---------------------------------------------------------------- the key
#if JUCE_WINDOWS
static File keyFile()
{
    const auto local = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
    return (local.isNotEmpty() ? File (local) : File::getSpecialLocation (File::windowsLocalAppData)).getChildFile ("0.05").getChildFile ("github.key");
}

static juce::MemoryBlock scramble (const void* data, size_t size, bool back)
{
    DATA_BLOB in { (DWORD) size, (BYTE*) data }, out {};
    juce::MemoryBlock b;
    if (back ? CryptUnprotectData (&in, nullptr, nullptr, nullptr, nullptr, 0, &out) : CryptProtectData (&in, nullptr, nullptr, nullptr, nullptr, 0, &out))
    {
        b.append (out.pbData, out.cbData);
        LocalFree (out.pbData);
    }
    return b;
}

String Update::State::loadKey()
{
    juce::MemoryBlock b;
    if (! keyFile().loadFileAsData (b) || b.isEmpty()) return {};
    const auto k = scramble (b.getData(), b.getSize(), true);
    return String::fromUTF8 (static_cast<const char*> (k.getData()), (int) k.getSize());
}

bool Update::State::saveKey (const String& k)
{
    const auto b = scramble (k.toRawUTF8(), k.getNumBytesAsUTF8(), false);
    return ! b.isEmpty() && keyFile().getParentDirectory().createDirectory().wasOk() && keyFile().replaceWithData (b.getData(), b.getSize());
}
#else
String Update::State::loadKey() { const juce::ScopedLock l (lock); return key; }
bool Update::State::saveKey (const String& k) { const juce::ScopedLock l (lock); key = k; return true; }
#endif

//---------------------------------------------------------------- GitHub
// Follows a move by hand: GitHub sends the download on to another server, which must not be given the key.
int Update::State::get (String at, const String& key, const char* kind, juce::OutputStream& to, juce::int64 most)
{
    const bool tests = ! from.startsWith (repo);
    for (int hop = 0; hop < 5 && ! stop; ++hop)
    {
        if (! at.startsWith ("https://") && ! (tests && at.startsWith ("http://127.0.0.1:"))) return 0;
        const bool ours = hop == 0 && at.startsWith (mayAsk);
        if (hop == 0 && ! ours) return 0;
        int status = 0;
        String moved;
        juce::int64 got = 0;
       #if JUCE_WINDOWS
        struct Handle { HINTERNET h; ~Handle() { if (h != nullptr) WinHttpCloseHandle (h); } };
        URL_COMPONENTSW u {};
        u.dwStructSize = sizeof (u);
        wchar_t host[256] {}, path[4096] {};
        u.lpszHostName = host; u.dwHostNameLength = 255; u.lpszUrlPath = path; u.dwUrlPathLength = 4095;
        if (! WinHttpCrackUrl (at.toWideCharPointer(), 0, 0, &u)) return 0;
        const Handle session { WinHttpOpen (L"0.05-Studio-Mix-Live", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
        if (session.h == nullptr) return 0;
        WinHttpSetTimeouts (session.h, 8000, 8000, 8000, 30000);
        const Handle link { WinHttpConnect (session.h, host, u.nPort, 0) };
        if (link.h == nullptr) return 0;
        const Handle ask { WinHttpOpenRequest (link.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) };
        if (ask.h == nullptr) return 0;
        DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (! WinHttpSetOption (ask.h, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof (never))) return 0;
        const String head = "Accept: " + String (kind) + "\r\n" + (ours ? "Authorization: Bearer " + key + "\r\n" : String());
        if (! WinHttpSendRequest (ask.h, head.toWideCharPointer(), (DWORD) -1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || ! WinHttpReceiveResponse (ask.h, nullptr)) return 0;
        DWORD code = 0, size = sizeof (code);
        if (! WinHttpQueryHeaders (ask.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX)) return 0;
        status = (int) code;
        if (status >= 300 && status < 400)
        {
            std::vector<wchar_t> where (8192);
            size = (DWORD) (where.size() * sizeof (wchar_t));
            if (WinHttpQueryHeaders (ask.h, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, where.data(), &size, WINHTTP_NO_HEADER_INDEX)) moved = String (where.data());
        }
        else if (status == 200)
        {
            std::vector<char> some (1 << 18);
            for (;;)
            {
                DWORD n = 0;
                if (stop || ! WinHttpReadData (ask.h, some.data(), (DWORD) some.size(), &n) || (got += n) > most) return 0;
                if (n == 0) break;
                if (! to.write (some.data(), n)) return 0;
            }
        }
       #else
        // only the tests get here: this has no way to do https
        const auto rest = at.substring (7), where = rest.upToFirstOccurrenceOf ("/", false, false);
        if (! at.startsWith ("http://")) return 0;
        httplib::Client http (where.upToFirstOccurrenceOf (":", false, false).toStdString(), where.fromFirstOccurrenceOf (":", false, false).getIntValue());
        http.set_connection_timeout (4);
        httplib::Headers head { { "Accept", kind } };
        if (ours) head.emplace ("Authorization", ("Bearer " + key).toStdString());
        const auto r = http.Get (rest.substring (where.length()).toStdString(), head);
        if (! r) return 0;
        status = r->status;
        moved = String (r->get_header_value ("Location"));
        got = (juce::int64) r->body.size();
        if (status == 200 && (got > most || ! to.write (r->body.data(), r->body.size()))) return 0;
       #endif
        if (status < 300 || status >= 400) return status;
        at = moved;
    }
    return 0;
}

bool Update::newer (const String& a, const String& b)
{
    const auto x = juce::StringArray::fromTokens (a, ".", ""), y = juce::StringArray::fromTokens (b, ".", "");
    for (int i = 0; i < juce::jmax (x.size(), y.size()); ++i) if (x[i].getIntValue() != y[i].getIntValue()) return x[i].getIntValue() > y[i].getIntValue();
    return false;
}

String Update::State::look (const String& key)
{
    juce::MemoryOutputStream o;
    const int code = get (from, key, "application/vnd.github+json", o, 8 << 20);
    if (code == 0) return "Couldn't reach GitHub. No internet?";
    if (code == 401) return "GitHub doesn't accept the key. It may have run out: make a new one and paste it here";
    if (code == 403 || code == 429) return "GitHub said no for now. Try again later";
    if (code == 404) return "The key works but can't see Studio Mix Live. Give it the 0.05-Studio repository";
    if (code != 200) return "GitHub answered " + String (code) + ". Try again later";
    const auto all = juce::JSON::parse (o.toUTF8());
    if (! all.isArray()) return "GitHub's answer didn't make sense. Try again later";
    const juce::ScopedLock l (lock);
    version = {};
    for (auto& r : *all.getArray())
    {
        if ((bool) r["draft"] || (bool) r["prerelease"] || ! r["assets"].isArray()) continue;
        const auto v = r["tag_name"].toString().trimCharactersAtStart ("v");
        for (auto& a : *r["assets"].getArray())
            if (v.isNotEmpty() && v.containsOnly ("0123456789.") && a["name"].toString() == "0.05-Studio-Mix-Live-Setup-" + v + ".exe")
            {
                if (newer (v, APP_VERSION)) { version = v; name = a["name"]; url = a["url"]; digest = a["digest"]; }
                return {};                               // they're newest first
            }
    }
    return {};
}

String Update::State::download (const File& to)
{
    String at, want;
    { const juce::ScopedLock l (lock); at = url; want = digest; }
    to.deleteFile();
    {
        juce::FileOutputStream o (to);
        if (o.failedToOpen()) return "Couldn't save the download. Is the disk full?";
        if (const int code = get (at, loadKey(), "application/octet-stream", o, 500 << 20); code != 200) return code == 401 ? "GitHub doesn't accept the key any more" : "The download didn't finish. Try again";
        o.flush();
        if (o.getStatus().failed()) return "Couldn't save the download. Is the disk full?";
    }
    if (want != "sha256:" + juce::SHA256 (to).toHexString()) { to.deleteFile(); return damaged; }
    return {};
}

//---------------------------------------------------------------- handing over
// Starts the installer and waits for the Yes to Windows. Nothing if it's running: this program has to close now.
String Update::State::handOver (const File& setup)
{
   #if JUCE_WINDOWS
    static HANDLE held = nullptr;                        // never closed: Windows drops it when the program has really gone
    if (held == nullptr) held = CreateMutexW (nullptr, FALSE, L"0.05StudioMixClosing");
    const auto com = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const String path = setup.getFullPathName();
    SHELLEXECUTEINFOW x {};
    x.cbSize = sizeof (x);
    x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    x.lpFile = path.toWideCharPointer();
    x.lpParameters = L"/SILENT /SUPPRESSMSGBOXES /NORESTART /FORCECLOSEAPPLICATIONS /NORESTARTAPPLICATIONS /UPDATE=1";
    x.nShow = SW_SHOWNORMAL;
    const bool began = ShellExecuteExW (&x) != FALSE && x.hProcess != nullptr;
    const auto why = GetLastError();
    if (SUCCEEDED (com)) CoUninitialize();
    const String no = "Windows wasn't given the OK, so nothing was changed";
    if (! began) return why == ERROR_CANCELLED ? no : "Windows couldn't start the installer (" + String ((int) why) + ")";
    bool started = false;
    for (int i = 0; i < 600 && ! started && WaitForSingleObject (x.hProcess, 250) == WAIT_TIMEOUT; ++i)
    {
        const auto m = OpenMutexW (SYNCHRONIZE, FALSE, L"0.05StudioMixUpdate");
        started = m != nullptr || GetLastError() == ERROR_ACCESS_DENIED;     // there, but an administrator's
        if (m != nullptr) CloseHandle (m);
    }
    if (! started) TerminateProcess (x.hProcess, 0);     // ours to end: it was never given the OK
    CloseHandle (x.hProcess);
    return started ? String() : no;
   #else
    juce::ignoreUnused (setup);
    return "It can only install on Windows";
   #endif
}

//---------------------------------------------------------------- the outside
Update::Update (const File& folder, bool real, Hooks h) : s (std::make_shared<State>())
{
    s->folder = folder.getChildFile ("updates");
    s->hooks = std::move (h);
    // tests only, and only on this PC
    if (const auto t = juce::SystemStats::getEnvironmentVariable ("STUDIO_UPDATE_URL", {}); t.startsWith ("http://127.0.0.1:")) { s->from = t; s->mayAsk = "http://127.0.0.1:" + t.substring (17).upToFirstOccurrenceOf ("/", true, false); s->on = true; }
    else s->on = real;
    s->hasKey = s->on && s->loadKey().isNotEmpty();
    if (! s->on || ! s->hasKey) return;
    std::thread ([s = s]
    {
        for (int i = 0; i < 150 && ! s->stop; ++i) juce::Thread::sleep (100);
        if (s->stop) return;
        const auto e = s->look (s->loadKey());
        if (! s->stop && s->state == 0) s->say (e);
    }).detach();
}

Update::~Update()
{
    s->stop = true;
    const juce::ScopedLock l (s->lock);
    s->hooks = {};
}

String Update::check()
{
    if (! s->on) return "This is the pretend mixer, so it doesn't look for updates";
    if (s->state != 0) return "It's already updating";
    const auto k = s->loadKey();
    if (k.isEmpty()) return "Paste the GitHub key first";
    const auto e = s->look (k);
    s->say (e);
    return e;
}

String Update::useKey (const String& given)
{
    if (! s->on) return "This is the pretend mixer, so it doesn't look for updates";
    if (s->state != 0) return "It's already updating";
    const auto k = given.trim();
    if (k.length() < 20 || k.length() > 255 || ! k.containsOnly ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")) return "That doesn't look like a GitHub key. It starts with github_pat_";
    if (const auto e = s->look (k); e.isNotEmpty()) return e;      // only kept once GitHub has taken it
    if (! s->saveKey (k)) return "The key works, but couldn't be saved";
    { const juce::ScopedLock l (s->lock); s->hasKey = true; }
    s->say ({});
    return {};
}

String Update::install()
{
    if (const auto e = s->inTheWay(); e.isNotEmpty()) return e;
    String version, name;
    { const juce::ScopedLock l (s->lock); version = s->version; name = s->name; }
    if (version.isEmpty()) return "There's no update to install";
    if (int none = 0; ! s->state.compare_exchange_strong (none, 1)) return "It's already updating";
    s->say ({});
    std::thread ([s = s, name]
    {
        s->folder.deleteRecursively();                   // only ever holds the last download
        const auto setup = s->folder.getChildFile (name);
        String e = s->folder.createDirectory().wasOk() ? s->download (setup) : String ("Couldn't save the download. Is the disk full?");
        if (e.isEmpty()) { s->closing (true); e = s->inTheWay(); }      // from here nothing can start, so look once more
        if (e.isEmpty()) { s->state = 2; s->say ({}); e = s->handOver (setup); }
        if (e.isEmpty()) { const juce::ScopedLock l (s->lock); if (s->hooks.close) s->hooks.close(); return; }
        s->closing (false);
        s->state = 0;
        s->say ("Not updated. " + e);
    }).detach();
    return {};
}

var Update::toVar() const
{
    const juce::ScopedLock l (s->lock);
    static const char* const states[] = { "", "downloading", "installing" };
    return obj ({ { "on", s->on }, { "found", s->version.isEmpty() ? var() : var (s->version) }, { "state", states[s->state.load()] }, { "text", s->text }, { "hasKey", s->hasKey } });
}
