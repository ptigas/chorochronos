#include "RoomEngine.h"
#include <cmath>
#include <cstring>

namespace
{
constexpr float kC = 343.0f;

inline float dot (const float* a, const float* b, int n)
{
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    int k = 0;
    for (; k + 4 <= n; k += 4)
    {
        s0 += a[k] * b[k];
        s1 += a[k + 1] * b[k + 1];
        s2 += a[k + 2] * b[k + 2];
        s3 += a[k + 3] * b[k + 3];
    }
    for (; k < n; ++k) s0 += a[k] * b[k];
    return (s0 + s1) + (s2 + s3);
}
} // namespace

// ------------------------------------------------------------------ Recorder
bool Recorder::start (const juce::File& target, double sampleRate, int numChannels, bool split)
{
    stop();
    auto open = [&] (const juce::File& f, int ch) -> std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>
    {
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (f);
        if (static_cast<juce::FileOutputStream*> (os.get())->failedToOpen()) return nullptr;
        juce::WavAudioFormat wav;
        auto opts = juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate).withNumChannels (ch).withBitsPerSample (32)
                                                    .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto w = wav.createWriterFor (os, opts);
        if (w == nullptr) return nullptr;
        return std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), thread, 1 << 17);
    };
    std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> ws;
    if (split)
    {
        if (! target.createDirectory()) return false;
        for (int c = 0; c < numChannels; ++c)
        {
            auto w = open (target.getChildFile ("spk" + juce::String (c + 1).paddedLeft ('0', 2) + ".wav"), 1);
            if (w == nullptr) return false;
            ws.push_back (std::move (w));
        }
    }
    else
    {
        target.getParentDirectory().createDirectory();
        auto w = open (target, numChannels);
        if (w == nullptr) return false;
        ws.push_back (std::move (w));
    }
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        writers = std::move (ws);
    }
    fs = sampleRate;
    samples.store (0);
    numCh.store (numChannels);
    currentFile = target;
    recording.store (true);
    return true;
}

void Recorder::stop()
{
    recording.store (false);
    std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        old.swap (writers);
    }
    old.clear();   // flushes and closes the files
}

void Recorder::write (const float* const* data, int n)
{
    if (! recording.load()) return;
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked() || writers.empty()) return;
    bool ok = true;
    if (writers.size() == 1)
        ok = writers[0]->write (data, n);
    else
        for (size_t c = 0; c < writers.size(); ++c)
        {
            const float* one[1] = { data[c] };
            ok = writers[c]->write (one, n) && ok;
        }
    if (ok) samples.fetch_add (n);
}

// ------------------------------------------------------------------ Engine
void RoomEngine::Biquad::highpass (double sr, double f)
{
    const double w0 = juce::MathConstants<double>::twoPi * f / sr;
    const double cw = std::cos (w0), alpha = std::sin (w0) / (2.0 * 0.70710678);
    const double a0 = 1 + alpha;
    b0 = (float) ((1 + cw) / 2 / a0);
    b1 = (float) (-(1 + cw) / a0);
    b2 = b0;
    a1 = (float) (-2 * cw / a0);
    a2 = (float) ((1 - alpha) / a0);
    z1 = z2 = 0;
}

