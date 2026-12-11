#include "Updater.h"
#include <juce_cryptography/juce_cryptography.h>

#if JUCE_WINDOWS
 #include <windows.h>
 #include <shellapi.h>
#else
 #include <dlfcn.h>
#endif

#ifndef ARS_VERSION
 #define ARS_VERSION "0.0.0"
#endif

namespace
{
const char* kLatestApi = "https://api.github.com/repos/ptigas/chorochronos/releases/latest";

#if JUCE_MAC
const char* kZip = "chorochronos-macos-universal-vst3.zip";
const char* kAuxZip = "chorochronos-macos-universal-au.zip";
#elif JUCE_WINDOWS
const char* kZip = "chorochronos-windows-x64-vst3.zip";
const char* kAuxZip = "";
#else
const char* kZip = "";
const char* kAuxZip = "";
#endif

juce::URL::InputStreamOptions httpOptions()
{
    return juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
        .withExtraHeaders ("User-Agent: chorochronos-updater\r\nAccept: application/vnd.github+json")
        .withConnectionTimeoutMs (10000)
        .withNumRedirectsToFollow (8);
}

bool download (const juce::String& url, juce::MemoryBlock& out, std::atomic<float>* progress, float p0, float p1)
{
    auto in = juce::URL (url).createInputStream (httpOptions());
    if (in == nullptr) return false;
    const auto total = in->getTotalLength();
    out.reset();
    juce::MemoryOutputStream mo (out, false);
    char buf[1 << 16];
    for (;;)
    {
        const int n = in->read (buf, sizeof (buf));
        if (n <= 0) break;
        mo.write (buf, (size_t) n);
        if (progress != nullptr && total > 0) progress->store (p0 + (p1 - p0) * (float) mo.getDataSize() / (float) total);
    }
    mo.flush();
    return out.getSize() > 0;
}

// the plugin binary this code lives in
juce::File ownModule()
{
#if JUCE_WINDOWS
    HMODULE h = nullptr;
    if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) &ownModule, &h))
    {
        wchar_t path[MAX_PATH * 4] {};
        if (GetModuleFileNameW (h, path, (DWORD) (sizeof (path) / sizeof (path[0])))) return juce::File (juce::String (path));
    }
    return {};
#else
    Dl_info info {};
    if (dladdr ((const void*) &ownModule, &info) != 0 && info.dli_fname != nullptr) return juce::File (juce::String::fromUTF8 (info.dli_fname));
    return {};
#endif
}

// enclosing plugin bundle (.vst3 / .component) of a file inside it
juce::File bundleOf (juce::File f)
{
    for (; f.exists() && ! f.isRoot(); f = f.getParentDirectory())
        if (f.hasFileExtension ("vst3") || f.hasFileExtension ("component")) return f;
    return {};
}

// every plugin bundle in an unpacked package (not descending into bundles)
juce::Array<juce::File> bundlesIn (const juce::File& dir)
{
    juce::Array<juce::File> out;
    if (! dir.isDirectory()) return out;
    for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findDirectories))
    {
        const auto f = e.getFile();
        if (f.hasFileExtension ("vst3") || f.hasFileExtension ("component")) out.add (f);
        else out.addArray (bundlesIn (f));
    }
    return out;
}

const char* kProducts[] = { "Chorochronos Source", "Chorochronos Room", "Chorochronos Scatter", "Chorochronos Ring",
                               "Chorochronos Drift", "Chorochronos Ricochet", "Chorochronos Swarm", "Chorochronos Spectral" };

// is one of the plugins of this release missing next to the running one?
bool companionsMissing()
{
    const auto b = bundleOf (ownModule());
    if (! b.exists()) return false;
    for (auto p : kProducts)
        if (! b.getSiblingFile (juce::String (p) + "." + b.getFileExtension()).exists()) return true;
    return false;
}

juce::File findBundle (const juce::File& dir, const juce::String& name)
{
    for (const auto& e : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findDirectories))
        if (e.getFile().getFileName() == name) return e.getFile();
    return {};
}
} // namespace

Updater& Updater::get()
{
    static Updater u;
    return u;
}

juce::String Updater::currentVersion()
{
    if (auto* v = std::getenv ("ARS_FAKE_VERSION")) return v;   // tests only
    return ARS_VERSION;
}

