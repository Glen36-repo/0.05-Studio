#include "Server.h"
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

// The mixer's window. On Windows the screen is shown inside it; elsewhere it's opened in a browser.
class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (Mixer& m, const String& url, const File& folder)
        : DocumentWindow ("0.05 Studio Mix Live", juce::Colour (0xff08080b), allButtons), mixer (m)
    {
        setUsingNativeTitleBar (true);
       #if JUCE_WEB_BROWSER
        const auto o = juce::WebBrowserComponent::Options().withBackend (juce::WebBrowserComponent::Options::Backend::webview2).withKeepPageLoadedWhenBrowserIsHidden()
            .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2().withUserDataFolder (folder.getChildFile ("window")).withBackgroundColour (juce::Colour (0xff08080b)).withStatusBarDisabled().withBuiltInErrorPageDisabled());
        if (juce::WebBrowserComponent::areOptionsSupported (o))
        {
            auto* b = new juce::WebBrowserComponent (o);
            setContentOwned (b, false);
            b->goToURL (url);
        }
        else
       #endif
        {
            juce::ignoreUnused (folder);
            auto* t = new juce::TextButton ("Open the mixer in a browser");
            t->onClick = [url] { juce::URL (url).launchInDefaultBrowser(); };
            t->setSize (420, 120);
            setContentOwned (t, true);
        }
        setResizable (true, false);
        setResizeLimits (1100, 640, 10000, 10000);
        centreWithSize (1440, 900);
       #if JUCE_WINDOWS
        setFullScreen (true);
       #endif
        setVisible (true);
    }
    void closeButtonPressed() override
    {
        if (! mixer.soundIsOn()) { juce::JUCEApplication::getInstance()->systemRequestedQuit(); return; }
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle ("Sound is on")
            .withMessage ("Closing the mixer stops everything the band can hear.").withButton ("Close it").withButton ("Keep going").withAssociatedComponent (this),
            [] (int r) { if (r == 1) juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
    }
private:
    Mixer& mixer;
};

class App : public juce::JUCEApplication
{
public:
    const String getApplicationName() override { return "0.05 Studio Mix Live"; }
    const String getApplicationVersion() override { return APP_VERSION; }
    // the plugin check runs as a second copy, and so does the pretend one
    bool moreThanOneInstanceAllowed() override { const auto a = getCommandLineParameters(); return a.contains ("--scan-one") || a.contains ("--data"); }
    void anotherInstanceStarted (const String&) override { if (window) window->toFront (true); }

    void initialise (const String&) override
    {
        const juce::ArgumentList args ("", getCommandLineParameterArray());
        if (args.containsOption ("--scan-one"))
        {
           #if JUCE_WINDOWS
            SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
           #endif
            const auto a = getCommandLineParameterArray();
            setApplicationReturnValue (Plugins::scanOne (a[a.indexOf ("--scan-one") + 1], File (a[a.indexOf ("--out") + 1])));
            quit();
            return;
        }
        const auto a = getCommandLineParameterArray();
        const auto after = [&] (const char* k) { const int i = a.indexOf (k); return i >= 0 ? a[i + 1] : String(); };
        const bool pretend = a.contains ("--pretend");
        const auto folder = after ("--data").isNotEmpty() ? File::getCurrentWorkingDirectory().getChildFile (after ("--data"))
                          : File::getSpecialLocation (settingsPlace).getChildFile (pretend ? "0.05 STUDIO MIX (pretend)" : "0.05 STUDIO MIX");
        folder.createDirectory();
        juce::Process::setPriority (juce::Process::HighPriority);
        mixer = std::make_unique<Mixer> (folder, pretend, after ("--plugins"));
        const auto web = after ("--web");
        const auto port = after ("--port");
        server = std::make_unique<Server> (*mixer, port.isEmpty() ? 8775 : port.getIntValue(), web.isEmpty() ? File() : File::getCurrentWorkingDirectory().getChildFile (web));
        folder.getChildFile ("port.txt").replaceWithText (String (server->port()));
        if (! a.contains ("--no-window")) window = std::make_unique<MainWindow> (*mixer, "http://127.0.0.1:" + String (server->port()) + "/", folder);
    }
    void systemRequestedQuit() override { quit(); }
    void shutdown() override { window = nullptr; server = nullptr; mixer = nullptr; }

private:
    std::unique_ptr<Mixer> mixer;
    std::unique_ptr<Server> server;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (App)
