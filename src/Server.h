// Serves the screen and passes its changes on. This PC only.
#pragma once
#include "Mixer.h"
#include "Desk192.h"
#include "Speakers.h"
#include "Update.h"
#include "Tablet.h"
#include <httplib.h>
#include <thread>

class Server
{
public:
    Server (Mixer&, const juce::File& data, int port, juce::File webFolder, int port192 = 0, int tabletPort = Tablet::port);    // webFolder: serve the screen from here while working on it. port192: a made-up Studio 192, for tests
    ~Server();
    int port() const { return at; }
    int inWindow() const { return windowed; }           // times the program's own window has shown the screen
    int phones (bool on);                               // the separate, limited way in for the band's phones. Returns its port
private:
    juce::var loudest (double secs);
    juce::String switchSpeakers (bool on);               // returns what went wrong, or nothing
    Mixer& mixer;
    Desk192 desk;
    Speakers speakers;
    Update update;
    std::unique_ptr<Tablet> tablet;                      // the Plugin Host's only
    juce::CriticalSection switching;                     // one at a time
    bool real192;                                        // a pretend mixer never touches the real one
    httplib::Server http;
    std::thread thread;
    int at = 0;
    std::unique_ptr<httplib::Server> way;
    std::thread wayThread;
    std::atomic<int> windowed { 0 }, screens { 0 };      // times the screen has been opened
};
