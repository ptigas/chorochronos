#include "Hrtf.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <thread>

extern "C" {
#include "mysofa.h"
}

namespace
{
constexpr double kPi = juce::MathConstants<double>::pi;

void dirFromAzEl (float azRightDeg, float elDeg, float& x, float& y, float& z)
{
    const float a = juce::degreesToRadians (azRightDeg), e = juce::degreesToRadians (elDeg);
    x = std::cos (e) * std::sin (a);
    y = std::cos (e) * std::cos (a);
    z = std::sin (e);
}
} // namespace

// ============================================================== loading
bool HrirRaw::fromArsh (const void* data, size_t bytes, HrirRaw& out, juce::String& err)
{
    juce::MemoryInputStream in (data, bytes, false);
    char magic[4] {};
    if (in.read (magic, 4) != 4 || std::memcmp (magic, "ARSH", 4) != 0) { err = "not an .arshrtf file"; return false; }
    if (in.readInt() != 1) { err = "unsupported .arshrtf version"; return false; }
    HrirRaw r;
    r.fs = in.readFloat();
    const int n = in.readInt();
    r.length = in.readInt();
    if (n <= 0 || r.length <= 0 || r.length > 8192) { err = "bad header"; return false; }
    r.x.resize ((size_t) n); r.y.resize ((size_t) n); r.z.resize ((size_t) n);
    r.L.resize ((size_t) n * (size_t) r.length); r.R.resize ((size_t) n * (size_t) r.length);
    for (int i = 0; i < n; ++i)
    {
        const float az = in.readFloat(), el = in.readFloat();
        dirFromAzEl (az, el, r.x[(size_t) i], r.y[(size_t) i], r.z[(size_t) i]);
        const int bytesPerEar = r.length * 4;
        if (in.read (r.L.data() + (size_t) i * (size_t) r.length, bytesPerEar) != bytesPerEar
            || in.read (r.R.data() + (size_t) i * (size_t) r.length, bytesPerEar) != bytesPerEar)
        { err = "truncated file"; return false; }
    }
    out = std::move (r);
    return true;
}

bool HrirRaw::fromSofa (const juce::File& file, HrirRaw& out, juce::String& err)
{
    int e = 0;
    MYSOFA_HRTF* h = mysofa_load (file.getFullPathName().toRawUTF8(), &e);
    if (h == nullptr || e != MYSOFA_OK) { err = "libmysofa could not read the file (error " + juce::String (e) + ")"; if (h) mysofa_free (h); return false; }
    if (h->R != 2) { err = "SOFA file must have 2 receivers (ears)"; mysofa_free (h); return false; }
    mysofa_tocartesian (h);   // SourcePosition -> x front, y left, z up
    HrirRaw r;
    r.name = file.getFileNameWithoutExtension();
    r.fs = h->DataSamplingRate.values != nullptr ? h->DataSamplingRate.values[0] : 48000.0;
    const int M = (int) h->M, N = (int) h->N;
    // optional broadband delays in Data.Delay (samples): prepend them to the IR
    int maxDelay = 0;
    auto delayOf = [&] (int m, int ear) -> int
    {
        if (h->DataDelay.values == nullptr || h->DataDelay.elements == 0) return 0;
        const unsigned idx = h->DataDelay.elements >= (unsigned) (2 * M) ? (unsigned) (m * 2 + ear) : (unsigned) ear;
        return idx < h->DataDelay.elements ? (int) std::lround (h->DataDelay.values[idx]) : 0;
    };
    for (int m = 0; m < M; ++m) maxDelay = std::max ({ maxDelay, delayOf (m, 0), delayOf (m, 1) });
    r.length = N + maxDelay;
    r.x.resize ((size_t) M); r.y.resize ((size_t) M); r.z.resize ((size_t) M);
    r.L.assign ((size_t) M * (size_t) r.length, 0.0f);
    r.R.assign ((size_t) M * (size_t) r.length, 0.0f);
    for (int m = 0; m < M; ++m)
    {
        const float sx = h->SourcePosition.values[m * 3 + 0], sy = h->SourcePosition.values[m * 3 + 1], sz = h->SourcePosition.values[m * 3 + 2];
        const float nrm = std::sqrt (sx * sx + sy * sy + sz * sz) + 1e-9f;
        r.x[(size_t) m] = -sy / nrm;   // right = -left
        r.y[(size_t) m] = sx / nrm;    // front
        r.z[(size_t) m] = sz / nrm;
        for (int ear = 0; ear < 2; ++ear)
        {
            const float* src = h->DataIR.values + ((size_t) m * 2 + (size_t) ear) * (size_t) N;
            float* dst = (ear == 0 ? r.L.data() : r.R.data()) + (size_t) m * (size_t) r.length + (size_t) delayOf (m, ear);
            std::memcpy (dst, src, sizeof (float) * (size_t) N);
        }
    }
    mysofa_free (h);
    out = std::move (r);
    return true;
}

