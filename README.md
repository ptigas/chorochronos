# chorochronos

*χωρόχρονος — space-time.*

AU / VST3 plugins for composing spatial music for a **fixed loudspeaker array** (e.g. a 16-channel concert
setup) inside your DAW, and for **hearing that array on headphones** from any seat in the venue.

Built for an acousmatic piece for a 16-loudspeaker room; the speaker layout is a JSON file, so any array works.

![Room view](docs/room.png)

![plugins](https://img.shields.io/badge/plugins-Source%20%2F%20Room-3c78d8) ![formats](https://img.shields.io/badge/formats-AU%20%7C%20VST3-555)

## Tutorial: your first spatial piece in Ableton Live

### 1. Install

Download the zip for your system from the [latest release](https://github.com/ptigas/chorochronos/releases/latest).

- **macOS:** copy the `.vst3` bundles to `~/Library/Audio/Plug-Ins/VST3` (or the `.component` bundles to
  `~/Library/Audio/Plug-Ins/Components` for AU). If macOS blocks them, run
  `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Chorochronos*`.
- **Windows:** copy the `.vst3` folders to `C:\Program Files\Common Files\VST3`.

Restart Live (or rescan plugins). You get two plugins: **Chorochronos Source** and **Chorochronos Room**.

### 2. Set up the session

![Live setup](docs/tut_live_setup.png)

1. Drop **Chorochronos Room** on the **Main** (Master) track. There is only one Room per set.
2. Drop **Chorochronos Source** at the **end** of every track you want to place in space.
3. Put on headphones and press play. Each Source shows up on the Room's map under its track's name.

Tracks without a Source still play normally (the Room passes them through as *Dry*).

### 3. Place your sounds

![Source panel](docs/tut_source_panel.png)

Open a Source and drag its dot on the map, or use **X** and **Y** (metres from the centre of the audience;
+Y is the front/stage). **Spread** makes the sound wider and **Rolloff** decides how tightly it sticks to the
nearest speakers. Every control can be automated in Live, so you can draw movements in automation lanes. To
record a gesture, arm automation and drag the dot while the song plays.

### 4. Listen from a seat

![Room map](docs/tut_room_map.png)

Your hall isn't the default 16-channel layout? Build yours with **Layout → Open layout editor** (see
[Layout editor](#layout-editor)).

The Room's map shows the speakers (red ones are playing) and **you**, the red circle. The lines show which
speakers you hear.

![Listener controls](docs/tut_listener.png)

- **Seat** jumps to a preset listening position. **X / Y** moves you; **Head** turns you. You can also click or drag on the
  map to move, and **Alt-drag** (or right-drag) to turn towards a point. Double-click a speaker to face it; the scroll wheel turns you too.
- **Focus** narrows your hearing towards where you look.
- Under **Perception**, **Front/Back** sets how much darker sounds behind you get. **Reflections** and
  **Late reverb** set how much of the room you hear.

### 5. Speakers or sources

![Direct monitoring](docs/tut_direct.png)

In **Output → Monitor**:
- **Speakers** (default) lets you hear the loudspeaker array as the audience will.
- **Direct** lets you hear each source from where it is, with no speakers in between (lines go straight from
  the sources to you). It's useful for checking motion.

### 6. Move sounds with code

![Motion script](docs/tut_script.png)

Each Source has a small JavaScript editor. Write `pos(t, beat, bpm)` and return where the sound should be.
Press **Cmd+Enter** (Ctrl+Enter on Windows) to run it. The script follows Live's transport, so motion stays
locked to the music. Helpers such as `orbit`, `glide` (slide between speakers) and `hop` (jump between
speakers) cover the common cases. **Example** loads ideas to start from.

### 7. Turn your head (optional)

![Phone head tracking](docs/tut_phone.png)

Scan the QR code with a phone on the same Wi-Fi network and tap **Start**. Accept the certificate warning once.
Lay the phone flat on your head and the sound stays put when you turn. The arrow pad on the phone walks you
around the room.

### 8. Use Live's faders, mute and meters (optional)

Copy `live/Chorochronos` into Live's *Remote Scripts* folder and choose **Chorochronos** as a Control Surface.
Faders, mute and solo of Source tracks then act on the spatial mix, and the track meters show each source.
See [Live mixer link](#live-mixer-link-fader-mute-solo-meters).

### 9. Render for the concert

![Output](docs/tut_output.png)

Press **Rec 16ch** and play the piece. The Room records every speaker feed, either as one file per speaker
(**Split files**) or as one 16-channel WAV. **Renders** opens the folder (`~/Music/Chorochronos Renders`).
Those files are what you play back in the venue.

## How it works

Plugins that talk to each other inside the host process (plus the effects below):

- **Chorochronos Source** – put it last on every track you want to place in space. It takes the track's audio
  (mono sum) and hands it to the Room. Parameters: X, Y, Height (metres), Spread, Rolloff, Gain — all
  automatable — or a live-coded JavaScript motion script, or OSC.
- **Chorochronos Room** – put one on the Master. It pans every Source onto the loudspeakers with **DBAP** (distance-based
  amplitude panning), then either
  - renders every loudspeaker as a point source in the room to **binaural headphones** (HRTF), relative to a
    listener you can move and turn, or
  - outputs the raw feeds of one speaker pair (for exporting stems), and/or
  - records all speaker feeds to one multichannel WAV in a single pass.

```
 track ─ [Source] ─┐                       ┌─► headphones (HRTF, listener position / head direction)
 track ─ [Source] ─┼─► Room (on Master) ───┼─► speaker-pair outputs (export)
 track ─ [Source] ─┘    DBAP → N speakers  └─► N-channel WAV recording
 normal tracks ───────────────────(dry)────► headphones
```

Distance shapes the sound in three ways (Room → DISTANCE): level (*Law*, *Near*, *Curve*), **Air** (distant
sources lose treble) and **Doppler** (propagation delay, so a moving source bends in pitch; off by default so
rhythm stays tight). They are part of the speaker feeds, so the recording and the concert carry them too.

*ARS Spatial*, the earlier single plugin with a Role menu, is still built so older Live sets open and play; it
shares the bus with the new plugins. Use Source / Room for new work.

## Monitor modes (headphones)

- **Speakers** – hear the loudspeaker array as it would sound in the venue: sources are panned onto the
  speakers (DBAP) and every speaker is rendered binaurally from your seat.
- **Direct** – hear the sources themselves: each source is rendered binaurally from its own position
  (ear height), with no speakers in between. Same distance, reflections, head tracking and front/back cues.

Recording and the speaker-pair outputs always carry the speaker feeds.

## Spatial effects: Scatter, Ring, Drift, Ricochet, Swarm, Spectral

Six more plugins feed the Room the same way as Chorochronos Source, but as many moving voices (each voice is a
point the Room renders onto the speakers, into the recording and into the headphone monitor).

![Scatter](docs/scatter.png)

**Chorochronos Scatter** is a granular delay / reverb. Grains of the input are emitted as particles that fly
outward from an origin, like radioactive decay: a grain heard later has been flying longer, so the echoes spread
further and further into the hall.

- **Density** (grains per second), **Size**, **Pitch** jitter, **Voices** (how many particles can sound at once).
- **Scatter** time (how far back grains are taken from) and **Feedback** (grains are fed back, so the cloud
  regenerates into a long tail).
- **Start R** (where particles are born around the origin), **Speed** (m/s), **Vertical** (0 = flat, 1 = a sphere).
- Drag on the map to move the origin. Works well on a return track as a send effect.

![Ring](docs/ring.png)

**Chorochronos Ring** puts the sound on a ring of decorrelated voices around the audience. At **Radius** 0 it is
one point in the middle; open it up and the sound moves out to the periphery. **Spin** turns the ring,
**Diffusion** decorrelates the voices (0 = the same signal everywhere), **Height** lifts it.

![Drift](docs/drift.png)

**Chorochronos Drift** is a delay whose repeats travel outward: repeat *k* is heard *Outward speed × k ×
Time* metres from the origin, turned by *k × Spiral*. **Stretch** 1 is a clean spatial delay; above 1 every
repeat is granularly time-stretched by Stretch^k (a 30 ms hit grows to ~0.3 s by the 6th repeat), so the
echoes smear as they move out. **Tape** lets the pitch fall with the stretch. **Darken** and **Widen** make far
repeats duller and broader. **Sync** locks Time to Live's tempo.

![Ricochet](docs/ricochet.png)

**Chorochronos Ricochet**: every attack (onset, **Sensitivity**) launches a ball from the origin. It rolls across
the hall at **Ball speed**, off the walls, while bouncing on the floor: each bounce comes **Restitution** times
sooner than the last and replays the attack (**Hit length**) from where the ball is, quieter each time.

![Swarm](docs/swarm.png)

**Chorochronos Swarm**: a flock (boids) of slightly delayed copies of the sound flying around a leader you drag
on the map: **Cohesion**, **Separation**, **Alignment**, **Wander**, **Leader pull**, **Max speed**, **Delay spread**.

![Spectral](docs/spectral.png)

**Chorochronos Spectral** splits the sound into 3–16 frequency bands (log-spaced between **Low** and **High
edge**) and places each band elsewhere: on a **Ring** (low → high clockwise) or a **Line**, with **Rotate**,
**Angle** and **Lift highs** (higher bands higher up). The bands add back up to the original exactly; latency
1023 samples (reported to the host).

All of these have **Keep Level**: 1 cancels the Room's distance law for their voices, so moving out changes the image
but not the loudness (Ring's default); 0 lets voices fade with distance like any source (Scatter's default).
The Live mixer link works for them too (also on return tracks); their own track output is always silent.

## Ambisonics (AmbiX)

Next to the speaker feeds (DBAP, unchanged), the Room can render the piece as higher-order Ambisonics, so it
can be decoded later for any loudspeaker array or for headphones with standard tools (IEM Plug-in Suite,
SPARTA, Reaper, Spat Revolution, YouTube 360 at 1st order).

- **Output → Ambisonics**: Off, or order 1–7 (4–64 channels). The format is **AmbiX**: ACN channel order, SN3D
  normalisation, real spherical harmonics without the Condon-Shortley phase.
- Each source is encoded from its direction seen from the centre of the audience at ear height. Its distance
  cues (Law / Near / Curve, Air, Doppler) are applied before encoding; Spread blurs the higher orders.
- **Rec** then also writes `ambix_o<N>_<time>.wav`, one interleaved (N+1)²-channel file, next to the speaker files.
- **Monitor → Ambisonics** decodes the AmbiX version binaurally (up to 5th order, max-rE, through the same HRTF
  and head tracking) so you can compare it with the speaker rendering. It is heard from the centre of the
  audience; your head direction still applies.

Ambisonics is centred on one listening point; DBAP has no sweet spot, which is why the concert feeds stay DBAP.

## Live mixer link (fader, mute, solo, meters)

Sources normally swallow their track's audio, so Live's faders and meters do nothing. The `live/Chorochronos` control-surface script links them:

1. Copy `live/Chorochronos` to `~/Music/Ableton/User Library/Remote Scripts/` (Windows: `Documents\Ableton\User Library\Remote Scripts\`) and restart Live.
2. Settings > Link, Tempo & MIDI > Control Surface: **Chorochronos** (no MIDI ports needed).

The script finds every track with Chorochronos Source, sets its output to **Sends Only** and sends its fader, mute and solo (group tracks included) to the Room over OSC (`/choro/mix <track name> <dB> <audible>`, UDP 9000). The Room applies them to that source, and each track's meter shows the source's level. The Room status shows LIVE MIXER LINK ON. If the script stops, the link times out after 3 s and Sources go back to swallowing their audio.

## Headphone rendering

For every loudspeaker (and its 6 first-order wall/floor/ceiling reflections, image-source model):

- propagation delay and 1/r level from the speaker to the listener (precedence effects off-centre),
- HRTF: measured HRIRs converted to **minimum phase + per-ear ITD** (low-passed cross-correlation),
  **triangulated (VBAP-weighted) interpolation** between the 3 surrounding measurements on a 1° grid,
  optional **diffuse-field equalisation**,
- full **head rotation** (yaw / pitch / roll) for head tracking,
- per-model speaker high-pass, a diffuse late tail, a front/back contrast control, a "focus" beam,
- a distance law (dB per doubling, near distance, curve) applied to the speaker feeds themselves.

Default HRTF: **SADIE II, Neumann KU100** (University of York, Apache-2.0). Load any SOFA
(`SimpleFreeFieldHRIR`) file — e.g. a personal HRTF — via *Load SOFA / HRTF…* (read with libmysofa).
Headphone correction: load an [AutoEQ](https://github.com/jaakkopasanen/AutoEq) `ParametricEQ.txt` profile.

## Live-coded motion

Each Source has a code editor (⌘↵ to run). Define `pos(t, beat, bpm)` and return where the source is:

```js
function pos(t, beat, bpm) {
  return orbit(beat, 4.5, 8);                               // one clockwise turn every 2 bars
  // return glide(beat, [1, 10, 6, 16, 8, 12, 11, 7], 1);   // slide speaker to speaker
  // return hop(beat, [3, 4, 13, 14], 0.5);                 // jump between speakers on 8ths
  // return { x: 6 * noise(t * 0.3), y: 5 * noise(t * 0.3 + 17), spread: 0.6, gain: -3 };
}
```

`beat` follows the host transport (deterministic for bouncing). Return `{x, y}` (metres, +y = front) and
optionally `spread`, `gain` (dB), `rolloff`. Helpers: `TAU, mix, clamp, fract, smoothstep, noise, polar,
orbit, speaker(n), hop, glide`. Scripts run in QuickJS (JUCE) with a 5 ms limit per call.

## Phone head tracker

The Room serves a small web page over HTTPS on your local network (a QR code appears on the Room's map).
Open it on a phone: it uses the phone's orientation sensors as a head tracker (on the head or handheld),
shows the venue rotating around your head, and has a pad to walk around the room. Phone browsers only allow
motion sensors on secure pages, so the plugin generates a self-signed certificate on first use (accept the
warning once). OSC `/ypr` (degrees) on UDP 9000 is also accepted, e.g. from other head trackers.
On macOS the server uses Network.framework; on Windows/Linux it uses Mbed TLS (fetched at configure time),
which also generates the certificate.

## OSC control of sources

The Room listens on UDP port 9000 (same machine or network). Address a Source by its slot number (shown in the
Source window) or its track name, with spaces written as `_`:

```
/choro/source/3/xyz            x y z        metres
/choro/source/Bongo_1/polar    az dist [z]  azimuth in degrees, 0 = front, clockwise
/choro/source/3/x  .../y  .../z  .../xy  .../spread  .../gain  .../rolloff
/choro/source/3/script  1|0                 turn the motion script on / off
```

OSC moves the Source's own parameters, so Live shows the movement and can record it as automation. A running
motion script overrides them.

## Updates

The plugin checks GitHub releases at most once a day (turn off with *Auto-check updates*; click the version
number in the header to check now). **Update** downloads this platform's build, verifies its SHA-256, and
installs it next to the running plugin (macOS: bundle swap; Windows: in-use files renamed, one admin prompt
for Program Files). The new version loads the next time the DAW starts. Builds are ad-hoc signed, not
notarised; updates installed by the plugin itself carry no quarantine flag.

## Build (macOS / Windows)

```sh
git clone --recursive https://github.com/ptigas/chorochronos.git
cd chorochronos
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./install.sh          # quit your DAW first: replacing a loaded plugin binary breaks it
```

Requires CMake and Xcode command line tools (macOS) or Visual Studio (Windows). Windows builds also
fetch zlib and Mbed TLS during configuration.
`build/ARSRenderTest_artefacts/Release/ARSRenderTest` is an offline render harness used for testing.

## Layout editor

![Layout editor](docs/editor.png)

Design your own loudspeaker layout in 3D. In the Room, click **Layout → Open layout editor**. It opens in your
browser (served by the Room on `127.0.0.1` only, works offline) with the Room's current layout.

- Drag to orbit, right-drag to pan, scroll to zoom; **3D / Top / Front / Side** views (keys 1–4).
- Click a speaker and drag its arrows to move it (**W**), or its rings to turn and tilt it (**E**). You can
  also type positions and angles in the table.
- Speakers aim at the listener's head unless you set **Manual** aim (yaw 0° = facing the stage, 90° = right;
  pitch + = up).
- **Ring of N** (e.g. 8 overhead speakers), **Mirror L/R**, **Renumber** (clockwise from the front, lower ring
  first), **Snap**, undo with Cmd/Ctrl+Z, **D** duplicates.
- **Send to Room** loads the layout into the running Room and saves it to `~/Music/Chorochronos Layouts`, so
  your Live set reopens with it. **Export / Import JSON** work without the plugin too: open `editor/index.html`
  from a local web server (e.g. `python3 -m http.server` in the repo, then `/editor/`).

Speakers radiate mostly forward. In the headphone monitor a seat off a speaker's axis hears it duller and a
little quieter, and a speaker facing away is heard mostly through the walls (Room parameter *Speaker
Directivity*, 0 = all speakers omnidirectional).

## Layout file

```json
{
  "name": "My venue", "scale": 1.0, "ear_height": 1.2,
  "room": { "x_min": -7.5, "x_max": 7.5, "y_min": -6, "y_max": 6, "ceiling": 5.0, "rt60": 1.1 },
  "speakers": [ { "ch": 1, "x": -0.75, "y": 4.7, "z": 1.8, "model": "Genelec 8020" },
                { "ch": 17, "x": 0, "y": 3, "z": 4.5, "yaw": 180, "pitch": -40 }, ... ],
  "seats": { "centre": { "x": 0, "y": 0, "yaw": 0 }, ... },
  "models": { "Genelec 8020": { "hp_hz": 62 } }
}
```

Metres; origin = audience centre; +x right, +y towards the front. `yaw` / `pitch` (degrees) are optional: without
them a speaker points at the audience centre at ear height. `tools/make_hrtf.py` converts SOFA files to the
embedded `.arshrtf` format.

## Notes

- Without the Live mixer link, mute / solo / faders of Source tracks don't affect the Room (audio is taken inside
  the plugin); use the Source's Gain, stop the clip, or bypass the plugin.
- One Room per project (a Room on the Master wins). VST3 and AU instances can be mixed.
- The Source → Room hand-off adds ~12 ms of latency.

## Licence

AGPL-3.0 (see `LICENSE`), as required by JUCE's open-source licence. Third-party components and data: see `NOTICE`.
