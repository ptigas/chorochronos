#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <memory>

// Small HTTPS server (macOS Network.framework) that serves the phone head-tracker page and
// receives head orientation from it. Motion sensors in phone browsers require a secure context,
// hence HTTPS with a self-signed certificate generated on first use.
//   GET  /        -> page
//   GET  /state   -> JSON (layout, listener, sources) from the state callback
//   POST /ypr     -> body "yaw pitch roll" (degrees)
//   POST /move    -> body "fwd right dt" (walk relative to the facing direction)
class PhoneServer
{
public:
    struct Callbacks
    {
        std::function<void (float, float, float)> onYpr;   // called on the server queue
        std::function<juce::String()> state;               // called on the server queue
        std::function<juce::String()> page;
        std::function<void (float, float, float)> onMove;   // fwd, right, dt (s)
    };

    PhoneServer();
    ~PhoneServer();
    bool start (int port, Callbacks, juce::String& error);
    void stop();
    bool isRunning() const;
    int port() const;
    juce::String url() const;
    static juce::String lanAddress();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
