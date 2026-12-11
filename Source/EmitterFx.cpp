// DSP of the spatial effects Drift, Ricochet, Swarm and Spectral (Scatter and Ring are in Emitter.cpp).
#include "Emitter.h"
#include <cmath>

float EmitterProcessor::readHist (double pos) const
{
    const int mask = (int) hist.size() - 1;
    const double fl = std::floor (pos);
    const int64_t i0 = (int64_t) fl;
    const float fr = (float) (pos - fl);
    const float a = hist[(size_t) (i0 & mask)], b = hist[(size_t) ((i0 + 1) & mask)];
    return a + (b - a) * fr;
}

// ------------------------------------------------------------------ Drift
// Repeat k is the input k * Time later, heard Speed * k * Time metres out from the origin, turned by
// k * Spiral. With Stretch > 1 every repeat is granulated with grains Stretch^k longer and positions
// smeared over a window that also grows with Stretch^k: the echoes blur as they travel. Tape makes the
// grains play slower too, so the pitch falls with distance.
void EmitterProcessor::renderDrift (const float* in, int n)
{
    const int mask = (int) hist.size() - 1;
    for (int t = 0; t < n; ++t) hist[(size_t) ((histW + t) & mask)] = in[t];

    static const double syncBeats[] = { 0, 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 4.0 };
    const int sync = juce::jlimit (0, 7, (int) p ("sync"));
    const double T = sync > 0 ? syncBeats[sync] * 60.0 / bpm : (double) p ("time");
    const int reps = nVoices.load();
    const float decay = p ("decay"), speed = p ("speed"), dir = p ("direction"), spiral = p ("spiral");
    const float stretch = p ("stretch"), darken = p ("darken"), widen = p ("widen"), spread = p ("spread");
    const bool tape = p ("tape") > 0.5f;
    const float ox = p ("x"), oy = p ("y"), oz = p ("z");
    const double maxBack = (double) mask - 4.0 * maxBlock;

    for (int k = 1; k <= reps; ++k)
    {
        auto& e = echoes[k - 1];
        const double delay = juce::jmin (maxBack * 0.5, k * T * fs);
        const float Sk = juce::jmin (16.0f, std::pow (stretch, (float) k));
        const float gk = juce::Decibels::decibelsToGain (decay * (float) k);
        const float fc = 18000.0f / (1.0f + darken * 0.35f * (float) (k * k));
        const float a = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * juce::jmin (fc, 0.45f * (float) fs) / (float) fs);
        float* out = vbuf.data();
        if (Sk < 1.001f)
        {
            for (int t = 0; t < n; ++t) out[t] = readHist ((double) (histW + t) - delay);
        }
        else
        {
            // true time-stretch without growing latency: every Time a new window starts replaying the next
            // Time-long slice, slowed down by Sk (Hann grains, 50 % overlap); about Sk windows overlap
            const double Tn = juce::jmax (64.0, T * fs);
            const double Sc = juce::jmin ((double) Sk, (double) kDriftWindows - 1.0);
            const double rate = tape ? 1.0 / Sc : 1.0;
            const int len = juce::jlimit (64, juce::jmax (64, (int) (0.5 * delay)), (int) (0.08 * fs));
            const float wg = 1.0f / std::sqrt ((float) Sc);
            for (int t = 0; t < n; ++t)
            {
                const double now = (double) (histW + t);
                if (e.nextStart < 0 || now >= e.nextStart)
                {
                    for (auto& w : e.w)
                        if (! w.on && ! w.g[0].on && ! w.g[1].on)
                        {
                            w.on = true; w.start = now; w.r0 = now - delay; w.life = Sc * Tn; w.since = 0;
                            break;
                        }
                    e.nextStart = (e.nextStart < 0 ? now : e.nextStart) + Tn;
                }
                float s = 0;
                for (auto& w : e.w)
                {
                    if (w.on && now - w.start >= w.life) w.on = false;
                    if (w.on && --w.since <= 0)
                    {
                        auto& g = w.g[w.next];
                        w.next ^= 1;
                        g.on = true; g.age = 0; g.len = len;
                        g.read = w.r0 + (now - w.start) / Sc;   // the read position walks through the slice 1/Sk as fast
                        w.since = len / 2;
                    }
                    for (auto& g : w.g)
                    {
                        if (! g.on) continue;
                        const float hw = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) g.age / (float) g.len);
                        s += readHist (g.read + g.age * rate) * hw;
                        if (++g.age >= g.len) g.on = false;
                    }
                }
                out[t] = s * wg;
            }
        }
        float z = e.lp;
        for (int t = 0; t < n; ++t) { z += (out[t] - z) * a; out[t] = z * gk; }   // further out = darker
        e.lp = z;
        const float az = juce::degreesToRadians (dir + spiral * (float) (k - 1));
        const float d = speed * (float) (k * T);
        writeVoice (k - 1, out, n, ox + d * std::sin (az), oy + d * std::cos (az), oz, spread * (1.0f + widen * (float) k));
    }
    histW += n;
}