void Updater::cleanupPrevious()
{
    static std::once_flag once;
    std::call_once (once, []
    {
       #if JUCE_WINDOWS
        if (auto b = bundleOf (ownModule()); b.exists())
            for (const auto& e : juce::RangedDirectoryIterator (b, true, "*.old", juce::File::findFiles))
                e.getFile().deleteFile();   // fails harmlessly for files still in use / without rights
       #else
        auto attic = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Caches/Chorochronos/previous");
        for (const auto& e : juce::RangedDirectoryIterator (attic, false, "*", juce::File::findDirectories))
            if (juce::Time::getCurrentTime() - e.getFile().getCreationTime() > juce::RelativeTime::days (2))
                e.getFile().deleteRecursively();
       #endif
    });
}

int Updater::compareVersions (const juce::String& a, const juce::String& b)
{
    auto parts = [] (juce::String v)
    {
        v = v.trim().trimCharactersAtStart ("vV");
        auto t = juce::StringArray::fromTokens (v.upToFirstOccurrenceOf ("-", false, false), ".", "");
        std::array<int, 3> n { 0, 0, 0 };
        for (int i = 0; i < 3 && i < t.size(); ++i) n[(size_t) i] = t[i].getIntValue();
        return n;
    };
    const auto x = parts (a), y = parts (b);
    for (size_t i = 0; i < 3; ++i)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

Updater::Updater() : juce::Thread ("chorochronos updater") {}

Updater::~Updater() { stopThread (5000); }

juce::PropertiesFile& Updater::settings()
{
    std::lock_guard<std::mutex> lk (m);
    if (props == nullptr)
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "settings";
        o.filenameSuffix = ".xml";
        o.folderName = "Chorochronos";
        o.osxLibrarySubFolder = "Application Support";
        props = std::make_unique<juce::PropertiesFile> (o);
    }
    return *props;
}

bool Updater::autoCheck() const { return const_cast<Updater*> (this)->settings().getBoolValue ("autoUpdateCheck", true); }
void Updater::setAutoCheck (bool on) { settings().setValue ("autoUpdateCheck", on); settings().saveIfNeeded(); }

juce::String Updater::latestVersion() const { std::lock_guard<std::mutex> lk (m); return latest; }
juce::String Updater::message() const { std::lock_guard<std::mutex> lk (m); return msg; }

void Updater::setState (State s, const juce::String& message)
{
    {
        std::lock_guard<std::mutex> lk (m);
        msg = message;
    }
    st.store (s);
}

void Updater::checkIfDue()
{
    if (std::getenv ("CHORO_NO_UPDATE_CHECK") != nullptr) return;   // tests / screenshots
    if (! autoCheck() || isThreadRunning() || st.load() == State::available || st.load() == State::installed) return;
    const auto last = settings().getValue ("lastUpdateCheck").getLargeIntValue();
    if (juce::Time::currentTimeMillis() - last < 24LL * 3600 * 1000) return;
    checkNow();
    manual.store (false);
}

void Updater::checkNow()
{
    if (isThreadRunning() || st.load() == State::downloading) return;
    job.store (1);
    manual.store (true);
    setState (State::checking);
    startThread();
}

void Updater::install()
{
    if (isThreadRunning() || st.load() != State::available) return;
    job.store (2);
    prog.store (0);
    setState (State::downloading, "downloading");
    startThread();
}

void Updater::later() { if (st.load() == State::available || st.load() == State::failed || st.load() == State::upToDate) setState (State::idle); }

void Updater::skip()
{
    settings().setValue ("skippedVersion", latestVersion());
    settings().saveIfNeeded();
    setState (State::idle);
}

void Updater::run()
{
    if (job.load() == 1)
    {
        doCheck();
        if (! manual.load() && (st.load() == State::upToDate || st.load() == State::failed)) setState (State::idle);   // quiet
    }
    else if (job.load() == 2) doInstall();
}

