// Offline harness: one Source + one Room instance, pink noise, writes binaural WAVs for analysis.
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/PluginProcessor.h"

static void setP (ARSProcessor& p, const char* id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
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
    juce::File f (argc > 5 ? argv[5] : "/tmp/ars_test.wav");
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