// ------------------------------------------------------------------ Ricochet
// An onset launches a ball from the origin. It rolls across the room at Speed (reflecting off the walls)
// while bouncing on the floor: bounce i comes First * Restitution^i after the previous one, quieter by
// Restitution^i. Every bounce replays the onset (Hit Length) from wherever the ball is.
void EmitterProcessor::renderRicochet (const float* in, int n)
{
    const int mask = (int) hist.size() - 1;
    const float sens = p ("sens"), speed = p ("speed"), dir = p ("direction"), jitter = p ("jitter");
    const float first = p ("bounce"), rest = p ("restitution"), hitLen = p ("hitlen"), spread = p ("spread");
    const float ox = p ("x"), oy = p ("y"), oz = p ("z");
    const int nb = nVoices.load();
    auto& reg = Registry::get();
    const float x0 = reg.layout.xMin, x1 = reg.layout.xMax, y0 = reg.layout.yMin, y1 = reg.layout.yMax;
    const float fa = 1.0f - std::exp (-1.0f / (0.001f * (float) fs)), fr = 1.0f - std::exp (-1.0f / (0.03f * (float) fs));
    const float sa = 1.0f - std::exp (-1.0f / (0.3f * (float) fs));
    const float thr = 1.4f + (1.0f - sens) * 5.0f;

    for (int t = 0; t < n; ++t)
    {
        hist[(size_t) ((histW + t) & mask)] = in[t];
        const float a = std::abs (in[t]);
        envFast += (a - envFast) * (a > envFast ? fa : fr);
        envSlow += (a - envSlow) * sa;
        if (refractory > 0) { --refractory; continue; }
        if (envFast > 0.01f * (1.2f - sens) && envFast > thr * envSlow)
        {
            // launch: a free ball, else the one with the least energy left
            int b = 0;
            for (int i = 0; i < nb; ++i) if (! balls[i].on && ! balls[i].grainOn) { b = i; break; } else if (balls[i].hitGain < balls[b].hitGain) b = i;
            auto& B = balls[b];
            B = {};
            B.on = true;
            B.t0 = histW + t - (int64_t) (0.002 * fs);   // catch the attack
            B.x = ox; B.y = oy;
            const float az = juce::degreesToRadians (dir + jitter * (2.0f * rng.nextFloat() - 1.0f));
            B.vx = speed * std::sin (az); B.vy = speed * std::cos (az);
            B.interval = first; B.nextHit = first;
            refractory = (int) (0.12 * fs);
        }
    }

    const double dt = n / fs;
    for (int b = 0; b < nb; ++b)
    {
        auto& B = balls[b];
        float* out = vbuf.data();
        // bounces due in this block start a replay of the onset
        if (B.on)
        {
            const double tEnd = (double) (histW + n - B.t0) / fs;
            while (B.on && B.nextHit <= tEnd)
            {
                B.grainOn = true;
                B.grainStart = B.t0 + (int64_t) (B.nextHit * fs);
                B.grainAge = 0;
                B.grainLen = juce::jmax (16, (int) (hitLen * 0.001f * fs));
                B.grainGain = std::pow (rest, (float) B.hits);
                ++B.hits;
                B.interval *= rest;
                B.nextHit += B.interval;
                B.hitGain = B.grainGain * rest;
                if (B.hitGain < 0.02f || B.interval < 0.012) B.on = false;   // the ball comes to rest
            }
            // roll across the floor, reflecting off the walls
            B.x += B.vx * dt; B.y += B.vy * dt;
            if (B.x < x0) { B.x = 2 * x0 - B.x; B.vx = -B.vx; } else if (B.x > x1) { B.x = 2 * x1 - B.x; B.vx = -B.vx; }
            if (B.y < y0) { B.y = 2 * y0 - B.y; B.vy = -B.vy; } else if (B.y > y1) { B.y = 2 * y1 - B.y; B.vy = -B.vy; }
        }
        for (int t = 0; t < n; ++t)
        {
            out[t] = 0.0f;
            if (! B.grainOn || histW + t < B.grainStart) continue;
            const float w = B.grainAge < 32 ? (float) B.grainAge / 32.0f
                                            : 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) (B.grainAge - 32) / (float) juce::jmax (1, B.grainLen - 32));
            out[t] = hist[(size_t) ((B.t0 + B.grainAge) & mask)] * w * B.grainGain;   // always behind the write position
            if (++B.grainAge >= B.grainLen) B.grainOn = false;
        }
        writeVoice (b, out, n, (float) B.x, (float) B.y, oz * 0.5f, spread);
    }
    histW += n;
}