void Updater::doCheck()
{
    settings().setValue ("lastUpdateCheck", juce::String (juce::Time::currentTimeMillis()));
    settings().saveIfNeeded();
    auto in = juce::URL (kLatestApi).createInputStream (httpOptions());
    if (in == nullptr) { setState (State::failed, "could not reach GitHub"); return; }
    const auto json = juce::JSON::parse (in->readEntireStreamAsString());
    const auto tag = json.getProperty ("tag_name", {}).toString();
    if (tag.isEmpty())
    {
        if (json.getProperty ("message", {}).toString() == "Not Found") setState (State::upToDate, "no releases yet");
        else setState (State::failed, "no release information");
        return;
    }

    juce::String z, zs, a, as;
    if (auto* assets = json.getProperty ("assets", {}).getArray())
        for (auto& asset : *assets)
        {
            const auto name = asset.getProperty ("name", {}).toString(), url = asset.getProperty ("browser_download_url", {}).toString();
            if (name == kZip) z = url;
            else if (name == juce::String (kZip) + ".sha256") zs = url;
            else if (juce::String (kAuxZip).isNotEmpty() && name == kAuxZip) a = url;
            else if (juce::String (kAuxZip).isNotEmpty() && name == juce::String (kAuxZip) + ".sha256") as = url;
        }
    {
        std::lock_guard<std::mutex> lk (m);
        latest = tag.trimCharactersAtStart ("vV");
        zipUrl = z; shaUrl = zs; auxZipUrl = a; auxShaUrl = as;
    }
    const int cmp = compareVersions (tag, currentVersion());
    const bool newer = cmp > 0 || (cmp == 0 && companionsMissing());   // also offers Source / Room to legacy installs
    const bool skipped = settings().getValue ("skippedVersion") == tag.trimCharactersAtStart ("vV");
    if (! newer) { setState (State::upToDate, "up to date"); return; }
    if (z.isEmpty() || zs.isEmpty()) { setState (State::failed, "release " + tag + " has no build for this platform"); return; }
    setState (skipped ? State::idle : State::available);
}