HrirRaw HrirRaw::resampled (double newFs) const
{
    if (std::abs (newFs - fs) < 1.0) return *this;
    HrirRaw o = *this;
    const double ratio = fs / newFs;
    const int newLen = (int) std::ceil (length / ratio);
    const double cutoff = std::min (1.0, newFs / fs);
    const int half = 16;
    o.fs = newFs;
    o.length = newLen;
    o.L.assign ((size_t) size() * (size_t) newLen, 0.0f);
    o.R.assign ((size_t) size() * (size_t) newLen, 0.0f);
    for (int i = 0; i < size(); ++i)
        for (int ear = 0; ear < 2; ++ear)
        {
            const float* src = (ear == 0 ? L.data() : R.data()) + (size_t) i * (size_t) length;
            float* dst = (ear == 0 ? o.L.data() : o.R.data()) + (size_t) i * (size_t) newLen;
            for (int n = 0; n < newLen; ++n)
            {
                const double t = n * ratio;
                double acc = 0;
                const int c = (int) std::floor (t);
                for (int k = c - half; k <= c + half; ++k)
                {
                    if (k < 0 || k >= length) continue;
                    const double xx = (t - k) * cutoff;
                    const double sinc = std::abs (xx) < 1e-9 ? 1.0 : std::sin (kPi * xx) / (kPi * xx);
                    const double w = 0.5 + 0.5 * std::cos (kPi * (t - k) / (half + 1));
                    acc += src[k] * sinc * w * cutoff;
                }
                dst[n] = (float) acc;
            }
        }
    return o;
}

// ============================================================== model
const HrtfModel::Tri& HrtfModel::lookup (float x, float y, float z) const
{
    const float az = std::atan2 (x, y) * 57.2957795f;                  // -180..180, + = right
    const float el = std::asin (juce::jlimit (-1.0f, 1.0f, z)) * 57.2957795f;
    int ia = (int) std::lround (az + 180.0f);
    if (ia >= 360) ia -= 360;
    if (ia < 0) ia += 360;
    const int ie = juce::jlimit (0, 180, (int) std::lround (el + 90.0f));
    return table[(size_t) (ie * 360 + ia)];
}