void RoomEngine::prepare (double sampleRate, int block, std::shared_ptr<const Layout> lay)
{
    fs = sampleRate;
    maxBlock = juce::jmax (block, 64);
    layout = std::move (lay);
    const int N = (int) layout->speakers.size();

    int dlen = 1;
    while (dlen < (int) (fs * 0.25) + maxBlock + 8) dlen <<= 1;   // direct + reflection paths up to ~80 m
    dMask = dlen - 1;
    widx = 0;
    spk.assign ((size_t) N, Spk{});
    for (int i = 0; i < N; ++i)
    {
        spk[(size_t) i].dline.assign ((size_t) dlen, 0.0f);
        spk[(size_t) i].hp.highpass (fs, layout->speakers[(size_t) i].hpHz);
    }
    vsrc.clear();
    vsrc.resize ((size_t) N * (1 + kReflections));
    for (int i = 0; i < N; ++i)
        for (int k = 0; k <= kReflections; ++k)
        {
            auto& v = vsrc[(size_t) (i * (1 + kReflections) + k)];
            v.spk = i;
            v.kind = k;
            v.taps = k == 0 ? HrtfModel::kTaps : HrtfModel::kShortTaps;
            for (auto& h : v.hist) h.assign ((size_t) (v.taps - 1 + maxBlock), 0.0f);
        }
    srcV.clear();
    srcV.resize ((size_t) Registry::kMaxSources * (1 + kReflections));
    for (int i = 0; i < Registry::kMaxSources; ++i)
        for (int k = 0; k <= kReflections; ++k)
        {
            auto& v = srcV[(size_t) (i * (1 + kReflections) + k)];
            v.spk = i;
            v.kind = k;
            v.taps = k == 0 ? HrtfModel::kTaps : HrtfModel::kShortTaps;
            for (auto& h : v.hist) h.assign ((size_t) (v.taps - 1 + maxBlock), 0.0f);
        }
    ambi.assign ((size_t) kMaxAmbiCh, std::vector<float> ((size_t) maxBlock, 0.0f));
    ambiPtrs.resize ((size_t) kMaxAmbiCh);
    for (int c = 0; c < kMaxAmbiCh; ++c) ambiPtrs[(size_t) c] = ambi[(size_t) c].data();
    ambiDl.assign ((size_t) kAmbiVirtual, std::vector<float> ((size_t) dlen, 0.0f));
    ambiSilent.assign ((size_t) kAmbiVirtual, 1 << 20);
    ambiV.clear();
    ambiV.resize ((size_t) kAmbiVirtual);
    for (auto& v : ambiV)
    {
        v.kind = 0;
        v.taps = HrtfModel::kTaps;
        for (auto& h : v.hist) h.assign ((size_t) (v.taps - 1 + maxBlock), 0.0f);
    }
    lastEncOrder = -1; decOrder = -1; lastMonitorMode = -1;
    feed.assign ((size_t) N, std::vector<float> ((size_t) maxBlock, 0.0f));
    feedPtrs.resize ((size_t) N);
    for (int i = 0; i < N; ++i) feedPtrs[(size_t) i] = feed[(size_t) i].data();
    tmp.assign ((size_t) maxBlock, 0.0f);
    gains.assign ((size_t) N, 0.0f);
    fade.assign ((size_t) maxBlock, 0.0f);
    for (auto& r : rd) r.assign ((size_t) maxBlock, 0.0f);
    vout.assign ((size_t) maxBlock, 0.0f);
    shelfA = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * 2000.0f / (float) fs);   // one-pole @ 2 kHz
    for (auto& s : src) { s.prevGain.assign ((size_t) N, 0.0f); s.fresh = true; s.gen = 0; s.dline.assign ((size_t) dlen, 0.0f); s.pdl.assign ((size_t) dlen, 0.0f); s.silentBlocks = 1 << 20; s.airZ = 0; s.prevAirA = -1; s.prevDop = 0; }
    limGain = 1.0f;
    if (hpEq) hpEq->prepare (fs);

    const float ms[4] = { 29.7f, 37.1f, 41.1f, 43.7f };
    for (int k = 0; k < 4; ++k)
    {
        fdnLen[k] = (int) (ms[k] * 0.001 * fs);
        fdn[k].assign ((size_t) fdnLen[k], 0.0f);
        fdnPos[k] = 0;
        fdnLp[k] = 0;
        fdnFb[k] = std::pow (0.001f, (float) fdnLen[k] / (layout->rt60 * (float) fs));
    }
}

void RoomEngine::pullSource (int slot, float* dst, int n)
{
    auto& s = Registry::get().slots[slot];
    auto& st = src[slot];
    const int64_t w = s.writePos.load (std::memory_order_acquire);
    const uint32_t gen = s.generation.load();
    // keep a cushion of one block between writer and reader, so jitter in the order Live
    // processes tracks vs. the Master never causes dropouts (costs one block of latency)
    const int64_t cushion = juce::jmax<int64_t> (maxBlock, (int64_t) (0.012 * fs));   // ~12 ms, independent of the buffer size
    if (gen != st.gen) { st.gen = gen; st.readPos = juce::jmax<int64_t> (0, w - n - cushion); st.fresh = true; }
    int64_t avail = w - st.readPos;
    if (avail > n + 4 * cushion || avail < 0) { st.readPos = juce::jmax<int64_t> (0, w - n - cushion); avail = w - st.readPos; }
    const int take = (int) juce::jmin<int64_t> (avail, n);
    for (int t = 0; t < take; ++t) dst[t] = s.ring[(st.readPos + t) & (SourceSlot::kRing - 1)];
    for (int t = take; t < n; ++t) dst[t] = 0.0f;
    st.readPos += take;
}

float RoomEngine::distanceGainDb (float d, float law, float ref, float curve)
{
    // level relative to the near distance: -law dB per doubling, with the log-distance raised to 'curve'
    const float oct = std::log2 (juce::jmax (d, 0.05f) / juce::jmax (ref, 0.05f));
    const float shaped = oct > 0 ? std::pow (oct, curve) : oct;        // curve only steepens the far side
    return juce::jlimit (-90.0f, 12.0f, -law * shaped);
}

float RoomEngine::centreDist (const SourceSlot& s) const
{
    // distance from the audience centre at ear height
    const float x = s.x.load(), y = s.y.load(), z = s.z.load() - layout->earZ;
    return std::sqrt (x * x + y * y + z * z);
}

float RoomEngine::sourceGain (const SourceSlot& s, const RoomParams& p) const
{
    const float dgain = p.distLaw > 0.001f ? juce::Decibels::decibelsToGain (distanceGainDb (centreDist (s), p.distLaw, p.distRef, p.distCurve), -90.0f) : 1.0f;
    return s.gain.load() * dgain;
}

