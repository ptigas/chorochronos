#include "MotionScript.h"

juce::String MotionScript::defaultCode()
{
    return R"JS(// Chorochronos motion script - live coded. Cmd+Enter to run.
// Called continuously; return where this source is right now.
//   t    : seconds        beat : song position in beats (follows Live's transport)
//   bpm  : tempo
// Return { x, y } in metres (0,0 = audience centre, +y = front, +x = right)
// and optionally z (height above the floor, m), spread (m), gain (dB), rolloff (dB).
// Helpers: TAU, mix, clamp, fract, smoothstep, noise(x), polar(r, angle),
//          orbit(beat, radius, beatsPerTurn, phase), speaker(n),
//          hop(beat, [speakers], beatsEach), glide(beat, [speakers], beatsEach),
//          path(beat) - the path drawn on the map ({x, y}, or null if none)

function pos(t, beat, bpm) {
  return orbit(beat, 4.5, 8);          // one clockwise turn every 2 bars

  // more ideas:
  // return glide(beat, [1, 10, 6, 16, 8, 12, 11, 7, 15, 5, 9], 1);   // slide around the speakers
  // return hop(beat, [3, 4, 13, 14], 0.5);                           // jump between speakers on 8ths
  // var p = orbit(beat, 3 + 2 * Math.sin(TAU * beat / 32), -4);      // breathing counter-clockwise spiral
  // return { x: p.x, y: p.y, spread: 0.5 + noise(t) * 0.4 };
  // return { x: 6 * noise(t * 0.3), y: 5 * noise(t * 0.3 + 17) };   // wandering
  // var p = orbit(beat, 4, 16); return { x: p.x, y: p.y, z: 1.2 + 2 * fract(beat / 16) }; // rising helix
}
)JS";
}

juce::String MotionScript::prelude (const Layout& lay)
{
    juce::String spk = "[";
    for (size_t i = 0; i < lay.speakers.size(); ++i)
    {
        const auto& s = lay.speakers[i];
        spk << (i ? "," : "") << "{ch:" << s.ch << ",x:" << s.x << ",y:" << s.y << ",z:" << s.z << "}";
    }
    spk << "]";
    return juce::String (R"JS(
var PI = Math.PI, TAU = 2 * Math.PI;
var SPEAKERS = )JS") + spk + R"JS(;
function mix(a, b, u) { return a + (b - a) * u; }
function clamp(x, a, b) { return Math.min(Math.max(x, a), b); }
function fract(x) { return x - Math.floor(x); }
function smoothstep(e0, e1, x) { var u = clamp((x - e0) / (e1 - e0), 0, 1); return u * u * (3 - 2 * u); }
function hash(n) { var s = Math.sin(n * 127.1 + 311.7) * 43758.5453; return s - Math.floor(s); }
function noise(x) { var i = Math.floor(x), f = x - i, u = f * f * (3 - 2 * f); return mix(hash(i), hash(i + 1), u) * 2 - 1; }
function polar(r, a) { return { x: r * Math.sin(a), y: r * Math.cos(a) }; }      // a = 0: front, clockwise
function orbit(beat, r, beatsPerTurn, phase) { return polar(r, TAU * (beat / (beatsPerTurn || 8) + (phase || 0))); }
function speaker(n) { var s = SPEAKERS[((Math.round(n) - 1) % SPEAKERS.length + SPEAKERS.length) % SPEAKERS.length]; return { x: s.x, y: s.y }; }
function hop(beat, list, each) { var k = Math.floor(beat / (each || 1)); return speaker(list[((k % list.length) + list.length) % list.length]); }
function glide(beat, list, each) {
  var p = beat / (each || 1), k = Math.floor(p), u = smoothstep(0, 1, p - k), n = list.length;
  var a = speaker(list[((k % n) + n) % n]), b = speaker(list[(((k + 1) % n) + n) % n]);
  return { x: mix(a.x, b.x, u), y: mix(a.y, b.y, u) };
}
function path(beat) {   // PATH = { beats: loop length, p: [[t 0..1, x, y], ...] }
  if (!PATH || PATH.p.length < 2) return null;
  var p = PATH.p, u = fract(beat / PATH.beats), lo = 0, hi = p.length - 1;
  if (u <= p[0][0]) return { x: p[0][1], y: p[0][2] };
  if (u >= p[hi][0]) return { x: p[hi][1], y: p[hi][2] };
  while (hi - lo > 1) { var m = (lo + hi) >> 1; if (p[m][0] <= u) lo = m; else hi = m; }
  var w = (u - p[lo][0]) / Math.max(1e-9, p[hi][0] - p[lo][0]);
  return { x: mix(p[lo][1], p[hi][1], w), y: mix(p[lo][2], p[hi][2], w) };
}
)JS";
}

