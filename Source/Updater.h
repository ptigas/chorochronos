#pragma once
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <atomic>
#include <mutex>

// Checks GitHub releases for a newer version, downloads the build for this platform, verifies its
// SHA-256 (published by CI next to each zip) and installs it next to the running plugin:
//   macOS   - the bundle(s) are swapped by rename (safe while loaded); old copies go to ~/Library/Caches
//   Windows - files in use are renamed to *.old and the new ones copied in; if the folder needs admin
//             rights (Program Files) a single elevated PowerShell step does it (one UAC prompt)
// The new version is loaded the next time the host starts. One shared instance per process.
class Updater : private juce::Thread
{
public:
    enum class State { idle, checking, upToDate, available, downloading, installed, failed };

    static Updater& get();
    static juce::String currentVersion();
    static void cleanupPrevious();   // remove copies left by earlier updates (call once at load)
    static int compareVersions (const juce::String& a, const juce::String& b);   // <0, 0, >0

    void checkIfDue();        // at most once per 24 h, if auto-check is on
    void checkNow();
    void install();
    void later();             // hide until the next check
    void skip();              // never offer this version again

    bool autoCheck() const;
    void setAutoCheck (bool);

    State state() const { return st.load(); }
    juce::String latestVersion() const;
    juce::String message() const;
    float progress() const { return prog.load(); }

    // for tests: install into this folder instead of next to the running plugin
    juce::File installRootOverride;

private:
    Updater();
    ~Updater() override;
    void run() override;
    void doCheck();
    void doInstall();
    void setState (State, const juce::String& msg = {});
    juce::PropertiesFile& settings();

    std::atomic<State> st { State::idle };
    std::atomic<float> prog { 0 };
    std::atomic<int> job { 0 };   // 1 = check, 2 = install
    std::atomic<bool> manual { false };   // only manual checks report 'up to date' / errors
    mutable std::mutex m;
    juce::String latest, msg, zipUrl, shaUrl, auxZipUrl, auxShaUrl;
    std::unique_ptr<juce::PropertiesFile> props;
};
