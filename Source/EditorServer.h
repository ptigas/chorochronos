#pragma once
#include <juce_core/juce_core.h>
#include <functional>

// Serves the layout editor (editor/ in the repo, embedded as BinaryData) on http://127.0.0.1:<port>/editor/
// and accepts layouts posted back from it. Loopback only; POSTs must be JSON from the editor's own origin.
class EditorServer : private juce::Thread
{
public:
    struct Callbacks
    {
        std::function<juce::String()> layoutJson;                       // current layout (any thread)
        std::function<juce::String (const juce::String&)> onLayout;     // returns "" or an error (any thread)
    };

    EditorServer() : juce::Thread ("Chorochronos layout editor") {}
    ~EditorServer() override { stop(); }

    bool start (Callbacks);          // picks a free port in 8490..8499
    void stop();
    bool isRunning() const { return port > 0; }
    juce::String url() const { return port > 0 ? "http://127.0.0.1:" + juce::String (port) + "/editor/" : juce::String(); }

    // what the server answers for a request (exposed for tests)
    struct Response { int status = 200; juce::String type; juce::MemoryBlock body; };
    Response handle (const juce::String& method, const juce::String& path, const juce::StringPairArray& headers, const juce::String& body);

private:
    void run() override;
    void serve (juce::StreamingSocket&);
    Callbacks cb;
    std::unique_ptr<juce::StreamingSocket> listener;
    int port = 0;
};
