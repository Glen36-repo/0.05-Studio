// Serves the screen and passes its changes on. This PC only.
#pragma once
#include "Mixer.h"
#include <httplib.h>
#include <thread>

class Server
{
public:
    Server (Mixer&, int port, juce::File webFolder);    // webFolder: serve the screen from here while working on it
    ~Server();
    int port() const { return at; }
    int inWindow() const { return windowed; }           // times the program's own window has shown the screen
    int phones (bool on);                               // the separate, limited way in for the band's phones. Returns its port
private:
    juce::var loudest (double secs);
    Mixer& mixer;
    httplib::Server http;
    std::thread thread;
    int at = 0;
    std::unique_ptr<httplib::Server> way;
    std::thread wayThread;
    std::atomic<int> windowed { 0 }, screens { 0 };      // times the screen has been opened
};
