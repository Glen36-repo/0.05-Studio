#include "Server.h"
#include "Mcp.h"
#include "Trial.h"
#include "Startup.h"
#include "Again.h"
#include <juce_gui_extra/juce_gui_extra.h>
#if JUCE_WINDOWS
 #include <windows.h>
#endif
using juce::File; using juce::String;

#if JUCE_WINDOWS
constexpr auto settingsPlace = File::windowsLocalAppData;
#else
constexpr auto settingsPlace = File::userApplicationDataDirectory;
#endif

static bool isHost() { return juce::JUCEApplicationBase::getCommandLineParameterArray().contains ("--host"); }       // the Plugin Host: the same program, for gigs
static String programName() { return startup::called (isHost()); }

// The mixer's window. On Windows the screen is shown inside it; elsewhere it's opened in a browser.
class MainWindow : public juce::DocumentWindow, private juce::Timer
{
public:
    MainWindow (Mixer& m, const Server& s, const File& folder)
        : DocumentWindow (programName(), juce::Colour (0xff08080b), allButtons), mixer (m), server (s), url ("http://127.0.0.1:" + String (s.port()) + "/")
    {
        setUsingNativeTitleBar (true);
        setResizable (true, false);
        if (s.port() == 0)
        {
            cantShow ("The mixer's screen couldn't open, as something else on this PC is using its way in (ports " + (m.host ? String ("8805 to 8824") : String ("8775 to 8794")) + "). Close other copies of this program, or restart the PC, then open it again.", false);
            setVisible (true);
            return;
        }
       #if JUCE_WEB_BROWSER
        const auto o = juce::WebBrowserComponent::Options().withBackend (juce::WebBrowserComponent::Options::Backend::webview2).withKeepPageLoadedWhenBrowserIsHidden()
            .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2().withUserDataFolder (folder.getChildFile ("window")).withBackgroundColour (juce::Colour (0xff08080b)).withStatusBarDisabled().withBuiltInErrorPageDisabled());
        if (juce::WebBrowserComponent::areOptionsSupported (o))
        {
            auto* b = new juce::WebBrowserComponent (o);
            setContentOwned (b, false);
            b->goToURL (url + "?window");
            setResizeLimits (1100, 640, 10000, 10000);
            centreWithSize (1440, 900);
            setFullScreen (true);
            setVisible (true);
            startTimer (12000);
            return;
        }
       #endif
        juce::ignoreUnused (folder);
        cantShow ("This PC is missing Microsoft's WebView2, which draws the mixer in this window.");
        setVisible (true);
    }
    void closeButtonPressed() override
    {
        if (! mixer.soundIsOn()) { juce::JUCEApplication::getInstance()->systemRequestedQuit(); return; }
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Sound is on")
            .withMessage (mixer.host ? "Closing this stops everything it sends back to the desk. Bring the dry vocals up on the desk first." : "Closing the mixer stops everything the band can hear.").withButton ("Close it").withButton ("Keep going").withAssociatedComponent (this),
            [] (int r) { if (r == 1) juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
    }
private:
    // The mixer should have shown up by now. An empty box is no use to anyone, so say what to do.
    void timerCallback() override { stopTimer(); if (server.inWindow() == 0) cantShow ("The mixer didn't load in this window."); }

    struct Help : juce::Component
    {
        Help (const String& why, const String& url, bool webView)
        {
            text.setText (webView ? why + "\n\nGet WebView2 from Microsoft, install it, then open this program again. Until then, the mixer works in a browser. Keep this window open: it's what makes the sound." : why, juce::dontSendNotification);
            text.setFont (juce::FontOptions (17.0f));
            text.setJustificationType (juce::Justification::topLeft);
            get.onClick = [] { juce::URL ("https://go.microsoft.com/fwlink/p/?LinkId=2124703").launchInDefaultBrowser(); };
            open.onClick = [url] { juce::URL (url).launchInDefaultBrowser(); };
            addAndMakeVisible (text);
            if (webView) for (auto* c : std::initializer_list<juce::Component*> { &get, &open }) addAndMakeVisible (c);
            setSize (620, 260);
        }
        void resized() override { auto r = getLocalBounds().reduced (24); auto b = r.removeFromBottom (52); get.setBounds (b.removeFromLeft (b.getWidth() / 2).withTrimmedRight (6)); open.setBounds (b.withTrimmedLeft (6)); text.setBounds (r); }
        juce::Label text;
        juce::TextButton get { "Get WebView2" }, open { "Open in a browser" };
    };
    void cantShow (const String& why, bool webView = true)
    {
        if (isFullScreen()) setFullScreen (false);
        setResizeLimits (300, 200, 10000, 10000);
        setContentOwned (new Help (why, url, webView), true);
        centreWithSize (getWidth(), getHeight());
    }
    Mixer& mixer;
    const Server& server;
    const String url;
};

