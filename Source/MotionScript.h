#pragma once
#include <juce_javascript/juce_javascript.h>
#include <atomic>
#include <memory>
#include "Layout.h"

// Live-coded source motion. The user writes JavaScript defining
//     function pos(t, beat, bpm) { return { x: .., y: .., spread: .., gain: .., rolloff: .. }; }
// (an [x, y] array also works). It is evaluated at control rate from the audio thread
// (QuickJS, max 5 ms per call), following Live's transport.
class MotionScript
{
public:
    struct Out
    {
        float x = 0, y = 0, z = 1.2f;
        bool hasXY = false, hasZ = false, hasSpread = false, hasGain = false, hasRolloff = false;
        float spread = 0.8f, gainDb = 0, rolloff = 24;
    };

    static juce::String defaultCode();
    static juce::String prelude (const Layout&);

    // pathDecl: JavaScript defining PATH (the drawn path) for the path() helper
    juce::Result compile (const juce::String& userCode, const Layout&, const juce::String& pathDecl = "var PATH = null;");   // message thread
    bool eval (double t, double beat, double bpm, Out& out);              // audio thread (never blocks)
    bool isReady() const { return ready.load(); }
    juce::String lastError() const;
    void clearRuntimeError();

private:
    std::unique_ptr<juce::JavascriptEngine> engine;
    juce::SpinLock lock;
    std::atomic<bool> ready { false };
    mutable juce::SpinLock errLock;
    juce::String runtimeError, compileError;
};