void RoomEngine::dbap (const SourceSlot& s, std::vector<float>& g, const RoomParams& p) const
{
    const float x = s.x.load(), y = s.y.load(), z = s.z.load(), sp = s.spread.load(), ro = s.rolloff.load(), gain = s.gain.load();
    const float e = -0.5f * ro / 6.0206f, s2 = sp * sp;
    float tot = 0;
    for (size_t i = 0; i < g.size(); ++i)
    {
        const auto& k = layout->speakers[i];
        const float d2 = (x - k.x) * (x - k.x) + (y - k.y) * (y - k.y) + (z - k.z) * (z - k.z) + s2;
        g[i] = std::pow (d2, e);
        tot += g[i] * g[i];
    }
    const float dist = centreDist (s);
    const float dgain = p.distLaw > 0.001f ? juce::Decibels::decibelsToGain (distanceGainDb (dist, p.distLaw, p.distRef, p.distCurve), -90.0f) : 1.0f;
    const float nrm = gain * dgain / std::sqrt (juce::jmax (tot, 1e-12f));
    for (auto& v : g) v *= nrm;
}

void RoomEngine::sphericalHarmonics (int order, float azimuth, float elevation, float* out)
{
    order = juce::jlimit (0, kMaxAmbiOrder, order);
    const double x = std::sin ((double) elevation), c = std::cos ((double) elevation);
    double P[kMaxAmbiOrder + 1][kMaxAmbiOrder + 1] {};   // associated Legendre P_n^m(sin el), no Condon-Shortley phase
    P[0][0] = 1.0;
    for (int m = 1; m <= order; ++m) P[m][m] = (2 * m - 1) * c * P[m - 1][m - 1];
    for (int m = 0; m < order; ++m) P[m + 1][m] = (2 * m + 1) * x * P[m][m];
    for (int m = 0; m <= order; ++m)
        for (int n = m + 2; n <= order; ++n)
            P[n][m] = ((2 * n - 1) * x * P[n - 1][m] - (n + m - 1) * P[n - 2][m]) / (double) (n - m);
    double fact[2 * kMaxAmbiOrder + 2];
    fact[0] = 1.0;
    for (int i = 1; i < 2 * kMaxAmbiOrder + 2; ++i) fact[i] = fact[i - 1] * i;
    for (int n = 0; n <= order; ++n)
        for (int m = -n; m <= n; ++m)
        {
            const int a = std::abs (m);
            const double norm = std::sqrt ((m == 0 ? 1.0 : 2.0) * fact[n - a] / fact[n + a]);   // SN3D
            const double trig = m >= 0 ? std::cos (a * (double) azimuth) : std::sin (a * (double) azimuth);
            out[n * n + n + m] = (float) (norm * P[n][a] * trig);
        }
}

void RoomEngine::buildDecoder (int order)
{
    // sampling decoder on a Fibonacci sphere with max-rE weights: for a plane wave the virtual
    // loudspeaker gains form a beam towards the source
    const int nch = (order + 1) * (order + 1);
    double gN[kAmbiMonitorOrder + 1];
    {
        const double ct = std::cos (juce::degreesToRadians (137.9) / (order + 1.51));
        double p0 = 1.0, p1 = ct;
        gN[0] = 1.0;
        if (order >= 1) gN[1] = ct;
        for (int n = 2; n <= order; ++n) { const double p2 = ((2 * n - 1) * ct * p1 - (n - 1) * p0) / n; gN[n] = p2; p0 = p1; p1 = p2; }
    }
    const double golden = juce::MathConstants<double>::pi * (3.0 - std::sqrt (5.0));
    float sh[kMaxAmbiCh];
    for (int k = 0; k < kAmbiVirtual; ++k)
    {
        const double zz = 1.0 - 2.0 * (k + 0.5) / kAmbiVirtual, r = std::sqrt (1.0 - zz * zz), ph = golden * k;
        const double ax = r * std::cos (ph), ay = r * std::sin (ph);   // AmbiX axes: x front, y left, z up
        virtDir[k][0] = (float) -ay; virtDir[k][1] = (float) ax; virtDir[k][2] = (float) zz;
        sphericalHarmonics (order, (float) std::atan2 (ay, ax), (float) std::asin (zz), sh);
        for (int a = 0; a < (kAmbiMonitorOrder + 1) * (kAmbiMonitorOrder + 1); ++a) dec[k][a] = 0.0f;
        for (int n = 0; n <= order; ++n)
            for (int m = -n; m <= n; ++m)
                dec[k][n * n + n + m] = (float) ((2 * n + 1) * gN[n] * sh[n * n + n + m] / kAmbiVirtual);
    }
    // keep the power of a single source equal to what one speaker would give
    double e = 0;
    sphericalHarmonics (order, 0.3f, 0.2f, sh);
    for (int k = 0; k < kAmbiVirtual; ++k) { double s = 0; for (int a = 0; a < nch; ++a) s += dec[k][a] * sh[a]; e += s * s; }
    const float norm = e > 1e-12 ? (float) (1.0 / std::sqrt (e)) : 1.0f;
    for (int k = 0; k < kAmbiVirtual; ++k) for (int a = 0; a < nch; ++a) dec[k][a] *= norm;
    decOrder = order;
}

void RoomEngine::speakerOffAxis (float c, float amount, float& gain, float& cut)
{
    // a typical two-way monitor: flat to ~25 deg, treble falls away beyond, ~-10 dB broadband behind
    c = juce::jlimit (-1.0f, 1.0f, c);   // rounding can put an on-axis cosine just above 1 (pow of a negative = NaN)
    const float th = juce::radiansToDegrees (std::acos (c));
    gain = 1.0f - amount * 0.7f * std::pow (0.5f * (1.0f - c), 1.5f);
    cut = amount * 0.85f * std::pow (juce::jlimit (0.0f, 1.0f, (th - 25.0f) / 120.0f), 1.2f);
}

