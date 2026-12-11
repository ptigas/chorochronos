#include <set>
#include <array>
#include <tuple>
#include <functional>
// Offline harness: one Source + one Room instance, pink noise, writes binaural WAVs for analysis.
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/Emitter.h"
#include "../Source/Updater.h"

static void setP (ARSProcessor& p, const char* id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (auto* mode = std::getenv ("ARS_UPDATE_TEST"))   // "check" or "install:<plugin folder>"
    {
        auto& u = Updater::get();
        auto name = [] (Updater::State st)
        {
            const char* n[] = { "idle", "checking", "upToDate", "available", "downloading", "installed", "failed" };
            return n[(int) st];
        };
        auto wait = [&] { for (int i = 0; i < 1200 && (u.state() == Updater::State::checking || u.state() == Updater::State::downloading); ++i) juce::Thread::sleep (100); };
        std::printf ("current v%s\n", Updater::currentVersion().toRawUTF8());
        u.checkNow(); wait();
        std::printf ("check: %s  latest=%s  %s\n", name (u.state()), u.latestVersion().toRawUTF8(), u.message().toRawUTF8());
        const juce::String m (mode);
        if (m.startsWith ("install:") && u.state() == Updater::State::available)
        {
            u.installRootOverride = juce::File (m.fromFirstOccurrenceOf ("install:", false, false));
            u.install(); wait();
            std::printf ("install: %s  %s\n", name (u.state()), u.message().toRawUTF8());
        }
        return 0;
    }
    if (auto* recDir = std::getenv ("ARS_RECORD"))   // record 2 s in both modes
    {
        const double fs = 48000; const int B = 512;
        ARSProcessor room, src;
        setP (room, "role", 1.0f); room.syncRole(); src.syncRole();
        setP (src, "x", 0.0f); setP (src, "y", 4.7f); setP (src, "rolloff", 24.0f);
        src.prepareToPlay (fs, B); room.prepareToPlay (fs, B); room.waitForModel (60000);
        juce::Random rnd (5);
        juce::AudioBuffer<float> sb (2, B), rb (2, B);
        juce::MidiBuffer midi;
        for (int mode = 0; mode < 2; ++mode)
        {
            const bool split = mode == 1;
            juce::File t (juce::String (recDir) + (split ? "/take_test" : "/speakers16_test.wav"));
            if (! room.recorder.start (t, fs, 16, split)) { std::printf ("start failed\n"); return 1; }
            for (int blk = 0; blk < (int) (2 * fs / B); ++blk)
            {
                for (int i = 0; i < B; ++i) { const float v = (rnd.nextFloat() * 2 - 1) * 0.05f; sb.setSample (0, i, v); sb.setSample (1, i, v); }
                src.processBlock (sb, midi);
                rb.clear();
                room.processBlock (rb, midi);
            }
            room.recorder.stop();
            std::printf ("%s: %.2f s -> %s\n", split ? "split" : "interleaved", room.recorder.seconds(), t.getFullPathName().toRawUTF8());
        }
        return 0;
    }
    if (auto* snapDir = std::getenv ("ARS_SNAPSHOT"))   // render the real editor windows to PNG
    {
        const double fs = 48000; const int B = 512;
        ARSProcessor::presentAsFixedRole = true;
        setenv ("CHORO_NO_UPDATE_CHECK", "1", 1);
        setenv ("CHORO_SCREENSHOT_URL", "https://192.168.1.20:8443/", 1);
        ARSProcessor room;
        setP (room, "role", 1.0f);
        room.syncRole();
        const char* names[] = { "Bongo 1 martillo", "Bongo 2 hembra", "Bongo 3 slaps", "Bongo 4 downbeat", "Bongo 5 call", "Bongo 6 answer", "Bongo 7 rolls", "Bongo 8 ghosts" };
        const float pos[][2] = { { 2.3f, 1.2f }, { 5.5f, 2.8f }, { -5.5f, 2.8f }, { -5.5f, -4.7f }, { 5.5f, -4.7f }, { -6.4f, 0.0f }, { 6.4f, 0.0f }, { 0.0f, -4.2f } };
        const float lvl[] = { 0.4f, 0.25f, 0.3f, 0.0f, 0.15f, 0.0f, 0.1f, 0.05f };
        std::vector<std::unique_ptr<ARSProcessor>> srcs;
        for (int i = 0; i < 8; ++i)
        {
            auto p = std::make_unique<ARSProcessor>();
            p->syncRole();
            juce::AudioProcessor::TrackProperties tp; tp.name = juce::String (names[i]);
            p->updateTrackProperties (tp);
            setP (*p, "x", pos[i][0]); setP (*p, "y", pos[i][1]); setP (*p, "rolloff", 12.0f);
            p->prepareToPlay (fs, B);
            p->tickForTesting();
            srcs.push_back (std::move (p));
        }
        setP (room, "ly", 0.8f); setP (room, "yaw", -20.0f); setP (room, "dlaw", 12.0f);
        room.prepareToPlay (fs, B);
        room.tickForTesting();
        room.waitForModel (60000);
        juce::Random rnd (2);
        juce::AudioBuffer<float> sb (2, B), rb (2, B);
        juce::MidiBuffer midi;
        for (int blk = 0; blk < 40; ++blk)
        {
            for (int i = 0; i < 8; ++i)
            {
                for (int t = 0; t < B; ++t) { const float v = (rnd.nextFloat() * 2 - 1) * lvl[i]; sb.setSample (0, t, v); sb.setSample (1, t, v); }
                srcs[(size_t) i]->processBlock (sb, midi);
            }
            rb.clear();
            room.processBlock (rb, midi);
        }
        room.tickForTesting();
        auto snap = [&] (ARSProcessor& p, const juce::String& file)
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
            if (auto* e = dynamic_cast<ARSEditor*> (ed.get())) { e->refreshForTesting(); e->refreshForTesting(); }
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
            juce::File f (juce::String (snapDir) + "/" + file);
            f.deleteFile();
            juce::FileOutputStream os (f);
            juce::PNGImageFormat().writeImageToStream (img, os);
            std::printf ("wrote %s (%dx%d)\n", f.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
        };
        snap (room, "room.png");
        srcs[0]->setScript (MotionScript::defaultCode());
        snap (*srcs[0], "source.png");
        setP (room, "monitor", 1.0f);
        for (int blk = 0; blk < 20; ++blk) { rb.clear(); for (auto& sp : srcs) { for (int t = 0; t < B; ++t) { const float v = (rnd.nextFloat() * 2 - 1) * 0.2f; sb.setSample (0, t, v); sb.setSample (1, t, v); } sp->processBlock (sb, midi); } room.processBlock (rb, midi); }
        room.tickForTesting();
        snap (room, "room_direct.png");
        {
            EmitterProcessor sc (EmitterProcessor::Kind::scatter), rg (EmitterProcessor::Kind::ring);
            juce::AudioProcessor::TrackProperties tps; tps.name = juce::String ("Bongo cloud"); sc.updateTrackProperties (tps);
            juce::AudioProcessor::TrackProperties tpr; tpr.name = juce::String ("Drone ring"); rg.updateTrackProperties (tpr);
            for (auto* e : { &sc, &rg }) { e->prepareToPlay (fs, B); e->tickForTesting(); }
            for (int blk = 0; blk < 120; ++blk)
            {
                for (int t = 0; t < B; ++t) { const float v = (rnd.nextFloat() * 2 - 1) * 0.3f; sb.setSample (0, t, v); sb.setSample (1, t, v); }
                sc.processBlock (sb, midi);
                for (int t = 0; t < B; ++t) { const float v = (rnd.nextFloat() * 2 - 1) * 0.3f; sb.setSample (0, t, v); sb.setSample (1, t, v); }
                rg.processBlock (sb, midi);
                rb.clear(); room.processBlock (rb, midi);
            }
            auto snapE = [&] (EmitterProcessor& e, const juce::String& file)
            {
                std::unique_ptr<juce::AudioProcessorEditor> ed (e.createEditor());
                auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
                juce::File f (juce::String (snapDir) + "/" + file); f.deleteFile();
                juce::FileOutputStream os (f); juce::PNGImageFormat().writeImageToStream (img, os);
                std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
            };
            snapE (sc, "scatter.png");
            snapE (rg, "ring.png");
            for (auto k : { EmitterProcessor::Kind::drift, EmitterProcessor::Kind::ricochet, EmitterProcessor::Kind::swarm, EmitterProcessor::Kind::spectral })
            {
                EmitterProcessor e (k);
                e.prepareToPlay (fs, B); e.tickForTesting();
                for (int blk = 0; blk < 200; ++blk)
                {
                    for (int t = 0; t < B; ++t) { const float v = (blk % 25 == 0 && t < 40 ? 0.9f : 0.0f) + (rnd.nextFloat() * 2 - 1) * 0.15f; sb.setSample (0, t, v); sb.setSample (1, t, v); }
                    e.processBlock (sb, midi);
                    rb.clear(); room.processBlock (rb, midi);
                }
                snapE (e, juce::String (EmitterProcessor::kindName (k)).toLowerCase() + ".png");
            }
        }
        return 0;
    }
    if (auto* secs = std::getenv ("ARS_PHONE_TEST"))   // run only the phone server for N seconds
    {
        PhoneServer server;
        std::atomic<int> ypr { 0 }, moves { 0 };
        PhoneServer::Callbacks cb;
        cb.onYpr = [&] (float, float, float) { ++ypr; };
        cb.onMove = [&] (float, float, float) { ++moves; };
        cb.state = [] { return juce::String ("{\"ok\":true}"); };
        cb.page = [] { return juce::String ("<html>ARS test page</html>"); };
        juce::String err;
        if (! server.start (8455, cb, err)) { std::printf ("start failed: %s\n", err.toRawUTF8()); return 1; }
        std::printf ("listening %s\n", server.url().toRawUTF8()); std::fflush (stdout);
        juce::Thread::sleep ((int) (atof (secs) * 1000));
        server.stop();
        std::printf ("stopped; ypr=%d moves=%d\n", ypr.load(), moves.load());
        return 0;
    }
    if (auto* secs = std::getenv ("ARS_EDITORTEST"))   // serve the layout editor from a Room and report layouts it receives
    {
        ARSProcessor room;
        setP (room, "role", 1.0f);
        room.syncRole();
        room.prepareToPlay (48000.0, 512);
        const auto url = room.openLayoutEditor();
        std::printf ("editor %s\n", url.toRawUTF8()); std::fflush (stdout);
        int seen = room.layoutVersion();
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) (atof (secs) * 1000);
        while (juce::Time::getMillisecondCounter() < end)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            if (room.layoutVersion() != seen)
            {
                seen = room.layoutVersion();
                auto L = room.getLayout();
                int high = 0; for (auto& k : L->speakers) if (k.z > 3) ++high;
                std::printf ("room loaded '%s': %d speakers (%d overhead)\n", L->name.toRawUTF8(), (int) L->speakers.size(), high); std::fflush (stdout);
            }
        }
        return 0;
    }
    if (auto* lf = std::getenv ("ARS_LAYOUT_CHECK"))   // parse a layout file the way the Room does
    {
        Layout L; juce::String err;
        if (! Layout::fromJSON (juce::File (lf).loadFileAsString(), L, err)) { std::printf ("layout error: %s\n", err.toRawUTF8()); return 1; }
        int high = 0; for (auto& k : L.speakers) if (k.z > 3.0f) ++high;
        std::printf ("layout '%s': %d speakers (%d overhead), room x %.1f..%.1f y %.1f..%.1f, ceiling %.1f, %d seats, ch1 hp %.0f Hz\n", L.name.toRawUTF8(), (int) L.speakers.size(), high,
                     L.xMin, L.xMax, L.yMin, L.yMax, L.ceiling, (int) L.seats.size(), L.speakers.empty() ? 0.0f : L.speakers[0].hpHz);
        return 0;
    }
    if (auto* st = std::getenv ("ARS_STATETEST"))   // "<plugin.vst3>|<hex state file>": load a saved VST3 component state into a plugin
    {
        const juce::String arg (st);
        juce::VST3PluginFormat fmt;
        juce::OwnedArray<juce::PluginDescription> found;
        fmt.findAllTypesForFile (found, arg.upToFirstOccurrenceOf ("|", false, false));
        juce::String err;
        auto inst = found.isEmpty() ? nullptr : fmt.createInstanceFromDescription (*found[0], 48000.0, 512, err);
        if (inst == nullptr) { std::printf ("load failed %s\n", err.toRawUTF8()); return 1; }
        juce::MemoryBlock comp;
        comp.loadFromHexString (juce::File (arg.fromFirstOccurrenceOf ("|", false, false)).loadFileAsString());
        juce::XmlElement x ("VST3PluginState");
        x.createNewChildElement ("IComponent")->addTextElement (comp.toBase64Encoding());
        juce::MemoryBlock wrapped;
        juce::AudioProcessor::copyXmlToBinary (x, wrapped);
        inst->setStateInformation (wrapped.getData(), (int) wrapped.getSize());
        for (int k = 0; k < 20; ++k) juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
        for (auto* prm : inst->getParameters())
        {
            const auto nm = prm->getName (40);
            if (nm == "Source X" || nm == "Source Y" || nm == "Script Motion" || nm == "Source Rolloff" || nm == "Source Height")
                std::printf ("%s = %s\n", nm.toRawUTF8(), prm->getCurrentValueAsText().toRawUTF8());
        }
        juce::MemoryBlock out;
        inst->getStateInformation (out);
        juce::String txt;
        if (auto xo = juce::AudioProcessor::getXmlFromBinary (out.getData(), (int) out.getSize()))
            if (auto* ic = xo->getChildByName ("IComponent"))
            {
                juce::MemoryBlock raw;
                raw.fromBase64Encoding (ic->getAllSubText());
                txt = juce::String::fromUTF8 (static_cast<const char*> (raw.getData()), (int) raw.getSize());
                if (auto* dump = std::getenv ("ARS_STATEDUMP")) juce::File (dump).replaceWithData (raw.getData(), raw.getSize());
            }
        auto codeAt = txt.indexOf ("function pos");
        std::printf ("script kept: %s\n", codeAt >= 0 ? txt.substring (codeAt, txt.indexOf (codeAt, "glide") + 60).replace ("&#10;", " ").toRawUTF8() : "NO");
        return 0;
    }
    if (auto* dir = std::getenv ("ARS_HOSTTEST"))   // load the built plugin binaries like a host: does audio cross between them?
    {
        juce::VST3PluginFormat fmt;
        auto load = [&] (const juce::String& name) -> std::unique_ptr<juce::AudioPluginInstance>
        {
            juce::OwnedArray<juce::PluginDescription> found;
            fmt.findAllTypesForFile (found, juce::File (dir).getChildFile (name).getFullPathName());
            if (found.isEmpty()) { std::printf ("could not scan %s\n", name.toRawUTF8()); return nullptr; }
            juce::String err;
            auto inst = fmt.createInstanceFromDescription (*found[0], 48000.0, 512, err);
            if (inst == nullptr) std::printf ("could not load %s: %s\n", name.toRawUTF8(), err.toRawUTF8());
            return inst;
        };
        if (std::getenv ("ARS_HOSTFX"))   // every effect as a built plugin -> the built Room
        {
            auto room = load ("Chorochronos Room.vst3");
            if (! room) return 1;
            room->enableAllBuses(); room->prepareToPlay (48000.0, 512);
            for (auto name : { "Scatter", "Ring", "Drift", "Ricochet", "Swarm", "Spectral" })
            {
                auto fx = load (juce::String ("Chorochronos ") + name + ".vst3");
                if (! fx) return 1;
                fx->enableAllBuses(); fx->prepareToPlay (48000.0, 512);
                for (int k = 0; k < 20; ++k) juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
                juce::AudioBuffer<float> a (2, 512), r (2, 512); juce::MidiBuffer midi; juce::Random rnd (2);
                double e = 0, trackOut = 0;
                for (int k = 0; k < 300; ++k)
                {
                    for (int c = 0; c < 2; ++c) for (int t = 0; t < 512; ++t) a.setSample (c, t, (k % 40 == 0 && t < 64 ? 0.9f : 0.0f) + (rnd.nextFloat() * 2 - 1) * 0.1f);
                    r.clear();
                    fx->processBlock (a, midi); trackOut += a.getRMSLevel (0, 0, 512);
                    room->processBlock (r, midi);
                    if (k > 100) e += r.getRMSLevel (0, 0, 512) * r.getRMSLevel (0, 0, 512);
                }
                std::printf ("built %-9s -> built Room: %.1f dB, its own track output %.3f, latency %d\n", name, 10 * std::log10 (e / 199 + 1e-12), trackOut, fx->getLatencySamples());
                fx->releaseResources();
            }
            return 0;
        }
        auto src = load ("Chorochronos Source.vst3"), room = load ("Chorochronos Room.vst3"), legacy = load ("ARS Spatial.vst3");
        if (! src || ! room || ! legacy) return 1;
        std::printf ("loaded: %s / %s / %s\n", src->getName().toRawUTF8(), room->getName().toRawUTF8(), legacy->getName().toRawUTF8());
        for (auto* p : { src.get(), room.get(), legacy.get() }) { p->enableAllBuses(); p->prepareToPlay (48000.0, 512); }
        juce::Thread::sleep (1500);   // roles register on a timer; HRTF model builds in the background
        for (int k = 0; k < 40 && juce::MessageManager::getInstance()->runDispatchLoopUntil (50); ++k) {}
        auto run = [&] (juce::AudioPluginInstance* s1, juce::AudioPluginInstance* s2, int blocks)
        {
            juce::AudioBuffer<float> a (2, 512), b (2, 512), r (2, 512);
            juce::MidiBuffer midi; juce::Random rnd (5);
            double e = 0, es = 0;
            for (int k = 0; k < blocks; ++k)
            {
                for (int c = 0; c < 2; ++c) for (int t = 0; t < 512; ++t) { a.setSample (c, t, (rnd.nextFloat() * 2 - 1) * 0.1f); b.setSample (c, t, (rnd.nextFloat() * 2 - 1) * 0.1f); }
                r.clear();
                if (s1) s1->processBlock (a, midi);
                if (s2) s2->processBlock (b, midi);
                room->processBlock (r, midi);
                if (s1) for (int t = 0; t < 512; ++t) es += a.getSample (0, t) * a.getSample (0, t);
                if (k > blocks / 2) for (int t = 0; t < 512; ++t) e += r.getSample (0, t) * r.getSample (0, t);
            }
            return std::make_pair (10 * std::log10 (e / (blocks / 2 * 512) + 1e-12), 10 * std::log10 (es / (blocks * 512) + 1e-12));
        };
        for (int k = 0; k < 100; ++k) { juce::MessageManager::getInstance()->runDispatchLoopUntil (100); auto q = run (nullptr, nullptr, 2); (void) q; if (k > 30) break; }
        auto none = run (nullptr, nullptr, 60);
        auto one = run (src.get(), nullptr, 60);
        auto both = run (src.get(), legacy.get(), 60);
        std::printf ("room output: no source %.1f dB | Chorochronos Source %.1f dB (its track out %.1f dB) | + legacy ARS Spatial %.1f dB\n",
                     none.first, one.first, one.second, both.first);
        for (auto* p : { src.get(), room.get(), legacy.get() }) p->releaseResources();
        src.reset(); room.reset(); legacy.reset();
        std::printf ("unloaded cleanly\n");
        return 0;
    }
    if (std::getenv ("ARS_FXALL"))   // every effect at its most demanding: finite output, CPU
    {
        const double fs = 48000.0; const int B = 128;
        ARSProcessor room; setP (room, "role", 1.0f); room.syncRole(); room.prepareToPlay (fs, B); room.waitForModel (60000);
        auto setE = [] (EmitterProcessor& e, const char* id, float v) { if (auto* r = e.apvts.getParameter (id)) r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        using K = EmitterProcessor::Kind;
        for (auto k : { K::scatter, K::ring, K::drift, K::ricochet, K::swarm, K::spectral })
        {
            EmitterProcessor e (k);
            setE (e, "voices", 32); setE (e, "stretch", 2.0f); setE (e, "time", 0.05f); setE (e, "feedback", 0.92f); setE (e, "density", 150);
            setE (e, "sens", 1.0f); setE (e, "bounce", 0.05f); setE (e, "speed", 25); setE (e, "spin", 360); setE (e, "rotate", 360);
            e.prepareToPlay (fs, B); e.tickForTesting();
            juce::AudioBuffer<float> eb (2, B), rb (2, B); juce::MidiBuffer midi; juce::Random rnd (1);
            bool finite = true; double peak = 0, tFx = 0;
            for (int blk = 0; blk < (int) (10.0 * fs / B); ++blk)
            {
                for (int t = 0; t < B; ++t) { const float v = (rnd.nextFloat() * 2 - 1) * (rnd.nextFloat() < 0.002f ? 1.0f : 0.3f); eb.setSample (0, t, v); eb.setSample (1, t, v); }
                const auto a = juce::Time::getMillisecondCounterHiRes();
                e.processBlock (eb, midi);
                tFx += juce::Time::getMillisecondCounterHiRes() - a;
                rb.clear(); room.processBlock (rb, midi);
                for (int c = 0; c < 2; ++c) for (int t = 0; t < B; ++t) { finite = finite && std::isfinite (rb.getSample (c, t)); peak = std::max (peak, (double) std::abs (rb.getSample (c, t))); }
            }
            std::printf ("%-9s %2d voices, 128-sample blocks: finite %s, Room peak %.2f, effect CPU %.1f%% of real time\n",
                         EmitterProcessor::kindName (k), e.voiceCount(), finite ? "yes" : "NO", peak, tFx / 100.0);
        }
        return 0;
    }
    if (std::getenv ("ARS_FX2TEST"))   // Drift, Ricochet, Swarm, Spectral
    {
        const double fs = 48000.0; const int B = 512;
        ARSProcessor room; setP (room, "role", 1.0f); room.syncRole(); room.prepareToPlay (fs, B); room.waitForModel (60000);
        auto& reg = Registry::get();
        auto setE = [] (EmitterProcessor& e, const char* id, float v) { auto* r = e.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        juce::AudioBuffer<float> eb (2, B), rb (2, B); juce::MidiBuffer midi; juce::Random rnd (5);
        // run an effect for 'secs' with input from f(sample); collect each voice's signal
        auto run = [&] (EmitterProcessor& e, double secs, std::function<float (int64_t)> f, std::vector<std::vector<float>>& voices, std::function<void (int)> perBlock = nullptr)
        {
            voices.assign ((size_t) e.voiceCount(), {});
            int64_t i = 0;
            for (int k = 0; k < (int) (secs * fs / B); ++k)
            {
                for (int t = 0; t < B; ++t) { const float v = f (i + t); eb.setSample (0, t, v); eb.setSample (1, t, v); }
                i += B;
                e.processBlock (eb, midi);
                rb.clear(); room.processBlock (rb, midi);
                for (int v = 0; v < e.voiceCount(); ++v)
                {
                    auto& S = reg.slots[e.voiceSlot (v)];
                    const int64_t w = S.writePos.load();
                    for (int t = 0; t < B; ++t) voices[(size_t) v].push_back (S.ring[(w - B + t) & (SourceSlot::kRing - 1)]);
                }
                if (perBlock) perBlock (k);
            }
        };
        auto onsetOf = [] (const std::vector<float>& x) { float pk = 0; for (auto v : x) pk = std::max (pk, std::abs (v)); for (size_t i = 0; i < x.size(); ++i) if (std::abs (x[i]) > pk * 0.3f) return (int) i; return -1; };
        auto lengthOf = [] (const std::vector<float>& x, double fs)   // time the 10 ms RMS stays within 20 dB of its peak
        {
            const int w = (int) (0.01 * fs); std::vector<float> r; for (size_t i = 0; i + w < x.size(); i += (size_t) w) { double e = 0; for (int j = 0; j < w; ++j) e += x[i + j] * x[i + j]; r.push_back ((float) std::sqrt (e / w)); }
            float pk = 0; for (auto v : r) pk = std::max (pk, v); int c = 0; for (auto v : r) if (v > pk * 0.1f) ++c; return c * 0.01;
        };
        auto freqOf = [] (const std::vector<float>& x, double fs) { int zc = 0, first = -1, last = 0; for (size_t i = 1; i < x.size(); ++i) if (x[i - 1] <= 0 && x[i] > 0 && std::abs (x[i]) + std::abs (x[i - 1]) > 1e-4f) { if (first < 0) first = (int) i; last = (int) i; ++zc; } return zc > 2 ? (zc - 1) * fs / (last - first) : 0.0; };
        // ---------- Drift
        {
            EmitterProcessor d (EmitterProcessor::Kind::drift); d.prepareToPlay (fs, B); d.tickForTesting();
            setE (d, "time", 0.3f); setE (d, "speed", 5.0f); setE (d, "spiral", 40.0f); setE (d, "stretch", 1.0f); setE (d, "decay", -2.0f);
            std::vector<std::vector<float>> v;
            auto burst = [&] (int64_t i) { return i < (int) (0.03 * fs) ? (rnd.nextFloat() * 2 - 1) * 0.5f : 0.0f; };
            run (d, 3.0, burst, v);
            std::printf ("drift, stretch 1 (clean delay), time 0.3 s, speed 5 m/s, spiral 40/rep:\n");
            for (int k : { 0, 1, 3, 7 })
            {
                auto& S = reg.slots[d.voiceSlot (k)];
                std::printf ("   repeat %d: heard at %.2f s, %.1f m from the origin at %.0f deg, length %.2f s\n", k + 1, onsetOf (v[(size_t) k]) / fs,
                             std::hypot (S.x.load(), S.y.load() - 3.0f), juce::radiansToDegrees (std::atan2 (S.x.load(), S.y.load() - 3.0f)), lengthOf (v[(size_t) k], fs));
            }
            setE (d, "stretch", 1.4f); d.prepareToPlay (fs, B);
            run (d, 4.0, burst, v);
            std::printf ("   stretch 1.4: lengths of repeats 1 / 3 / 6: %.2f / %.2f / %.2f s\n", lengthOf (v[0], fs), lengthOf (v[2], fs), lengthOf (v[5], fs));
            setE (d, "tape", 1.0f); d.prepareToPlay (fs, B);
            run (d, 3.0, [&] (int64_t i) { return 0.3f * std::sin (juce::MathConstants<float>::twoPi * 1000.0f * (float) i / (float) fs); }, v);
            std::printf ("   tape, 1 kHz in: repeat 1 %.0f Hz (expect %.0f), repeat 3 %.0f Hz (expect %.0f)\n",
                         freqOf (std::vector<float> (v[0].begin() + (long) fs, v[0].end()), fs), 1000 / 1.4, freqOf (std::vector<float> (v[2].begin() + (long) fs * 2, v[2].end()), fs), 1000 / std::pow (1.4, 3));
        }
        // ---------- Ricochet: one click
        {
            EmitterProcessor r (EmitterProcessor::Kind::ricochet); r.prepareToPlay (fs, B); r.tickForTesting();
            setE (r, "bounce", 0.4f); setE (r, "restitution", 0.7f); setE (r, "hitlen", 40.0f); setE (r, "speed", 8.0f);
            std::vector<std::vector<float>> v; std::vector<std::pair<float, float>> where; float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
            run (r, 3.0, [&] (int64_t i) { return (i > 4800 && i < 5000) ? 0.8f : 0.0f; }, v, [&] (int)
            {
                auto& S = reg.slots[r.voiceSlot (0)];
                minX = std::min (minX, S.x.load()); maxX = std::max (maxX, S.x.load()); minY = std::min (minY, S.y.load()); maxY = std::max (maxY, S.y.load());
            });
            std::vector<double> hits; bool in = false;
            for (size_t i = 0; i < v[0].size(); ++i) { const bool on = std::abs (v[0][i]) > 0.05f; if (on && ! in) hits.push_back (i / fs); in = on || (in && std::abs (v[0][i]) > 0.005f); }
            std::printf ("ricochet, first bounce 0.4 s, restitution 0.7: %zu bounces at", hits.size());
            for (size_t i = 0; i < hits.size() && i < 8; ++i) std::printf (" %.3f", hits[i]);
            std::printf (" s\n   gaps shrink:");
            for (size_t i = 1; i < hits.size() && i < 6; ++i) std::printf (" %.3f", hits[i] - hits[i - 1]);
            std::printf ("  (x 0.7 each)\n   the ball stayed in x %.1f..%.1f, y %.1f..%.1f (room %.1f..%.1f, %.1f..%.1f)\n", minX, maxX, minY, maxY,
                         reg.layout.xMin, reg.layout.xMax, reg.layout.yMin, reg.layout.yMax);
        }
        // ---------- Swarm
        {
            for (float coh : { 0.0f, 1.0f })
            {
                EmitterProcessor w (EmitterProcessor::Kind::swarm); w.prepareToPlay (fs, B); w.tickForTesting();
                setE (w, "cohesion", coh); setE (w, "separation", 0.3f); setE (w, "leader", 0.3f);
                std::vector<std::vector<float>> v; double spreadSum = 0; int cnt = 0; bool inside = true;
                run (w, 8.0, [&] (int64_t) { return (rnd.nextFloat() * 2 - 1) * 0.1f; }, v, [&] (int k)
                {
                    if (k < 200) return;
                    float cx = 0, cy = 0; for (int i = 0; i < w.voiceCount(); ++i) { cx += reg.slots[w.voiceSlot (i)].x.load(); cy += reg.slots[w.voiceSlot (i)].y.load(); }
                    cx /= w.voiceCount(); cy /= w.voiceCount();
                    for (int i = 0; i < w.voiceCount(); ++i)
                    {
                        auto& S = reg.slots[w.voiceSlot (i)];
                        spreadSum += std::hypot (S.x.load() - cx, S.y.load() - cy); ++cnt;
                        inside = inside && S.x.load() >= reg.layout.xMin - 0.01f && S.x.load() <= reg.layout.xMax + 0.01f && S.y.load() >= reg.layout.yMin - 0.01f && S.y.load() <= reg.layout.yMax + 0.01f;
                    }
                });
                double sxy = 0, sxx = 0, syy = 0; for (size_t i = v[0].size() / 2; i < v[0].size(); ++i) { sxy += v[0][i] * v[1][i]; sxx += v[0][i] * v[0][i]; syy += v[1][i] * v[1][i]; }
                std::printf ("swarm, cohesion %.0f: birds %.1f m from the flock centre on average, all inside the room: %s, correlation of two birds %.2f\n",
                             coh, spreadSum / cnt, inside ? "yes" : "NO", sxy / std::sqrt (sxx * syy + 1e-20));
            }
        }
        // ---------- Spectral: 200 Hz + 5 kHz, 8 bands
        {
            EmitterProcessor sp (EmitterProcessor::Kind::spectral); sp.prepareToPlay (fs, B); sp.tickForTesting();
            std::vector<std::vector<float>> v;
            auto sig = [&] (int64_t i) { const float t = (float) i / (float) fs; return 0.3f * std::sin (juce::MathConstants<float>::twoPi * 200.0f * t) + 0.3f * std::sin (juce::MathConstants<float>::twoPi * 5000.0f * t); };
            run (sp, 2.0, sig, v);
            std::printf ("spectral, 200 Hz + 5 kHz into 8 bands (latency %d samples): band levels", sp.getLatencySamples());
            for (auto& b : v) { double e = 0; for (size_t i = b.size() / 2; i < b.size(); ++i) e += b[i] * b[i]; std::printf (" %.0f", 10 * std::log10 (e / (b.size() / 2) + 1e-12)); }
            // sum of the bands vs the input delayed by the latency
            double err = 0, ref = 0;
            const int L = sp.getLatencySamples();
            for (size_t i = v[0].size() / 2; i < v[0].size(); ++i) { float s = 0; for (auto& b : v) s += b[i]; const float x = sig ((int64_t) i - L); err += (s - x) * (s - x); ref += x * x; }
            std::printf (" dB\n   bands summed vs input: %.1f dB error (perfect reconstruction)\n", 10 * std::log10 (err / ref + 1e-20));
            for (int off = -3; off <= 3; ++off)
            {
                double e2 = 0, r2 = 0;
                for (size_t i = v[0].size() / 2; i < v[0].size(); ++i) { float s2 = 0; for (auto& b : v) s2 += b[i]; const float x = sig ((int64_t) i - L - off); e2 += (s2 - x) * (s2 - x); r2 += x * x; }
                std::printf ("   offset %+d: %.1f dB\n", off, 10 * std::log10 (e2 / r2 + 1e-20));
            }
        }
        return 0;
    }
    if (std::getenv ("ARS_FXSTRESS"))   // Scatter at the extremes: bounded, finite, CPU
    {
        const double fs = 48000.0; const int B = 256;
        ARSProcessor room; setP (room, "role", 1.0f); room.syncRole(); room.prepareToPlay (fs, B); room.waitForModel (60000);
        EmitterProcessor sc (EmitterProcessor::Kind::scatter);
        auto setE = [] (EmitterProcessor& e, const char* id, float v) { auto* r = e.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        setE (sc, "voices", 32); setE (sc, "density", 150); setE (sc, "size", 400); setE (sc, "feedback", 0.92f); setE (sc, "pitch", 12); setE (sc, "time", 6);
        sc.prepareToPlay (fs, B); sc.tickForTesting();
        juce::AudioBuffer<float> eb (2, B), rb (2, B); juce::MidiBuffer midi; juce::Random rnd (3);
        double peak = 0; bool finite = true; double busPeak = 0;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const int blocks = (int) (30.0 * fs / B);
        double tFx = 0;
        for (int k = 0; k < blocks; ++k)
        {
            for (int t = 0; t < B; ++t) { float v = (rnd.nextFloat() * 2 - 1) * 0.9f; eb.setSample (0, t, v); eb.setSample (1, t, v); }
            const auto a = juce::Time::getMillisecondCounterHiRes();
            sc.processBlock (eb, midi);
            tFx += juce::Time::getMillisecondCounterHiRes() - a;
            rb.clear(); room.processBlock (rb, midi);
            for (int c = 0; c < 2; ++c) for (int t = 0; t < B; ++t) { const float v = rb.getSample (c, t); finite = finite && std::isfinite (v); peak = std::max (peak, (double) std::abs (v)); }
            for (int v = 0; v < sc.voiceCount(); ++v) { auto& S = Registry::get().slots[sc.voiceSlot (v)]; const int64_t w = S.writePos.load(); for (int t = 0; t < B; ++t) busPeak = std::max (busPeak, (double) std::abs (S.ring[(w - B + t) & (SourceSlot::kRing - 1)])); }
        }
        std::printf ("30 s of loud noise, 32 voices, 150 grains/s, feedback 0.92: finite %s, voice peak %.2f, room peak %.2f, Scatter CPU %.1f%% of real time (total %.1f%%)\n",
                     finite ? "yes" : "NO", busPeak, peak, tFx / 30000.0 * 100.0, (juce::Time::getMillisecondCounterHiRes() - t0) / 30000.0 * 100.0);
        return 0;
    }
    if (std::getenv ("ARS_FXTEST"))   // Scatter and Ring through a Room
    {
        const double fs = 48000.0; const int B = 512;
        ARSProcessor room;
        setP (room, "role", 1.0f); room.syncRole(); room.prepareToPlay (fs, B);
        if (! room.waitForModel (60000)) return 1;
        setP (room, "room", 0.0f);
        auto& reg = Registry::get();
        auto setE = [] (EmitterProcessor& e, const char* id, float v) { auto* r = e.apvts.getParameter (id); r->setValueNotifyingHost (r->convertTo0to1 (v)); };
        juce::AudioBuffer<float> eb (2, B), rb (2, B);
        juce::MidiBuffer midi; juce::Random rnd (11);
        // ---------- Scatter: a 50 ms burst, then silence
        {
            EmitterProcessor sc (EmitterProcessor::Kind::scatter);
            sc.prepareToPlay (fs, B); sc.tickForTesting();
            std::printf ("scatter: %d voices on the bus\n", sc.voiceCount());
            for (float fb : { 0.0f, 0.6f })
            {
                setE (sc, "feedback", fb); setE (sc, "time", 1.0f); setE (sc, "density", 40.0f); setE (sc, "size", 120.0f); setE (sc, "speed", 6.0f); setE (sc, "radius", 0.5f);
                sc.prepareToPlay (fs, B);   // clear the history
                std::vector<double> env; float maxDist = 0; std::set<int> sounding;
                const int blocks = (int) (6.0 * fs / B);
                for (int k = 0; k < blocks; ++k)
                {
                    for (int t = 0; t < B; ++t) { float v = (k * B + t < (int) (0.05 * fs)) ? (rnd.nextFloat() * 2 - 1) * 0.5f : 0.0f; eb.setSample (0, t, v); eb.setSample (1, t, v); }
                    sc.processBlock (eb, midi);
                    rb.clear(); room.processBlock (rb, midi);
                    double e = 0; for (int t = 0; t < B; ++t) e += rb.getSample (0, t) * rb.getSample (0, t) + rb.getSample (1, t) * rb.getSample (1, t);
                    env.push_back (e / (2 * B));
                    for (int v = 0; v < sc.voiceCount(); ++v)
                    {
                        auto& S = reg.slots[sc.voiceSlot (v)];
                        if (S.level.load() > 1e-4f) { sounding.insert (v); maxDist = juce::jmax (maxDist, std::hypot (S.x.load() - 0.0f, S.y.load() - 3.0f)); }
                    }
                    if (eb.getMagnitude (0, 0, B) > 0.0f) std::printf ("   ERROR: track output not silent\n");
                }
                // when does the tail fall 40 dB below its peak?
                double peak = 0; for (auto e : env) peak = std::max (peak, e);
                int last = 0; for (int k = 0; k < (int) env.size(); ++k) if (env[k] > peak * 1e-4) last = k;
                std::printf ("   feedback %.1f: %zu voices used, particles flew up to %.1f m from the origin, tail -40 dB after %.2f s\n",
                             fb, sounding.size(), maxDist, (last + 1) * B / fs);
            }
        }
        // ---------- Ring: 8 voices, radius 0 / 5 / 12, spin, decorrelation
        {
            EmitterProcessor ring (EmitterProcessor::Kind::ring);
            ring.prepareToPlay (fs, B); ring.tickForTesting();
            std::printf ("ring: %d voices on the bus\n", ring.voiceCount());
            auto run = [&] (int blocks, double* outE)
            {
                double e = 0;
                for (int k = 0; k < blocks; ++k)
                {
                    for (int t = 0; t < B; ++t) { float v = (rnd.nextFloat() * 2 - 1) * 0.1f; eb.setSample (0, t, v); eb.setSample (1, t, v); }
                    ring.processBlock (eb, midi);
                    rb.clear(); room.processBlock (rb, midi);
                    if (k > blocks / 2) for (int t = 0; t < B; ++t) e += rb.getSample (0, t) * rb.getSample (0, t) + rb.getSample (1, t) * rb.getSample (1, t);
                }
                if (outE) *outE = e / (blocks / 2 * B * 2);
            };
            for (float R : { 0.0f, 5.0f, 12.0f })
            {
                setE (ring, "radius", R);
                double e; run (40, &e);
                float lmin = 1e9f, lmax = 0; for (int i = 0; i < 16; ++i) { lmin = juce::jmin (lmin, reg.speakerLevel[i].load()); lmax = juce::jmax (lmax, reg.speakerLevel[i].load()); }
                float rr = 0; for (int v = 0; v < ring.voiceCount(); ++v) { auto& S = reg.slots[ring.voiceSlot (v)]; rr += std::hypot (S.x.load(), S.y.load()); }
                std::printf ("   radius %4.1f m: voices at %.2f m from the centre, headphones %.1f dB, speakers loudest/quietest %.1f dB\n",
                             R, rr / ring.voiceCount(), 10 * std::log10 (e + 1e-12), 20 * std::log10 ((lmax + 1e-9f) / (lmin + 1e-9f)));
            }
            setE (ring, "radius", 5.0f); setE (ring, "spin", 90.0f);
            auto& S0 = reg.slots[ring.voiceSlot (0)];
            const float a0 = std::atan2 (S0.x.load(), S0.y.load());
            run ((int) (1.0 * fs / B), nullptr);
            float da = juce::radiansToDegrees (std::atan2 (S0.x.load(), S0.y.load()) - a0); while (da < 0) da += 360;
            std::printf ("   spin 90 deg/s for 1 s: voice 1 turned %.0f deg\n", da);
            setE (ring, "spin", 0.0f);
            for (float dif : { 0.0f, 0.7f })
            {
                setE (ring, "diffuse", dif);
                // correlation between voice 1 and voice 4 signals, read from the bus rings
                for (int t = 0; t < B; ++t) { float v = (rnd.nextFloat() * 2 - 1) * 0.1f; eb.setSample (0, t, v); eb.setSample (1, t, v); }
                double sxy = 0, sxx = 0, syy = 0;
                for (int k = 0; k < 40; ++k)
                {
                    for (int t = 0; t < B; ++t) { float v = (rnd.nextFloat() * 2 - 1) * 0.1f; eb.setSample (0, t, v); eb.setSample (1, t, v); }
                    ring.processBlock (eb, midi);
                    auto& A = reg.slots[ring.voiceSlot (0)]; auto& C = reg.slots[ring.voiceSlot (3)];
                    const int64_t wa = A.writePos.load(), wc = C.writePos.load();
                    for (int t = 0; t < B; ++t) { const float x = A.ring[(wa - B + t) & (SourceSlot::kRing - 1)], y = C.ring[(wc - B + t) & (SourceSlot::kRing - 1)]; sxy += x * y; sxx += x * x; syy += y * y; }
                }
                std::printf ("   diffusion %.1f: correlation between two ring voices %.2f\n", dif, sxy / std::sqrt (sxx * syy + 1e-20));
            }
        }
        return 0;
    }
    if (std::getenv ("ARS_AMBITEST"))   // AmbiX encoding, recording and binaural monitor
    {
        // 1. spherical harmonics: known 2nd-order SN3D formulas + addition theorem up to 7th order
        {
            float a[64], b[64];
            const float az = 0.7f, el = 0.3f;
            RoomEngine::sphericalHarmonics (7, az, el, a);
            const float ce = std::cos (el), se = std::sin (el);
            const float want[9] = { 1, std::sin (az) * ce, se, std::cos (az) * ce,
                                    std::sqrt (3.f) / 2 * std::sin (2 * az) * ce * ce, std::sqrt (3.f) / 2 * std::sin (az) * std::sin (2 * el),
                                    0.5f * (3 * se * se - 1), std::sqrt (3.f) / 2 * std::cos (az) * std::sin (2 * el), std::sqrt (3.f) / 2 * std::cos (2 * az) * ce * ce };
            float err = 0; for (int i = 0; i < 9; ++i) err = juce::jmax (err, std::abs (a[i] - want[i]));
            std::printf ("SH vs textbook SN3D (orders 0-2): max error %.2e\n", err);
            RoomEngine::sphericalHarmonics (7, -2.1f, -0.6f, b);
            // cos of the angle between the two directions
            auto dir = [] (float z, float e) { return std::array<float, 3> { std::cos (z) * std::cos (e), std::sin (z) * std::cos (e), std::sin (e) }; };
            const auto u = dir (az, el), v = dir (-2.1f, -0.6f);
            const double cg = u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
            double p0 = 1, p1 = cg, worst = 0;
            for (int n = 0; n <= 7; ++n)
            {
                double pn = n == 0 ? 1 : n == 1 ? cg : ((2 * n - 1) * cg * p1 - (n - 1) * p0) / n;
                if (n >= 2) { p0 = p1; p1 = pn; }
                double sum = 0; for (int m = -n; m <= n; ++m) sum += (double) a[n * n + n + m] * b[n * n + n + m];
                worst = juce::jmax (worst, std::abs (sum - pn));
            }
            std::printf ("addition theorem sum_m Y_nm(a) Y_nm(b) = P_n(cos g), n = 0..7: max error %.2e\n", worst);
        }
        // 2. record a source straight ahead, then one to the left, in 3rd order
        const double fs = 48000.0; const int B = 512;
        ARSProcessor src, room;
        setP (room, "role", 1.0f);
        room.syncRole(); src.syncRole();
        src.prepareToPlay (fs, B); room.prepareToPlay (fs, B);
        if (! room.waitForModel (60000)) return 1;
        setP (room, "ambiorder", 3.0f); setP (room, "recsplit", 0.0f); setP (room, "room", 0.0f); setP (room, "air", 0.0f);
        setP (src, "spread", 0.1f);
        juce::AudioBuffer<float> sb (2, B), rb (2, B);
        juce::MidiBuffer midi; juce::Random rnd (9);
        auto run = [&] (int blocks, std::vector<float>* L, std::vector<float>* R)
        {
            for (int k = 0; k < blocks; ++k)
            {
                for (int t = 0; t < B; ++t) { float v = (rnd.nextFloat() * 2 - 1) * 0.05f; sb.setSample (0, t, v); sb.setSample (1, t, v); }
                rb.clear(); src.processBlock (sb, midi); room.processBlock (rb, midi);
                if (L) for (int t = 0; t < B; ++t) { L->push_back (rb.getSample (0, t)); R->push_back (rb.getSample (1, t)); }
            }
        };
        setP (src, "x", 0.0f); setP (src, "y", 5.0f); setP (src, "z", 1.2f);
        run (20, nullptr, nullptr);
        std::printf ("recording: %s\n", room.startRecording() ? "started" : "FAILED");
        run (40, nullptr, nullptr);
        setP (src, "x", -5.0f); setP (src, "y", 0.0f);
        run (40, nullptr, nullptr);
        room.stopRecording();
        juce::Thread::sleep (300);
        // 3. binaural Ambisonics monitor: left / right / front / back
        setP (room, "monitor", 2.0f); setP (room, "refl", 0.0f); setP (room, "rear", 0.0f);
        for (auto [name, x, y] : { std::tuple<const char*, float, float> { "left", -5.f, 0.f }, { "right", 5.f, 0.f }, { "front", 0.f, 5.f } })
        {
            setP (src, "x", x); setP (src, "y", y);
            std::vector<float> L, R;
            run (60, &L, &R);
            double el = 0, er = 0; for (size_t i = L.size() / 2; i < L.size(); ++i) { el += L[i] * L[i]; er += R[i] * R[i]; }
            std::printf ("ambisonics monitor, source %-5s: L %.1f dB  R %.1f dB  (L-R %+.1f dB)\n", name, 10 * std::log10 (el / (L.size() / 2) + 1e-12), 10 * std::log10 (er / (L.size() / 2) + 1e-12), 10 * std::log10 ((el + 1e-12) / (er + 1e-12)));
        }
        setP (room, "monitor", 0.0f);
        { std::vector<float> L, R; setP (src, "x", 0.0f); setP (src, "y", 5.0f); run (60, &L, &R); double e = 0; for (size_t i = L.size() / 2; i < L.size(); ++i) e += L[i] * L[i] + R[i] * R[i];
          std::printf ("speaker monitor, source front: %.1f dB (level reference)\n", 10 * std::log10 (e / L.size() + 1e-12)); }
        setP (room, "monitor", 2.0f);
        { std::vector<float> L, R; run (60, &L, &R); double e = 0; for (size_t i = L.size() / 2; i < L.size(); ++i) e += L[i] * L[i] + R[i] * R[i];
          std::printf ("ambisonics monitor, source front: %.1f dB\n", 10 * std::log10 (e / L.size() + 1e-12)); }
        return 0;
    }
    if (std::getenv ("ARS_FEATTEST"))   // height, air absorption, Doppler, per-source OSC, drawn path
    {
        const double fs = 48000.0; const int B = 512;
        ARSProcessor src, room;
        setP (room, "role", 1.0f);
        room.syncRole(); src.syncRole();
        src.prepareToPlay (fs, B); room.prepareToPlay (fs, B);
        if (! room.waitForModel (60000)) { std::printf ("model not ready\n"); return 1; }
        juce::AudioProcessor::TrackProperties tp; tp.name = juce::String ("Bongo Hi");
        src.updateTrackProperties (tp);
        src.tickForTesting();
        auto P = [&] (ARSProcessor& q, const char* id) { return q.apvts.getRawParameterValue (id)->load(); };
        auto osc = [&] (juce::OSCMessage m) { room.oscForTesting (m); };
        // --- OSC
        osc (juce::OSCMessage ("/choro/source/Bongo_Hi/xyz", 3.0f, -4.0f, 2.5f));
        std::printf ("osc xyz by name   -> x %.2f y %.2f z %.2f (want 3 -4 2.5)\n", P (src, "x"), P (src, "y"), P (src, "z"));
        const int num = src.slotIndex() + 1;
        osc (juce::OSCMessage (juce::OSCAddressPattern ("/choro/source/" + juce::String (num) + "/polar"), 90.0f, 5.0f));
        std::printf ("osc polar by slot -> x %.2f y %.2f (want 5 0)\n", P (src, "x"), P (src, "y"));
        osc (juce::OSCMessage ("/choro/source/bongo_hi/gain", -6.0f));
        std::printf ("osc gain          -> %.1f dB (want -6)\n", P (src, "gain"));
        setP (src, "gain", 0.0f);

        juce::AudioBuffer<float> sb (2, B), rb (2, B);
        juce::MidiBuffer midi; juce::Random rnd (3);
        auto run = [&] (int blocks, std::function<void (int)> perBlock, std::function<float (int64_t)> sig, std::vector<float>* outL)
        {
            int64_t n0 = 0;
            for (int k = 0; k < blocks; ++k)
            {
                if (perBlock) perBlock (k);
                for (int t = 0; t < B; ++t) { float v = sig (n0 + t); sb.setSample (0, t, v); sb.setSample (1, t, v); }
                n0 += B;
                rb.clear();
                src.processBlock (sb, midi);
                room.processBlock (rb, midi);
                if (outL) for (int t = 0; t < B; ++t) outL->push_back (rb.getSample (0, t));
            }
        };
        auto noise = [&] (int64_t) { return (rnd.nextFloat() * 2 - 1) * 0.05f; };
        // --- air absorption: treble/total ratio for a source 9 m away, air 0 vs 1 (speaker pair 5-6 raw feeds)
        auto hfRatio = [&] (float air)
        {
            setP (room, "air", air); setP (room, "mode", 3.0f);   // Speakers 5-6
            setP (src, "x", -9.0f); setP (src, "y", 2.8f); setP (src, "z", 1.8f);
            std::vector<float> o;
            run (60, nullptr, noise, &o);
            double hf = 0, tot = 0; float prev = 0;
            for (size_t i = o.size() / 2; i < o.size(); ++i) { const float d = o[i] - prev; prev = o[i]; hf += d * d; tot += o[i] * o[i]; }
            return 10 * std::log10 (hf / tot);
        };
        const double a0 = hfRatio (0.0f), a1 = hfRatio (1.0f);
        std::printf ("air: treble balance %.1f dB (air 0) -> %.1f dB (air 1)\n", a0, a1);
        setP (room, "air", 0.0f);
        // --- Doppler: 1 kHz sine, source moving away at 10 m/s (speakers 5-6 raw feed)
        auto pitch = [&] (float dop)
        {
            setP (room, "doppler", dop);
            int64_t ph = 0;
            auto sine = [&] (int64_t i) { (void) ph; return 0.2f * std::sin (juce::MathConstants<float>::twoPi * 1000.0f * (float) i / (float) fs); };
            std::vector<float> o;
            run (94, [&] (int k) { const float d = 2.0f + 10.0f * (float) (k * B) / (float) fs; setP (src, "x", -d); setP (src, "y", 0.0f); }, sine, &o);
            int zc = 0; const size_t a = o.size() / 3, b = o.size() - 1;
            for (size_t i = a; i < b; ++i) if (o[i] <= 0 && o[i + 1] > 0) ++zc;
            return zc * fs / (double) (b - a);
        };
        std::printf ("doppler: receding 10 m/s, 1 kHz -> %.0f Hz (off), %.0f Hz (on, expect ~971)\n", pitch (0.0f), pitch (1.0f));
        setP (room, "doppler", 0.0f); setP (room, "mode", 0.0f);
        // --- drawn path: square loop over 4 beats
        src.setPath ({ { 0, -4, 4 }, { 1, 4, 4 }, { 2, 4, -4 }, { 3, -4, -4 }, { 4, -4, 4 } });
        setP (src, "path", 1.0f); setP (src, "pathlen", 4.0f);
        run (1, nullptr, noise, nullptr);
        auto& S = Registry::get().slots[src.slotIndex()];
        std::printf ("path: beat %.2f -> source at (%.2f, %.2f)\n", src.songBeat(), S.x.load(), S.y.load());
        auto r = src.setScript ("function pos(t, beat) { var p = path(beat + 1); return { x: p.x, y: p.y, z: 4 }; }");
        run (1, nullptr, noise, nullptr);
        std::printf ("script path(beat+1) + z: %s -> (%.2f, %.2f, z %.2f)\n", r.wasOk() ? "ok" : r.getErrorMessage().toRawUTF8(), S.x.load(), S.y.load(), S.z.load());
        // --- height in direct mode renders (finite, non-silent)
        setP (room, "monitor", 1.0f);
        std::vector<float> o;
        run (40, nullptr, noise, &o);
        double e = 0; for (auto v : o) e += v * v;
        std::printf ("direct mode with z=4: rms %.1f dB\n", 10 * std::log10 (e / o.size() + 1e-12));
        return 0;
    }
    if (std::getenv ("ARS_MIXTEST"))   // Live mixer link: 0 dB, then -12 dB, then muted, then link lost
    {
        const double fs = 48000.0; const int B = 512;
        ARSProcessor src, room;
        setP (room, "role", 1.0f);
        room.syncRole(); src.syncRole();
        src.prepareToPlay (fs, B); room.prepareToPlay (fs, B);
        if (! room.waitForModel (60000)) { std::printf ("model not ready\n"); return 1; }
        juce::AudioProcessor::TrackProperties tp; tp.name = juce::String ("Bongo");
        src.updateTrackProperties (tp);
        src.tickForTesting();
        juce::AudioBuffer<float> sb (2, B), rb (2, B);
        juce::MidiBuffer midi; juce::Random rnd (1);
        auto send = [&] (float db, int audible)
        {
            juce::OSCMessage m ("/choro/mix", juce::String ("Bongo"), db, audible);
            room.oscForTesting (m);
        };
        const char* phase[] = { "no link", "0 dB", "-12 dB", "muted", "link lost (>3 s)" };
        for (int ph = 0; ph < 5; ++ph)
        {
            double e = 0, ein = 0, eout = 0; int cnt = 0;
            if (ph == 4) juce::Thread::sleep (3200);   // the link times out on wall-clock time
            const int blocks = (int) (fs / B);
            for (int k = 0; k < blocks; ++k)
            {
                if (ph == 1) send (0.0f, 1);
                if (ph == 2) send (-12.0f, 1);
                if (ph == 3) send (-12.0f, 0);
                for (int t = 0; t < B; ++t) { float w = (rnd.nextFloat() * 2 - 1) * 0.05f; sb.setSample (0, t, w); sb.setSample (1, t, w); }
                for (int t = 0; t < B; ++t) ein += sb.getSample (0, t) * sb.getSample (0, t);
                rb.clear();
                src.processBlock (sb, midi);
                for (int t = 0; t < B; ++t) eout += sb.getSample (0, t) * sb.getSample (0, t);
                room.processBlock (rb, midi);
                if (k > blocks / 2) { for (int t = 0; t < B; ++t) e += rb.getSample (0, t) * rb.getSample (0, t); cnt += B; }
            }
            std::printf ("%-18s room %6.1f dB   source track out %6.1f dB (in %6.1f)\n", phase[ph],
                         10 * std::log10 (e / juce::jmax (1, cnt) + 1e-12), 10 * std::log10 (eout / (blocks * B) + 1e-12), 10 * std::log10 (ein / (blocks * B) + 1e-12));
        }
        return 0;
    }
    const double fs = std::getenv ("ARS_FS") ? atof (std::getenv ("ARS_FS")) : 48000.0;
    const int B = std::getenv ("ARS_BLOCK") ? atoi (std::getenv ("ARS_BLOCK")) : 512;
    ARSProcessor src, room;
    setP (room, "role", 1.0f);
    // run the timers' role sync by hand
    room.syncRole(); src.syncRole();
    src.prepareToPlay (fs, B); room.prepareToPlay (fs, B);
    if (! room.waitForModel (60000)) { std::printf ("model not ready\n"); return 1; }
    float sx = argc > 1 ? (float) atof (argv[1]) : -6.0f, sy = argc > 2 ? (float) atof (argv[2]) : 0.0f;
    float yaw = argc > 3 ? (float) atof (argv[3]) : 0.0f, focus = argc > 4 ? (float) atof (argv[4]) : 0.0f;
    setP (src, "x", sx); setP (src, "y", sy); setP (src, "spread", 0.3f);
    setP (room, "yaw", yaw); setP (room, "focus", focus); setP (room, "room", 0.0f);
    if (std::getenv ("ARS_REFL")) setP (room, "refl", (float) atof (std::getenv ("ARS_REFL")));
    juce::Random rnd (1);
    // optional input file instead of pink noise
    juce::AudioBuffer<float> inFile;
    if (auto* inPath = std::getenv ("ARS_IN"))
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (juce::File (inPath)));
        inFile.setSize ((int) rd->numChannels, (int) rd->lengthInSamples);
        rd->read (&inFile, 0, (int) rd->lengthInSamples, 0, true, true);
    }
    if (auto* ps = std::getenv ("ARS_PARAMS"))   // "id=value,id=value" on the Room
        for (auto kv : juce::StringArray::fromTokens (ps, ",", ""))
            setP (room, kv.upToFirstOccurrenceOf ("=", false, false).toRawUTF8(), kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue());
    if (auto* code = std::getenv ("ARS_SCRIPT"))
    {
        auto r = src.setScript (juce::String (code));
        std::printf ("script: %s\n", r.wasOk() ? "ok" : r.getErrorMessage().toRawUTF8());
    }
    if (auto* lp = std::getenv ("ARS_LAYOUT"))
    {
        juce::String err;
        if (! room.loadLayoutFile (juce::File (lp), err)) { std::printf ("layout: %s\n", err.toRawUTF8()); return 1; }
        room.prepareToPlay (fs, B);
        room.waitForModel (60000);
    }
    if (std::getenv ("ARS_LX")) setP (room, "lx", (float) atof (std::getenv ("ARS_LX")));
    if (std::getenv ("ARS_LY")) setP (room, "ly", (float) atof (std::getenv ("ARS_LY")));
    const double secs = std::getenv ("ARS_SECONDS") ? atof (std::getenv ("ARS_SECONDS")) : 3.0;
    juce::AudioBuffer<float> sb (2, B), rb (2, B), out (2, (int) (fs * secs));
    juce::MidiBuffer midi;
    out.clear();
    float b0 = 0, b1 = 0, b2 = 0;   // pink-ish (Paul Kellet economy)
    const bool orbit = std::getenv ("ARS_ORBIT") != nullptr;
    const float ro = std::getenv ("ARS_ROLLOFF") ? (float) atof (std::getenv ("ARS_ROLLOFF")) : 6.0f;
    setP (src, "rolloff", ro);
    if (orbit) { out.setSize (2, (int) fs * 16); out.clear(); }
    for (int pos = 0; pos + B <= out.getNumSamples(); pos += B)
    {
        if (orbit)
        {
            const float a = juce::MathConstants<float>::twoPi * (float) pos / (float) (fs * 4.0);  // one turn per 4 s, clockwise from front
            setP (src, "x", 4.5f * std::sin (a)); setP (src, "y", 4.5f * std::cos (a));
        }
        for (int t = 0; t < B; ++t)
        {
            float w = rnd.nextFloat() * 2 - 1;
            b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f; b2 = 0.57000f * b2 + w * 1.0526913f;
            float pink = (b0 + b1 + b2 + w * 0.1848f) * 0.1f;
            if (inFile.getNumSamples() > 0) pink = inFile.getSample (0, (pos + t) % inFile.getNumSamples());
            sb.setSample (0, t, pink); sb.setSample (1, t, pink);
        }
        rb.clear();
        src.processBlock (sb, midi);
        room.processBlock (rb, midi);
        for (int c = 0; c < 2; ++c) out.copyFrom (c, pos, rb, c, 0, B);
    }
    juce::File f (argc > 5 ? argv[5] : "/tmp/choro_test.wav");
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (f);
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (fs).withNumChannels (2).withBitsPerSample (32)
                                        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    w->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    w.reset();
    std::printf ("ok %s\n", f.getFullPathName().toRawUTF8());
    return 0;
}