class App : public juce::JUCEApplication
{
public:
    const String getApplicationName() override { return programName(); }
    const String getApplicationVersion() override { return APP_VERSION; }
    // the plugin check runs as a second copy, and so does the pretend one
    bool moreThanOneInstanceAllowed() override { const auto a = getCommandLineParameters(); return a.contains ("--scan-one") || a.contains ("--try-one") || a.contains ("--data") || a.contains ("--mcp") || a.contains ("--watch") || a.contains ("--claude-") || a.contains ("--start-with-windows"); }
    void anotherInstanceStarted (const String&) override { if (window) window->toFront (true); }

    void initialise (const String&) override
    {
        const juce::ArgumentList args ("", getCommandLineParameterArray());
        if (args.containsOption ("--scan-one|--try-one"))
        {
           #if JUCE_WINDOWS
            SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
           #endif
            const auto a = getCommandLineParameterArray();
            if (a.contains ("--try-one")) { trial::child (File (a[a.indexOf ("--try-one") + 1]), File (a[a.indexOf ("--out") + 1])); return; }
            setApplicationReturnValue (Plugins::scanOne (a[a.indexOf ("--scan-one") + 1], File (a[a.indexOf ("--out") + 1])));
            quit();
            return;
        }
        const auto a = getCommandLineParameterArray();
        const auto after = [&] (const char* k) { const int i = a.indexOf (k); return i >= 0 ? a[i + 1] : String(); };
        const bool pretend = a.contains ("--pretend"), host = isHost();
        const auto folder = after ("--data").isNotEmpty() ? File::getCurrentWorkingDirectory().getChildFile (after ("--data"))
                          : File::getSpecialLocation (settingsPlace).getChildFile (String (host ? "0.05 PLUGIN HOST" : "0.05 STUDIO MIX") + (pretend ? " (pretend)" : ""));
        if (a.contains ("--claude-setup") || a.contains ("--claude-remove")) { setApplicationReturnValue (mcp::setUp (a.contains ("--claude-remove"))); quit(); return; }
        if (a.contains ("--mcp")) { setApplicationReturnValue (mcp::run (folder, after ("--port").getIntValue())); quit(); return; }
        if (a.contains ("--start-with-windows")) { setApplicationReturnValue (startup::set (after ("--start-with-windows") == "on", host) ? 0 : 1); quit(); return; }
        if (a.contains ("--watch"))
        {
            const int pid = after ("--watch").getIntValue();
            watcher = std::make_unique<juce::ThreadPool> (1);
            // Ends itself, not by a message: whatever asks every window to close (taskkill, an installer) closes JUCE's hidden
            // one for messages too, and then it would stay for good, holding the program's file.
            watcher->addJob ([pid, folder] { Again::watch (pid, folder); juce::Process::terminate(); });
            return;
        }
        folder.createDirectory();
        juce::Process::setPriority (juce::Process::HighPriority);
        mixer = std::make_unique<Mixer> (folder, pretend, after ("--plugins"), host);
        if (a.contains ("--reopen") || (! pretend && after ("--data").isEmpty())) again = std::make_unique<Again> (*mixer, folder);
        const auto web = after ("--web");
        const auto port = after ("--port");
        server = std::make_unique<Server> (*mixer, folder, port.isEmpty() ? (host ? 8805 : 8775) : port.getIntValue(), web.isEmpty() ? File() : File::getCurrentWorkingDirectory().getChildFile (web), after ("--desk192").getIntValue());
        folder.getChildFile ("port.txt").replaceWithText (String (server->port()));
        if (again && a.contains ("--after-crash")) again->comeBack();
        if (! a.contains ("--no-window")) window = std::make_unique<MainWindow> (*mixer, *server, folder);
    }
    void systemRequestedQuit() override { quit(); }
    void shutdown() override { watcher = nullptr; if (again) again->closing(); window = nullptr; server = nullptr; again = nullptr; mixer = nullptr; }

private:
    std::unique_ptr<juce::ThreadPool> watcher;
    std::unique_ptr<Mixer> mixer;
    std::unique_ptr<Again> again;
    std::unique_ptr<Server> server;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (App)