void RoomEngine::renderVSrc (VSrc& v, float bx, float by, float bz, const std::vector<float>& dl, float delayOffset, const Speaker* aim,
                             const RoomParams& p, int n, float* outL, float* outR, const float rot[9])
{
    struct { float x, y, z; } S { bx, by, bz };
    // image-source position (first-order reflections off a shoebox room)
    float px = S.x, py = S.y, pz = S.z, refl = 1.0f;
    if (v.kind > 0)
    {
        refl = 0.75f * p.reflections;   // ~ 0.56 energy reflection coefficient at full setting
        switch (v.kind)
        {
            case 1: px = 2 * layout->xMin - S.x; break;
            case 2: px = 2 * layout->xMax - S.x; break;
            case 3: py = 2 * layout->yMin - S.y; break;
            case 4: py = 2 * layout->yMax - S.y; break;
            case 5: pz = -S.z; break;                          // floor
            default: pz = 2 * layout->ceiling - S.z; break;    // ceiling
        }
    }
    const float wx = px - p.lx, wy = py - p.ly, wz = pz - layout->earZ;
    const float dist = juce::jmax (0.3f, std::sqrt (wx * wx + wy * wy + wz * wz));
    const float hx = (rot[0] * wx + rot[1] * wy + rot[2] * wz) / dist;
    const float hy = (rot[3] * wx + rot[4] * wy + rot[5] * wz) / dist;
    const float hz = (rot[6] * wx + rot[7] * wy + rot[8] * wz) / dist;

    const auto& tri = model->lookup (hx, hy, hz);
    const float D = juce::jmax (0.0f, (dist - delayOffset) / 343.0f * (float) fs);
    float dL = D, dR = D;
    for (int k = 0; k < 3; ++k) { dL += tri.w[k] * model->dL[(size_t) tri.i[k]]; dR += tri.w[k] * model->dR[(size_t) tri.i[k]]; }
    const float att = 0.5f * (1.0f + hy);
    const float G = refl * (1.0f / juce::jmax (dist, 0.5f)) * ((1.0f - p.focus) + p.focus * att * att);
    // front/back contrast: treble cut + slight level drop behind, presence lift in front
    const float rear = juce::jlimit (0.0f, 1.0f, -hy * 1.2f);                 // 0 at the sides, 1 behind
    const float front = juce::jlimit (0.0f, 1.0f, hy * 1.2f);
    const float cut = juce::jlimit (0.0f, 0.97f, p.rearShadow * 0.95f * std::pow (rear, 1.2f));
    const float lift = p.rearShadow * 0.4f * std::pow (front, 1.5f);
    const float depth = cut - lift;                                             // > 0 cuts treble, < 0 lifts it
    float Gc = G * (1.0f - 0.3f * p.rearShadow * rear);
    float depthAll = depth;
    if (aim != nullptr && p.speakerDirectivity > 0.001f)
    {
        // direction the sound leaves the speaker towards the listener; for a reflection, mirror it back
        float ex = -wx / dist, ey = -wy / dist, ez = -wz / dist;
        if (v.kind == 1 || v.kind == 2) ex = -ex;
        else if (v.kind == 3 || v.kind == 4) ey = -ey;
        else if (v.kind >= 5) ez = -ez;
        float dg, dc;
        speakerOffAxis (ex * aim->ax + ey * aim->ay + ez * aim->az, p.speakerDirectivity, dg, dc);
        Gc *= dg;
        depthAll = juce::jmin (0.97f, depth + dc * (1.0f - juce::jlimit (0.0f, 1.0f, depth)));
    }

    const bool triChanged = tri.i[0] != v.tri.i[0] || tri.i[1] != v.tri.i[1] || tri.i[2] != v.tri.i[2]
                         || tri.w[0] != v.tri.w[0] || tri.w[1] != v.tri.w[1];
    if (triChanged)
    {
        std::memcpy (v.old, v.ir, sizeof (v.ir));
        for (int ear = 0; ear < 2; ++ear)
        {
            const float* h0 = model->ir (tri.i[0], ear);
            const float* h1 = model->ir (tri.i[1], ear);
            const float* h2 = model->ir (tri.i[2], ear);
            for (int t = 0; t < v.taps; ++t)
            {
                float hv = tri.w[0] * h0[t] + tri.w[1] * h1[t] + tri.w[2] * h2[t];
                if (v.taps < HrtfModel::kTaps && t >= v.taps - 8) hv *= 0.5f + 0.5f * std::cos (3.14159265f * (float) (t - (v.taps - 8)) / 8.0f);
                v.ir[ear][v.taps - 1 - t] = hv;   // store reversed
            }
        }
        v.fading = v.tri.i[0] >= 0;
        v.tri = tri;
    }
    if (v.prevDL < 0) { v.prevDL = dL; v.prevDR = dR; v.prevG = Gc; }

    const int H = v.taps;
    const float ddL = (dL - v.prevDL) / (float) n, ddR = (dR - v.prevDR) / (float) n, dg = (Gc - v.prevG) / (float) n;
    for (int ear = 0; ear < 2; ++ear)
    {
        float* cur = v.hist[ear].data() + (H - 1);
        const float d0 = ear == 0 ? v.prevDL : v.prevDR, dd = ear == 0 ? ddL : ddR;
        for (int t = 0; t < n; ++t)
        {
            // read position in double precision: a float can't hold the sample counter exactly
            // beyond 2^24 samples (~6 min), which made every delay line jitter ("ringing")
            const double rp = (double) (widx + t) - (double) (d0 + dd * (float) (t + 1));
            const double fl = std::floor (rp);
            const int64_t i0 = (int64_t) fl;
            const float fr = (float) (rp - fl);
            const float a = dl[(size_t) (i0 & dMask)], b = dl[(size_t) ((i0 + 1) & dMask)];
            cur[t] = (a + (b - a) * fr) * (v.prevG + dg * (float) (t + 1));
        }
        const float* hist = v.hist[ear].data();
        float* out = ear == 0 ? outL : outR;
        float* y = vout.data();
        const float* hn = v.ir[ear];
        if (! v.fading)
            for (int t = 0; t < n; ++t) y[t] = dot (hn, hist + t, H);
        else
        {
            const float* ho = v.old[ear];
            for (int t = 0; t < n; ++t)
            {
                const float w = fade[(size_t) t];
                y[t] = dot (ho, hist + t, H) * (1.0f - w) + dot (hn, hist + t, H) * w;
            }
        }
        // rear shadow: high-shelf cut (x - depth * highpass(x)), depth ramped across the block
        const float dp0 = v.prevDepth < -10.0f ? depthAll : v.prevDepth, ddp = (depthAll - dp0) / (float) n;
        float z = v.lpz[ear];
        if (std::abs (dp0) < 1e-4f && std::abs (depthAll) < 1e-4f)
        {
            for (int t = 0; t < n; ++t) { z += (y[t] - z) * shelfA; out[t] += y[t]; }
        }
        else
            for (int t = 0; t < n; ++t)
            {
                z += (y[t] - z) * shelfA;
                out[t] += y[t] - (dp0 + ddp * (float) (t + 1)) * (y[t] - z);
            }
        v.lpz[ear] = z;
        std::memmove (v.hist[ear].data(), v.hist[ear].data() + n, sizeof (float) * (size_t) (H - 1));
    }
    v.fading = false;
    v.prevDL = dL; v.prevDR = dR; v.prevG = Gc; v.prevDepth = depthAll;
}