// ------------------------------------------------------------------ Swarm
// Boids: cohesion, separation, alignment, a pull towards the leader (the origin) and some wandering.
// Each bird sings the input with its own slowly drifting delay (a chorus that has flown apart).
void EmitterProcessor::renderSwarm (const float* in, int n)
{
    const int mask = (int) hist.size() - 1;
    for (int t = 0; t < n; ++t) hist[(size_t) ((histW + t) & mask)] = in[t];
    const int nb = nVoices.load();
    const float ox = p ("x"), oy = p ("y"), oz = p ("z");
    const float vmax = p ("speed"), coh = p ("cohesion"), sep = p ("separation"), ali = p ("alignment");
    const float wan = p ("wander"), lead = p ("leader"), vert = p ("height"), spread = p ("spread");
    const float delays = p ("delays") * 0.001f * (float) fs;
    auto& reg = Registry::get();
    const float x0 = reg.layout.xMin, x1 = reg.layout.xMax, y0 = reg.layout.yMin, y1 = reg.layout.yMax, ceil = reg.layout.ceiling;
    if (! boidsInit)
    {
        juce::Random r (77);
        for (auto& b : boids)
        {
            b.x = ox + (r.nextFloat() - 0.5f) * 3; b.y = oy + (r.nextFloat() - 0.5f) * 3; b.z = oz;
            b.vx = (r.nextFloat() - 0.5f) * vmax; b.vy = (r.nextFloat() - 0.5f) * vmax;
            b.baseDelay = r.nextFloat(); b.phase = r.nextFloat() * 6.28f; b.rate = 0.05f + 0.25f * r.nextFloat();
        }
        boidsInit = true;
    }
    const float dt = (float) (n / fs);
    float cx = 0, cy = 0, cz = 0, avx = 0, avy = 0;
    for (int i = 0; i < nb; ++i) { cx += boids[i].x; cy += boids[i].y; cz += boids[i].z; avx += boids[i].vx; avy += boids[i].vy; }
    const float inv = 1.0f / (float) juce::jmax (1, nb);
    cx *= inv; cy *= inv; cz *= inv; avx *= inv; avy *= inv;
    const float g = 1.0f / std::sqrt ((float) juce::jmax (1, nb));
    for (int i = 0; i < nb; ++i)
    {
        auto& b = boids[i];
        float ax = coh * 0.8f * (cx - b.x) + ali * 1.5f * (avx - b.vx) + lead * 0.6f * (ox - b.x);
        float ay = coh * 0.8f * (cy - b.y) + ali * 1.5f * (avy - b.vy) + lead * 0.6f * (oy - b.y);
        float az = coh * 0.8f * (cz - b.z) + lead * 0.6f * (oz - b.z);
        for (int j = 0; j < nb; ++j)
        {
            if (j == i) continue;
            const float dx = b.x - boids[j].x, dy = b.y - boids[j].y, d2 = dx * dx + dy * dy + 0.01f;
            if (d2 < 4.0f) { ax += sep * 2.0f * dx / d2; ay += sep * 2.0f * dy / d2; }
        }
        ax += wan * 4.0f * (rng.nextFloat() - 0.5f) * vmax;
        ay += wan * 4.0f * (rng.nextFloat() - 0.5f) * vmax;
        az += vert * 3.0f * (rng.nextFloat() - 0.5f);
        b.vx += ax * dt; b.vy += ay * dt; b.vz += az * dt;
        const float v = std::sqrt (b.vx * b.vx + b.vy * b.vy);
        if (v > vmax) { b.vx *= vmax / v; b.vy *= vmax / v; }
        b.vz = juce::jlimit (-vmax * vert, vmax * vert, b.vz);
        b.x += b.vx * dt; b.y += b.vy * dt; b.z += b.vz * dt;
        if (b.x < x0) { b.x = x0; b.vx = std::abs (b.vx); } else if (b.x > x1) { b.x = x1; b.vx = -std::abs (b.vx); }
        if (b.y < y0) { b.y = y0; b.vy = std::abs (b.vy); } else if (b.y > y1) { b.y = y1; b.vy = -std::abs (b.vy); }
        b.z = juce::jlimit (0.3f, juce::jmax (0.5f, ceil - 0.2f), b.z);

        float* out = vbuf.data();
        for (int t = 0; t < n; ++t)
        {
            b.phase += b.rate * juce::MathConstants<float>::twoPi / (float) fs;
            const float d = 1.0f + delays * (0.15f + 0.85f * b.baseDelay) * (1.0f + 0.15f * std::sin (b.phase));
            out[t] = readHist ((double) (histW + t) - d) * g;
        }
        writeVoice (i, out, n, b.x, b.y, b.z, spread);
    }
    histW += n;
}