void Updater::doInstall()
{
    juce::String z, zs, a, as;
    {
        std::lock_guard<std::mutex> lk (m);
        z = zipUrl; zs = shaUrl; a = auxZipUrl; as = auxShaUrl;
    }
    const auto work = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("chorochronos-update-" + juce::String (juce::Time::currentTimeMillis()));
    work.createDirectory();

    // download + verify + unzip each package
    auto fetch = [&] (const juce::String& url, const juce::String& sha, float p0, float p1, juce::File& unzipped) -> bool
    {
        juce::MemoryBlock zip, hash;
        if (! download (url, zip, &prog, p0, p1)) { setState (State::failed, "download failed"); return false; }
        if (! download (sha, hash, nullptr, 0, 0)) { setState (State::failed, "checksum download failed"); return false; }
        const auto expected = hash.toString().trim().upToFirstOccurrenceOf (" ", false, false).toLowerCase();
        const auto actual = juce::SHA256 (zip).toHexString().toLowerCase();
        if (expected.length() != 64 || expected != actual) { setState (State::failed, "checksum mismatch - update rejected"); return false; }
        auto zf = work.getChildFile (juce::URL (url).getFileName());
        zf.replaceWithData (zip.getData(), zip.getSize());
        unzipped = work.getChildFile (zf.getFileNameWithoutExtension());
        unzipped.createDirectory();
       #if JUCE_MAC
        juce::ChildProcess p;   // ditto keeps permissions and code signatures intact
        if (! p.start (juce::StringArray { "/usr/bin/ditto", "-x", "-k", zf.getFullPathName(), unzipped.getFullPathName() })
            || ! p.waitForProcessToFinish (60000) || p.getExitCode() != 0)
        { setState (State::failed, "could not unpack the update"); return false; }
       #else
        juce::ZipFile zfile (zf);
        if (zfile.uncompressTo (unzipped).failed()) { setState (State::failed, "could not unpack the update"); return false; }
       #endif
        return true;
    };

    juce::File pkgMain, pkgAux;
    if (! fetch (z, zs, 0.0f, a.isNotEmpty() ? 0.6f : 0.9f, pkgMain)) return;
    if (a.isNotEmpty() && as.isNotEmpty() && ! fetch (a, as, 0.6f, 0.9f, pkgAux)) return;

    // install every plugin in the packages: replace the installed copy, or add it next to its siblings
    const auto running = bundleOf (ownModule());
    auto fresh = bundlesIn (pkgMain);
    fresh.addArray (bundlesIn (pkgAux));
    if (fresh.isEmpty()) { setState (State::failed, "the update package is empty"); return; }
    auto folderFor = [&] (const juce::File& b) -> juce::File
    {
        if (installRootOverride.isDirectory())
        {
            if (auto t = findBundle (installRootOverride, b.getFileName()); t.exists()) return t.getParentDirectory();
            for (auto& other : bundlesIn (installRootOverride))
                if (other.getFileExtension() == b.getFileExtension()) return other.getParentDirectory();
            return installRootOverride;
        }
        if (running.exists() && running.getFileExtension() == b.getFileExtension()) return running.getParentDirectory();
       #if JUCE_MAC
        return juce::File (b.hasFileExtension ("component") ? "~/Library/Audio/Plug-Ins/Components" : "~/Library/Audio/Plug-Ins/VST3");
       #else
        return running.exists() ? running.getParentDirectory() : juce::File();
       #endif
    };

    int done = 0;
    for (auto& src : fresh)
    {
        const auto dir = folderFor (src);
        if (! dir.isDirectory()) continue;
        const auto t = dir.getChildFile (src.getFileName());
       #if JUCE_WINDOWS
        // try in-process: rename every existing file (works even for the loaded DLL), copy the new tree in
        bool ok = true;
        if (t.exists())
            for (const auto& e : juce::RangedDirectoryIterator (t, true, "*", juce::File::findFiles))
                if (! e.getFile().hasFileExtension ("old"))
                    ok = e.getFile().moveFileTo (e.getFile().withFileExtension (e.getFile().getFileExtension() + ".old")) && ok;
        if (ok) ok = src.copyDirectoryTo (t);
        if (! ok)
        {
            // needs administrator rights: one elevated PowerShell step
            auto script = work.getChildFile ("install.ps1");
            script.replaceWithText ("$ErrorActionPreference = 'Stop'\r\n"
                                    "$src = '" + src.getFullPathName().replace ("'", "''") + "'\r\n"
                                    "$dst = '" + t.getFullPathName().replace ("'", "''") + "'\r\n"
                                    "if (Test-Path $dst) { Get-ChildItem -Recurse -File $dst | Where-Object { $_.Extension -ne '.old' } | ForEach-Object { Rename-Item -LiteralPath $_.FullName -NewName ($_.Name + '.old') -Force } }\r\n"
                                    "New-Item -ItemType Directory -Force $dst | Out-Null\r\n"
                                    "Copy-Item -Recurse -Force (Join-Path $src '*') $dst\r\n");
            const auto params = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + script.getFullPathName() + "\"";
            SHELLEXECUTEINFOW sei {};
            sei.cbSize = sizeof (sei);
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpVerb = L"runas";
            sei.lpFile = L"powershell.exe";
            sei.lpParameters = params.toWideCharPointer();
            sei.nShow = SW_HIDE;
            if (! ShellExecuteExW (&sei) || sei.hProcess == nullptr) { setState (State::failed, "administrator permission was not granted"); return; }
            WaitForSingleObject (sei.hProcess, 120000);
            DWORD code = 1;
            GetExitCodeProcess (sei.hProcess, &code);
            CloseHandle (sei.hProcess);
            if (code != 0) { setState (State::failed, "installer step failed (" + juce::String ((int) code) + ")"); return; }
        }
       #else
        // swap by rename: the host keeps using the loaded (moved) copy until it restarts
        auto staged = t.getSiblingFile ("." + t.getFileName() + ".new");
        staged.deleteRecursively();
        if (! src.moveFileTo (staged) && ! src.copyDirectoryTo (staged)) { setState (State::failed, "could not stage " + t.getFileName()); return; }
        if (t.exists())
        {
            auto attic = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Caches/Chorochronos/previous");
            attic.createDirectory();
            auto old = attic.getChildFile (t.getFileName() + "." + juce::String (juce::Time::currentTimeMillis()));
            if (! t.moveFileTo (old)) { staged.deleteRecursively(); setState (State::failed, "no permission to replace " + t.getFullPathName()); return; }
            if (! staged.moveFileTo (t)) { old.moveFileTo (t); setState (State::failed, "could not install " + t.getFileName()); return; }
        }
        else if (! staged.moveFileTo (t)) { staged.deleteRecursively(); setState (State::failed, "could not install " + t.getFileName()); return; }
       #endif
        ++done;
    }
    if (done == 0) { setState (State::failed, "could not find where the plugins are installed"); return; }
    work.deleteRecursively();
    prog.store (1.0f);
    setState (State::installed, "installed - restart your DAW to load v" + latestVersion());
}