juce::Result MotionScript::compile (const juce::String& userCode, const Layout& lay, const juce::String& pathDecl)
{
    auto e = std::make_unique<juce::JavascriptEngine>();
    e->maximumExecutionTime = juce::RelativeTime::seconds (1.0);
    auto r = e->execute (prelude (lay) + "\n" + pathDecl + "\n" + userCode);
    if (r.wasOk())
    {
        // must define pos(); try one call
        juce::Result cr = juce::Result::ok();
        juce::var args[] = { 0.0, 0.0, 120.0 };
        e->callFunction ("pos", juce::var::NativeFunctionArgs ({}, args, 3), &cr);
        if (cr.failed()) r = juce::Result::fail ("pos(): " + cr.getErrorMessage());
    }
    {
        const juce::SpinLock::ScopedLockType el (errLock);
        compileError = r.failed() ? r.getErrorMessage() : juce::String();
        runtimeError.clear();
    }
    if (r.failed()) return r;
    e->maximumExecutionTime = juce::RelativeTime::milliseconds (5);
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        engine = std::move (e);   // old engine destroyed after the lock is released (moved into e)
    }
    ready.store (true);
    return r;
}

bool MotionScript::eval (double t, double beat, double bpm, Out& out)
{
    if (! ready.load()) return false;
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked() || engine == nullptr) return false;
    juce::Result r = juce::Result::ok();
    juce::var args[] = { t, beat, bpm };
    const juce::var v = engine->callFunction ("pos", juce::var::NativeFunctionArgs ({}, args, 3), &r);
    if (r.failed())
    {
        const juce::SpinLock::ScopedTryLockType el (errLock);
        if (el.isLocked()) runtimeError = r.getErrorMessage();
        return false;
    }
    auto num = [] (const juce::var& x, float& dst) { if (x.isDouble() || x.isInt() || x.isInt64()) { const double d = (double) x; if (std::isfinite (d)) { dst = (float) d; return true; } } return false; };
    out = Out{};
    if (v.isArray() && v.size() >= 2)
        out.hasXY = num (v[0], out.x) && num (v[1], out.y);
    if (v.isArray() && v.size() >= 3) out.hasZ = num (v[2], out.z);
    if (v.isObject())
    {
        out.hasXY = num (v.getProperty ("x", {}), out.x) && num (v.getProperty ("y", {}), out.y);
        out.hasZ = num (v.getProperty ("z", {}), out.z);
        out.hasSpread = num (v.getProperty ("spread", {}), out.spread);
        out.hasGain = num (v.getProperty ("gain", {}), out.gainDb);
        out.hasRolloff = num (v.getProperty ("rolloff", {}), out.rolloff);
    }
    return out.hasXY || out.hasZ || out.hasSpread || out.hasGain || out.hasRolloff;
}

juce::String MotionScript::lastError() const
{
    const juce::SpinLock::ScopedLockType el (errLock);
    return compileError.isNotEmpty() ? compileError : runtimeError;
}

void MotionScript::clearRuntimeError()
{
    const juce::SpinLock::ScopedLockType el (errLock);
    runtimeError.clear();
}