// ------------------------------------------------------------------ Spectral
// STFT (1024, hop 256, sqrt-Hann in and out). Bins are split into log-spaced bands between Low Edge and
// High Edge (band 0 also takes everything below, the last band everything above); every band is resynthesised
// on its own and placed on a ring (low -> high clockwise) or a line.
void EmitterProcessor::renderSpectral (const float* in, int n)
{
    const int nb = nVoices.load();
    float lo = p ("lo"), hi = p ("hi");
    if (hi < lo * 1.5f) hi = lo * 1.5f;
    // band edges in bins
    int edge[kMaxVoices + 1];
    edge[0] = 0;
    for (int b = 1; b < nb; ++b)
    {
        const double f = lo * std::pow ((double) hi / lo, (double) (b - 1) / juce::jmax (1, nb - 2));
        edge[b] = juce::jlimit (edge[b - 1] + 1, kFft / 2, (int) std::round (f / fs * kFft));
    }
    edge[nb] = kFft / 2 + 1;

    for (int t = 0; t < n; ++t)
    {
        inRing[(size_t) inPos] = in[t];
        inPos = (inPos + 1) & (kFft - 1);
        if (++hopCount >= kHop)
        {
            hopCount = 0;
            // the last kFft input samples (oldest first), windowed
            for (int i = 0; i < kFft; ++i) frame[(size_t) i] = inRing[(size_t) ((inPos + i) & (kFft - 1))] * win[(size_t) i];
            std::fill (frame.begin() + kFft, frame.end(), 0.0f);
            fft->performRealOnlyForwardTransform (frame.data());
            for (int b = 0; b < nb; ++b)
            {
                std::fill (spec.begin(), spec.end(), 0.0f);
                for (int k = edge[b]; k < edge[b + 1]; ++k) { spec[(size_t) (2 * k)] = frame[(size_t) (2 * k)]; spec[(size_t) (2 * k + 1)] = frame[(size_t) (2 * k + 1)]; }
                fft->performRealOnlyInverseTransform (spec.data());
                // overlap-add from the current output position (sqrt-Hann^2 at 75 % overlap sums to 2)
                float* acc = bandOut[b].data();
                for (int i = 0; i < kFft; ++i) acc[(size_t) ((outPos + i) & (kFft - 1))] += spec[(size_t) i] * win[(size_t) i] * 0.5f;
            }
        }
        // one finished sample per band
        for (int b = 0; b < nb; ++b)
        {
            float& v = bandOut[b][(size_t) outPos];
            bandBlock[b][(size_t) t] = v;
            v = 0.0f;
        }
        outPos = (outPos + 1) & (kFft - 1);
    }

    const float radius = p ("radius"), rot = p ("rotate"), angle = p ("angle"), lift = p ("lift"), spread = p ("spread");
    const float cx = p ("x"), cy = p ("y"), cz = p ("z");
    const bool line = p ("layout") > 0.5f;
    for (int b = 0; b < nb; ++b)
    {
        const float u = nb > 1 ? (float) b / (float) (nb - 1) : 0.5f;
        float x, y;
        if (line)
        {
            const float a = juce::degreesToRadians (angle + 90.0f + (float) rotPhase);   // default: low on the left -> high on the right
            const float s = (u - 0.5f) * radius;
            x = cx + s * std::sin (a); y = cy + s * std::cos (a);
        }
        else
        {
            const float a = juce::degreesToRadians (angle + (float) rotPhase) + juce::MathConstants<float>::twoPi * (float) b / (float) nb;
            x = cx + radius * std::sin (a); y = cy + radius * std::cos (a);
        }
        writeVoice (b, bandBlock[b].data(), n, x, y, cz + lift * u, spread);
    }
    rotPhase = std::fmod (rotPhase + rot * n / fs, 360.0);
}