void RoomEngine::resetState()
{
    for (auto& k : spk) { std::fill (k.dline.begin(), k.dline.end(), 0.0f); k.hp.z1 = k.hp.z2 = 0; }
    for (auto& v : vsrc) { for (auto& h : v.hist) std::fill (h.begin(), h.end(), 0.0f); v.prevDL = -1; v.tri = { { -1, -1, -1 }, { 0, 0, 0 } }; }
    for (int q = 0; q < 4; ++q) { std::fill (fdn[q].begin(), fdn[q].end(), 0.0f); fdnLp[q] = 0; }
    for (auto& s : src) s.fresh = true;
    limGain = 1.0f;
    statResets.fetch_add (1);
}

void RoomEngine::process (float* outL, float* outR, int n, const RoomParams& p, Recorder* rec, Recorder* ambiRec)
{
    const auto t0 = juce::Time::getHighResolutionTicks();
    auto& reg = Registry::get();
    const int N = (int) spk.size();
    n = juce::jmin (n, maxBlock);

    // pick up a newly built HRTF model / headphone EQ (built off the audio thread)
    if (auto pm = std::atomic_load (&pendingModel); pm && pm != model && std::abs (pm->fs - fs) < 1.0)
    {
        model = pm;
        for (auto& v : vsrc) { v.tri = { { -1, -1, -1 }, { 0, 0, 0 } }; v.prevDL = -1; }
    }
    if (auto pe = std::atomic_load (&pendingEq); pe != hpEq) { hpEq = pe; if (hpEq) hpEq->prepare (fs); }

    for (auto& f : feed) std::fill (f.begin(), f.begin() + n, 0.0f);

    // Ambisonics bus: the chosen order, or 3rd order just for the binaural monitor
    const int encOrder = juce::jlimit (0, kMaxAmbiOrder, p.ambiOrder > 0 ? p.ambiOrder : (p.ambiMonitor && p.mode == 0 ? 3 : 0));
    const int nAmbi = (encOrder + 1) * (encOrder + 1);
    if (encOrder != lastEncOrder) { for (auto& s : src) s.shFresh = true; lastEncOrder = encOrder; }
    if (encOrder > 0) for (int c = 0; c < nAmbi; ++c) std::fill (ambi[(size_t) c].begin(), ambi[(size_t) c].begin() + n, 0.0f);

    // 1. sources -> speaker feeds (DBAP, gains ramped across the block)
    int nSources = 0;
    for (int sIdx = 0; sIdx < Registry::kMaxSources; ++sIdx)
    {
        auto& s = reg.slots[sIdx];
        if (s.active.load() == 0) continue;
        ++nSources;
        pullSource (sIdx, tmp.data(), n);
        for (int t = 0; t < n; ++t) if (! std::isfinite (tmp[(size_t) t])) tmp[(size_t) t] = 0.0f;
        {
            // Live mixer link: track fader / mute / solo (ramped). Without the link (or stale) = unity.
            const double now = juce::Time::getMillisecondCounterHiRes();
            const float target = now - s.mixTime.load() < 3000.0 ? s.mix.load() : 1.0f;
            auto& stm = src[sIdx];
            const float m0 = stm.prevMix, dm = (target - m0) / (float) n;
            if (m0 != 1.0f || target != 1.0f)
                for (int t = 0; t < n; ++t) tmp[(size_t) t] *= m0 + dm * (float) (t + 1);
            stm.prevMix = target;

            // air absorption: a one-pole low-pass closing with distance from the audience centre
            const float dc = centreDist (s);
            const float fc = 20000.0f / (1.0f + p.air * 0.6f * juce::jmax (0.0f, dc - 1.0f));
            const float a1 = p.air > 0.001f ? 1.0f - std::exp (-juce::MathConstants<float>::twoPi * juce::jmin (fc, 0.45f * (float) fs) / (float) fs) : 1.0f;
            const float a0 = stm.prevAirA < 0 ? a1 : stm.prevAirA, da = (a1 - a0) / (float) n;
            if (a0 < 1.0f || a1 < 1.0f)
            {
                float z = stm.airZ;
                for (int t = 0; t < n; ++t) { z += (tmp[(size_t) t] - z) * (a0 + da * (float) (t + 1)); tmp[(size_t) t] = z; }
                stm.airZ = z;
            }
            else stm.airZ = tmp[(size_t) (n - 1)];
            stm.prevAirA = a1;

            // propagation delay (Doppler) for the speaker feeds; direct monitoring does it in the renderer
            for (int t = 0; t < n; ++t) stm.pdl[(size_t) ((widx + t) & dMask)] = tmp[(size_t) t];
            const float want = p.direct ? 0.0f : p.doppler * dc / kC * (float) fs;
            const float step = 0.15f * (float) n;                 // slew limit: at most ~15 % pitch shift
            const float d0 = stm.prevDop, d1 = juce::jlimit (d0 - step, d0 + step, want);
            if (d0 > 0.01f || d1 > 0.01f)
            {
                const float dd = (d1 - d0) / (float) n;
                for (int t = 0; t < n; ++t)
                {
                    const double rp = (double) (widx + t) - (double) (d0 + dd * (float) (t + 1));
                    const double fl = std::floor (rp);
                    const int64_t i0 = (int64_t) fl;
                    const float fr = (float) (rp - fl);
                    const float a = stm.pdl[(size_t) (i0 & dMask)], b = stm.pdl[(size_t) ((i0 + 1) & dMask)];
                    tmp[(size_t) t] = a + (b - a) * fr;
                }
            }
            stm.prevDop = d1;
        }
        float e = 0;
        for (int t = 0; t < n; ++t) e += tmp[(size_t) t] * tmp[(size_t) t];
        s.level.store (std::sqrt (e / (float) n));
        dbap (s, gains, p);
        auto& st = src[sIdx];
        if (encOrder > 0)
        {
            // direction and distance from the centre of the audience at ear height, AmbiX axes
            const float bx = s.y.load(), by = -s.x.load(), bz = s.z.load() - layout->earZ;
            const float h = std::sqrt (bx * bx + by * by), d = std::sqrt (h * h + bz * bz);
            float sh[kMaxAmbiCh];
            sphericalHarmonics (encOrder, std::atan2 (by, bx), std::atan2 (bz, juce::jmax (h, 1e-6f)), sh);
            const float g = sourceGain (s, p);
            const float width = std::atan2 (s.spread.load(), juce::jmax (d, 0.3f));   // Spread blurs the higher orders
            for (int nn = 0; nn <= encOrder; ++nn)
            {
                const float w = g * std::exp (-0.5f * (nn * width) * (nn * width));
                for (int m = -nn; m <= nn; ++m)
                {
                    const int a = nn * nn + nn + m;
                    const float g1 = w * sh[a], g0 = st.shFresh ? g1 : st.prevSH[a], dg = (g1 - g0) / (float) n;
                    if (std::abs (g0) > 1e-7f || std::abs (g1) > 1e-7f)
                    {
                        float* out = ambi[(size_t) a].data();
                        for (int t = 0; t < n; ++t) out[t] += tmp[(size_t) t] * (g0 + dg * (float) (t + 1));
                    }
                    st.prevSH[a] = g1;
                }
            }
            st.shFresh = false;
        }
        if (p.direct && p.mode == 0)
        {
            const float g = sourceGain (s, p);
            for (int t = 0; t < n; ++t) st.dline[(size_t) ((widx + t) & dMask)] = tmp[(size_t) t] * g;
            st.silentBlocks = e > 1e-14f ? 0 : st.silentBlocks + 1;
        }
        if (st.fresh) { st.prevGain = gains; st.fresh = false; }
        for (int i = 0; i < N; ++i)
        {
            const float g0 = st.prevGain[(size_t) i], g1 = gains[(size_t) i];
            if (g0 < 1e-7f && g1 < 1e-7f) continue;
            float* f = feed[(size_t) i].data();
            const float dg = (g1 - g0) / (float) n;
            for (int t = 0; t < n; ++t) f[t] += tmp[(size_t) t] * (g0 + dg * (float) (t + 1));
            st.prevGain[(size_t) i] = g1;
        }
    }

    statSources.store (nSources);
    statBlocks.fetch_add (1);
    {
        double e = 0;
        for (int i = 0; i < N; ++i) for (int t = 0; t < n; ++t) e += (double) feed[(size_t) i][(size_t) t] * feed[(size_t) i][(size_t) t];
        statFeedRms.store ((float) std::sqrt (e / (double) juce::jmax (1, n * N)));
    }
    if (rec != nullptr) rec->write (feedPtrs.data(), n);
    if (ambiRec != nullptr && encOrder > 0 && ambiRec->isRecording() && ambiRec->channels() == nAmbi) ambiRec->write (ambiPtrs.data(), n);
    for (int i = 0; i < N && i < 64; ++i)
    {
        float e = 0;
        for (int t = 0; t < n; ++t) e += feed[(size_t) i][(size_t) t] * feed[(size_t) i][(size_t) t];
        reg.speakerLevel[i].store (std::sqrt (e / (float) n));
        spk[(size_t) i].silentBlocks = e > 1e-14f ? 0 : spk[(size_t) i].silentBlocks + 1;
    }

    // 2a. export mode: raw feeds of one speaker pair
    if (p.mode > 0)
    {
        const int a = 2 * p.mode - 2, b = 2 * p.mode - 1;
        for (int t = 0; t < n; ++t)
        {
            outL[t] = a < N ? feed[(size_t) a][(size_t) t] : 0.0f;
            outR[t] = b < N ? feed[(size_t) b][(size_t) t] : 0.0f;
        }
        for (auto& v : vsrc) v.prevDL = -1;
        widx += n;
        return;
    }

    std::fill (outL, outL + n, 0.0f);
    std::fill (outR, outR + n, 0.0f);
    if (model == nullptr) { widx += n; return; }   // HRTF still being prepared

    // 2b. write speaker signals into their delay lines
    const int monitorMode = p.ambiMonitor ? 2 : p.direct ? 1 : 0;
    if (monitorMode != lastMonitorMode)   // switching monitor mode: restart the renderers' ramps
    {
        for (auto& v : vsrc) v.prevDL = -1;
        for (auto& v : srcV) v.prevDL = -1;
        for (auto& v : ambiV) { v.prevDL = -1; v.tri = { { -1, -1, -1 }, { 0, 0, 0 } }; }
        lastDirect = p.direct;
        lastMonitorMode = monitorMode;
    }
    for (int i = 0; i < (monitorMode != 0 ? 0 : N); ++i)
    {
        auto& k = spk[(size_t) i];
        const float* f = feed[(size_t) i].data();
        for (int t = 0; t < n; ++t) k.dline[(size_t) ((widx + t) & dMask)] = k.hp.tick (f[t]);
    }

    // head orientation: world -> head rotation (yaw, then pitch, then roll)
    float rot[9];
    {
        const float ya = juce::degreesToRadians (p.yawDeg), pi = juce::degreesToRadians (p.pitchDeg), ro = juce::degreesToRadians (p.rollDeg);
        const float basis[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        for (int c = 0; c < 3; ++c)
        {
            const float vx = basis[c][0], vy = basis[c][1], vz = basis[c][2];
            float x = vx * std::cos (ya) + vy * std::sin (ya);
            float y = -vx * std::sin (ya) + vy * std::cos (ya);
            float z = vz;
            const float y2 = y * std::cos (pi) + z * std::sin (pi), z2 = -y * std::sin (pi) + z * std::cos (pi);
            y = y2; z = z2;
            const float x3 = x * std::cos (ro) - z * std::sin (ro), z3 = x * std::sin (ro) + z * std::cos (ro);
            x = x3; z = z3;
            rot[0 + c] = x; rot[3 + c] = y; rot[6 + c] = z;
        }
    }
    for (int t = 0; t < n; ++t) fade[(size_t) t] = (float) (t + 1) / (float) n;

    const int quietLimit = (int) ((double) (dMask + 1) / n) + 2;
    if (monitorMode == 2)
    {
        // binaural Ambisonics: decode to virtual loudspeakers around the listener, render each through the HRTF
        const int M = juce::jmin (encOrder, kAmbiMonitorOrder), nm = (M + 1) * (M + 1);
        if (M != decOrder) buildDecoder (M);
        constexpr float R = 2.0f;   // virtual loudspeaker distance (m)
        // level: as if the virtual loudspeakers stood as far away as the real ones do on average
        float meanD = 0;
        for (const auto& k : layout->speakers) meanD += std::sqrt (k.x * k.x + k.y * k.y + (k.z - layout->earZ) * (k.z - layout->earZ));
        meanD = juce::jmax (1.0f, meanD / (float) juce::jmax<size_t> (1, layout->speakers.size()));
        const float makeup = R / meanD;
        for (int k = 0; k < kAmbiVirtual; ++k)
        {
            auto& dl = ambiDl[(size_t) k];
            float e = 0;
            for (int t = 0; t < n; ++t)
            {
                float v = 0;
                for (int a = 0; a < nm; ++a) v += dec[k][a] * ambi[(size_t) a][(size_t) t];
                v *= makeup;
                dl[(size_t) ((widx + t) & dMask)] = v;
                e += v * v;
            }
            ambiSilent[(size_t) k] = e > 1e-14f ? 0 : ambiSilent[(size_t) k] + 1;
            if (ambiSilent[(size_t) k] > quietLimit) { ambiV[(size_t) k].prevDL = -1; continue; }
            renderVSrc (ambiV[(size_t) k], p.lx + R * virtDir[k][0], p.ly + R * virtDir[k][1], layout->earZ + R * virtDir[k][2],
                        dl, R, nullptr, p, n, outL, outR, rot);
        }
    }
    else if (! p.direct)
    {
        for (auto& v : vsrc)
        {
            if (v.kind > 0 && p.reflections < 0.001f) { v.prevDL = -1; continue; }
            if (spk[(size_t) v.spk].silentBlocks > quietLimit) { v.prevDL = -1; continue; }   // nothing left in the delay line
            const auto& S = layout->speakers[(size_t) v.spk];
            renderVSrc (v, S.x, S.y, S.z, spk[(size_t) v.spk].dline, 0.0f, &S, p, n, outL, outR, rot);
        }
    }
    else
    {
        // direct: every source is a point source at ear height, same HRTF / distance / reflections path
        for (auto& v : srcV)
        {
            const auto& s = reg.slots[v.spk];
            if (s.active.load() == 0 || src[v.spk].silentBlocks > quietLimit) { v.prevDL = -1; continue; }
            if (v.kind > 0 && p.reflections < 0.001f) { v.prevDL = -1; continue; }
            // Doppler amount: remove (1 - doppler) of the direct path's travel time from every path
            const float sx = s.x.load() - p.lx, sy = s.y.load() - p.ly, sz = s.z.load() - layout->earZ;
            const float off = (1.0f - p.doppler) * std::sqrt (sx * sx + sy * sy + sz * sz);
            renderVSrc (v, s.x.load(), s.y.load(), s.z.load(), src[v.spk].dline, off, nullptr, p, n, outL, outR, rot);
        }
    }

    // 3. diffuse late tail, excited by the whole array
    if (p.room > 0.0001f)
    {
        const float inScale = 0.12f / std::sqrt ((float) juce::jmax (1, N));
        for (int t = 0; t < n; ++t)
        {
            float in = 0;
            for (int i = 0; i < N; ++i) in += feed[(size_t) i][(size_t) t];
            in *= inScale;
            float o[4];
            for (int q = 0; q < 4; ++q)
            {
                const float v = fdn[q][(size_t) fdnPos[q]];
                fdnLp[q] += (v - fdnLp[q]) * 0.45f;
                o[q] = fdnLp[q];
            }
            const float hv[4] = { 0.5f * (o[0] + o[1] + o[2] + o[3]), 0.5f * (o[0] - o[1] + o[2] - o[3]),
                                  0.5f * (o[0] + o[1] - o[2] - o[3]), 0.5f * (o[0] - o[1] - o[2] + o[3]) };
            for (int q = 0; q < 4; ++q)
            {
                fdn[q][(size_t) fdnPos[q]] = in + hv[q] * fdnFb[q];
                if (++fdnPos[q] >= fdnLen[q]) fdnPos[q] = 0;
            }
            outL[t] += (o[0] + 0.6f * o[2]) * p.room;
            outR[t] += (o[1] + 0.6f * o[3]) * p.room;
        }
    }

    // 4. headphone correction, makeup (+6 dB: speakers are ~5 m away) and a peak limiter at -0.5 dBFS
    if (hpEq && p.headphoneEq) hpEq->process (outL, outR, n);
    const float g = 2.0f * juce::Decibels::decibelsToGain (p.levelDb);
    const float ceiling = 0.944f, rel = 1.0f - std::exp (-1.0f / (0.1f * (float) fs));
    for (int t = 0; t < n; ++t)
    {
        const float l = outL[t] * g, r = outR[t] * g;
        const float a = juce::jmax (std::abs (l), std::abs (r));
        const float need = a * limGain > ceiling ? ceiling / a : 1.0f;
        limGain = need < limGain ? need : limGain + (1.0f - limGain) * rel;
        outL[t] = l * limGain;
        outR[t] = r * limGain;
    }
    // guard: if anything non-finite got into the signal path, silence this block and reset all state
    float eo = 0;
    for (int t = 0; t < n; ++t) eo += outL[t] * outL[t] + outR[t] * outR[t];
    if (! std::isfinite (eo))
    {
        std::fill (outL, outL + n, 0.0f);
        std::fill (outR, outR + n, 0.0f);
        resetState();
        eo = 0;
    }
    statOutRms.store (std::sqrt (eo / (float) (2 * n)));
    widx += n;
    const double secs = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
    load.store (0.9f * load.load() + 0.1f * (float) (secs / ((double) n / fs)));
}