std::shared_ptr<const HrtfModel> HrtfModel::build (const HrirRaw& rawIn, double hostFs, bool dfe)
{
    const HrirRaw raw = rawIn.resampled (hostFs);
    auto m = std::make_shared<HrtfModel>();
    m->name = raw.name;
    m->fs = hostFs;
    m->diffuseEq = dfe;
    const int D = raw.size();
    m->ndirs = D;
    m->ux = raw.x; m->uy = raw.y; m->uz = raw.z;

    constexpr int order = 11, F = 1 << order;            // 2048-point FFT
    const int bins = F / 2 + 1;
    const int len = std::min (raw.length, F / 2);

    // --- 1. magnitude spectra of all HRIRs
    std::vector<float> mag ((size_t) D * 2 * (size_t) bins);
    {
        juce::dsp::FFT fft (order);
        std::vector<float> buf ((size_t) F * 2);
        for (int d = 0; d < D; ++d)
            for (int ear = 0; ear < 2; ++ear)
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                const float* src = (ear == 0 ? raw.L.data() : raw.R.data()) + (size_t) d * (size_t) raw.length;
                std::copy (src, src + len, buf.begin());
                fft.performFrequencyOnlyForwardTransform (buf.data(), true);
                std::copy (buf.begin(), buf.begin() + bins, mag.begin() + ((size_t) d * 2 + (size_t) ear) * (size_t) bins);
            }
    }

    // --- 2. diffuse-field equalisation (or a single broadband normalisation)
    std::vector<float> eq ((size_t) bins, 1.0f);
    {
        std::vector<double> avg ((size_t) bins, 0.0);
        for (size_t i = 0; i < (size_t) D * 2; ++i)
            for (int k = 0; k < bins; ++k) { const double v = mag[i * (size_t) bins + (size_t) k]; avg[(size_t) k] += v * v; }
        for (auto& v : avg) v /= (double) D * 2.0;
        if (dfe)
        {
            std::vector<double> pre ((size_t) bins + 1, 0.0);
            for (int k = 0; k < bins; ++k) pre[(size_t) k + 1] = pre[(size_t) k] + avg[(size_t) k];
            const double binHz = hostFs / F;
            const int kLo = std::max (1, (int) (60.0 / binHz)), kHi = std::min (bins - 1, (int) (16000.0 / binHz));
            for (int k = 0; k < bins; ++k)
            {
                const int kk = juce::jlimit (kLo, kHi, k);
                const int a = std::max (1, (int) std::floor (kk / 1.12246)), b = std::min (bins - 1, (int) std::ceil (kk * 1.12246));   // 1/3 octave
                const double p = (pre[(size_t) b + 1] - pre[(size_t) a]) / (double) (b - a + 1);
                const double g = 1.0 / std::sqrt (std::max (p, 1e-12));
                eq[(size_t) k] = (float) juce::jlimit (0.125, 8.0, g);                                        // +-18 dB
            }
        }
        else
        {
            double tot = 0;
            for (auto v : avg) tot += v;
            const float g = (float) (1.0 / std::sqrt (std::max (tot / bins, 1e-12)));
            std::fill (eq.begin(), eq.end(), g);
        }
    }

    // --- 3. per direction: ITD (low-passed cross-correlation) + minimum-phase filters
    m->h.assign ((size_t) D * 2 * kTaps, 0.0f);
    m->dL.assign ((size_t) D, 0.0f);
    m->dR.assign ((size_t) D, 0.0f);
    const float headroom = (float) (0.0008 * hostFs);   // 0.8 ms constant so both ears' delays stay positive
    const int maxLag = (int) std::ceil (0.0011 * hostFs);

    auto worker = [&] (int d0, int d1)
    {
        juce::dsp::FFT fft (order);
        std::vector<std::complex<float>> a ((size_t) F), b ((size_t) F);
        std::vector<float> lpL ((size_t) F), lpR ((size_t) F);
        for (int d = d0; d < d1; ++d)
        {
            // ITD: correlate the low-passed (< 1.5 kHz) responses
            for (int ear = 0; ear < 2; ++ear)
            {
                const float* src = (ear == 0 ? raw.L.data() : raw.R.data()) + (size_t) d * (size_t) raw.length;
                for (int n = 0; n < F; ++n) a[(size_t) n] = n < len ? src[n] : 0.0f;
                fft.perform (a.data(), b.data(), false);
                for (int k = 0; k < F; ++k)
                {
                    const double f = std::min (k, F - k) * hostFs / F;
                    const double w = f < 1200 ? 1.0 : (f < 1800 ? 0.5 + 0.5 * std::cos (kPi * (f - 1200) / 600) : 0.0);
                    b[(size_t) k] *= (float) w;
                }
                fft.perform (b.data(), a.data(), true);
                auto& lp = ear == 0 ? lpL : lpR;
                for (int n = 0; n < F; ++n) lp[(size_t) n] = a[(size_t) n].real();
            }
            double best = -1e30; int bestLag = 0;
            std::vector<double> cc ((size_t) (2 * maxLag + 1));
            for (int lag = -maxLag; lag <= maxLag; ++lag)
            {
                double s = 0;
                for (int n = 0; n < len; ++n)
                {
                    const int j = n - lag;
                    if (j >= 0 && j < len) s += (double) lpL[(size_t) n] * lpR[(size_t) j];
                }
                cc[(size_t) (lag + maxLag)] = s;
                if (s > best) { best = s; bestLag = lag; }
            }
            double itd = bestLag;   // > 0: left ear lags
            if (bestLag > -maxLag && bestLag < maxLag)
            {
                const double y0 = cc[(size_t) (bestLag + maxLag - 1)], y1 = cc[(size_t) (bestLag + maxLag)], y2 = cc[(size_t) (bestLag + maxLag + 1)];
                const double den = y0 - 2 * y1 + y2;
                if (std::abs (den) > 1e-12) itd += 0.5 * (y0 - y2) / den;
            }
            m->dL[(size_t) d] = headroom + (float) (0.5 * itd);
            m->dR[(size_t) d] = headroom - (float) (0.5 * itd);

            // minimum phase from the (equalised) magnitude via the real cepstrum
            for (int ear = 0; ear < 2; ++ear)
            {
                const float* mg = mag.data() + ((size_t) d * 2 + (size_t) ear) * (size_t) bins;
                for (int k = 0; k < F; ++k)
                {
                    const int kk = k < bins ? k : F - k;
                    a[(size_t) k] = std::log (std::max (mg[kk] * eq[(size_t) kk], 1e-6f));
                }
                fft.perform (a.data(), b.data(), true);                           // real cepstrum
                for (int n = 0; n < F; ++n)
                {
                    const float w = (n == 0 || n == F / 2) ? 1.0f : (n < F / 2 ? 2.0f : 0.0f);
                    b[(size_t) n] = std::complex<float> (b[(size_t) n].real() * w, 0.0f);
                }
                fft.perform (b.data(), a.data(), false);
                for (int k = 0; k < F; ++k) a[(size_t) k] = std::exp (a[(size_t) k]);
                fft.perform (a.data(), b.data(), true);
                float* dst = m->h.data() + ((size_t) d * 2 + (size_t) ear) * kTaps;
                for (int n = 0; n < kTaps; ++n)
                {
                    const float fade = n < kTaps - 24 ? 1.0f : 0.5f + 0.5f * std::cos ((float) kPi * (float) (n - (kTaps - 24)) / 24.0f);
                    dst[n] = b[(size_t) n].real() * fade;
                }
            }
        }
    };
    const int nThreads = (int) juce::jlimit (1u, 8u, std::thread::hardware_concurrency());
    {
        std::vector<std::thread> th;
        for (int t = 0; t < nThreads; ++t) th.emplace_back (worker, D * t / nThreads, D * (t + 1) / nThreads);
        for (auto& t : th) t.join();
    }

    // --- 4. triangulated (VBAP) interpolation table on a 1 degree grid
    m->table.resize (360 * 181);
    auto tableWorker = [&] (int e0, int e1)
    {
        constexpr int K = 8;
        int idx[K]; float dots[K];
        for (int ie = e0; ie < e1; ++ie)
            for (int ia = 0; ia < 360; ++ia)
            {
                float px, py, pz;
                dirFromAzEl ((float) ia - 180.0f, (float) ie - 90.0f, px, py, pz);
                for (int k = 0; k < K; ++k) { idx[k] = 0; dots[k] = -2.0f; }
                for (int d = 0; d < D; ++d)
                {
                    const float dt = px * m->ux[(size_t) d] + py * m->uy[(size_t) d] + pz * m->uz[(size_t) d];
                    if (dt <= dots[K - 1]) continue;
                    int k = K - 1;
                    while (k > 0 && dots[k - 1] < dt) { dots[k] = dots[k - 1]; idx[k] = idx[k - 1]; --k; }
                    dots[k] = dt; idx[k] = d;
                }
                Tri best { { idx[0], idx[0], idx[0] }, { 1.0f, 0.0f, 0.0f } };
                float bestMin = -1e9f;
                for (int a = 0; a < K; ++a)
                    for (int b = a + 1; b < K; ++b)
                        for (int c = b + 1; c < K; ++c)
                        {
                            const int i0 = idx[a], i1 = idx[b], i2 = idx[c];
                            // solve p = g0 v0 + g1 v1 + g2 v2
                            const double m00 = m->ux[(size_t) i0], m01 = m->ux[(size_t) i1], m02 = m->ux[(size_t) i2];
                            const double m10 = m->uy[(size_t) i0], m11 = m->uy[(size_t) i1], m12 = m->uy[(size_t) i2];
                            const double m20 = m->uz[(size_t) i0], m21 = m->uz[(size_t) i1], m22 = m->uz[(size_t) i2];
                            const double det = m00 * (m11 * m22 - m12 * m21) - m01 * (m10 * m22 - m12 * m20) + m02 * (m10 * m21 - m11 * m20);
                            if (std::abs (det) < 1e-9) continue;
                            const double g0 = (px * (m11 * m22 - m12 * m21) - m01 * (py * m22 - m12 * pz) + m02 * (py * m21 - m11 * pz)) / det;
                            const double g1 = (m00 * (py * m22 - m12 * pz) - px * (m10 * m22 - m12 * m20) + m02 * (m10 * pz - py * m20)) / det;
                            const double g2 = (m00 * (m11 * pz - py * m21) - m01 * (m10 * pz - py * m20) + px * (m10 * m21 - m11 * m20)) / det;
                            const double mn = std::min ({ g0, g1, g2 });
                            if (mn > bestMin)
                            {
                                bestMin = (float) mn;
                                const double s = g0 + g1 + g2;
                                best = { { i0, i1, i2 }, { (float) (g0 / s), (float) (g1 / s), (float) (g2 / s) } };
                            }
                        }
                if (bestMin < -0.05f)   // no enclosing triangle among the neighbours: nearest only
                    best = { { idx[0], idx[0], idx[0] }, { 1.0f, 0.0f, 0.0f } };
                else
                    for (auto& w : best.w) w = std::max (0.0f, w);
                const float s = best.w[0] + best.w[1] + best.w[2];
                for (auto& w : best.w) w /= s;
                m->table[(size_t) (ie * 360 + ia)] = best;
            }
    };
    {
        std::vector<std::thread> th;
        for (int t = 0; t < nThreads; ++t) th.emplace_back (tableWorker, 181 * t / nThreads, 181 * (t + 1) / nThreads);
        for (auto& t : th) t.join();
    }
    return m;
}
