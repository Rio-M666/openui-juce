# Burn The Chat — Demo Video Script & Submission Kit

> **Submission Checklist (Verify live rules on https://www.burnthechat.com/ before submitting)**
> - Deadline: **December 20, 2026, 23:59 PT** (December 21, 16:59 JST)
> - Track: **Renderer**
> - Repo URL: `https://github.com/Rio-M666/openui-juce` (note: changing repo/package link after submission may require re-post/re-review — finalize before submitting!)
> - Required assets: Project name, 1-line description, Renderer track, repo URL, install instructions + working examples, ~60s YouTube or Loom video, public X (`@openuidev`) or LinkedIn (`OpenUI`) post with build link.

---

## 1. Submission Form Copy (English)

- **Project Name**: `OpenUI for JUCE`
- **One-line Description**: `Native C++17 streaming OpenUI Lang renderer for JUCE — zero WebView, stable-ID reconciliation, and audio-safe live UI morphing.`
- **Track**: `Renderer`
- **Repository URL**: `https://github.com/Rio-M666/openui-juce`

---

## 2. 60-Second Demo Video Script (English Subtitles, No Facecam Needed)

**Opening Title Card (0:00 – 0:04)**
- On-screen title (large, clean): **`OpenUI for JUCE — Native C++ Renderer`**
- Subtitle: `Zero WebView. Native JUCE components. Audio-safe streaming.`

**Scene 1: The Hook — Real-Time Audio UI Morphing (0:04 – 0:18)**
- App: `./build/openui_morph` (lower system volume slightly so audio is clean and pleasant in screen recording; WaveformScope & LevelMeter clearly visible even when muted!)
- Action: Start dragging the **Gain** rotary knob upward slowly. At ~600ms **Tone** streams in next to it; keep dragging Gain without letting go. At ~1400ms **Sub**, **Delay**, **Analog Warmth**, and preset buttons stream in. Move Tone & Delay, click **Warm Pad** preset.
- Subtitle:
  - `0:04`: *"Drag a live audio knob while OpenUI Lang streams new controls into the rack."*
  - `0:10`: *"Tone, Sub, and Delay arrive mid-drag — same JUCE Slider pointer, zero audio xruns."*
  - `0:15`: *"The interface changes. The music never stops."*

**Scene 2: OpenUI Lang ↔ Native JUCE Side-by-Side (0:18 – 0:30)**
- App: `./build/openui_kitchen_sink` (Preset 1: `Support Form & Validation`, Mode: `1-char` or `Predefined`)
- Action: Press **Play** to watch OpenUI Lang stream on the left while native JUCE `Card`, `Metric`, `TextInput`, `Select`, `Toggle`, `Slider`, `Table`, and `Button` appear on the right.
- Subtitle:
  - `0:18`: *"Same C++ library, completely general-purpose. Watch OpenUI Lang stream character-by-character."*
  - `0:25`: *"No WebView, no HTML — 18 built-in native JUCE widgets, reconciled by stable ID."*

**Scene 3: Interactivity, Validation, Query & Incremental Patch (0:30 – 0:46)**
- Action:
  1. Type an invalid email in `TextInput` → red validation error appears live via OpenUI `rules`; fix it → error clears and reactive `Text` updates live.
  2. Click a `@ToAssistant` / `@CopyToClipboard` button → Host Event Log prints structured `kind`, `message`, and `formState`.
  3. Switch to Preset 3 (`Incremental Patch & Reconcile`), click **Apply Patch** → metrics show `reused=5, created=1, replaced=1, removed=1, reordered=1` while user edits stay intact.
- Subtitle:
  - `0:30`: *"Two-way $state bindings, live spec validation rules, and host action events work out of the box."*
  - `0:38`: *"Incremental patches add, reorder, replace, and remove nodes without destroying active inputs."*

**Scene 4: Benchmarks, Conformance & 10-Line Integration (0:46 – 0:56)**
- On-screen clean slide / terminal overlay:
  - Conformance: `57/59 OpenUI 1.0 fixtures PASS (0 fail, 2 skipped for upstream @Upper hook), 12/12 interactions, 41/41 C++ core+GUI tests`
  - Latency: `< 5 ms` parse + decode + reconcile + layout (real audio run: `0.72 ms` insert, `xruns = 0`)
  - Minimal CMake + C++ snippet (`#include <openui_juce/openui_juce.h>`, `RendererComponent`, `registry().registerComponent(...)`)
- Subtitle:
  - `0:46`: *"Checked against official OpenUI 1.0 conformance fixtures — sub-millisecond reconciliation."*
  - `0:52`: *"Drop it into any JUCE CMake app and register your own native C++ components."*

**Closing Card (0:56 – 1:00)**
- On-screen:
  - **`openui-juce`**
  - `The interface changes. The music never stops.`
  - `github.com/Rio-M666/openui-juce`

---

## 3. Public Post Drafts (Post ONLY after saving build on burnthechat.com)

### X (Twitter) Draft
> Built **OpenUI for JUCE** — a native C++17 streaming OpenUI Lang renderer for JUCE with zero WebView.
>
> - Stable-ID reconciler preserves live knob drags, text focus & user edits mid-stream
> - 18 native widgets + extensible `ComponentRegistry`
> - 57/59 OpenUI 1.0 conformance fixtures passing (0 fail)
> - Real-time audio demo: *The interface changes. The music never stops.*
>
> Repo: https://github.com/Rio-M666/openui-juce
> Build: <PASTE_BURNTHECHAT_BUILD_URL>
>
> @openuidev #BurnTheChat #OpenUI #JUCE #Cpp

### LinkedIn Draft
> Excited to share my Burn The Chat (Renderer track) entry: **OpenUI for JUCE** — a native C++17 streaming OpenUI Lang renderer for JUCE with zero WebView.
>
> Modern desktop and audio applications in C++/JUCE shouldn't have to embed a heavy browser just to render streaming generative UIs. `openui-juce` bridges the Rust `openui-lang` streaming parser/runtime to a UI-agnostic C++17 stable-ID reconciler and 18 native JUCE widgets—plus an extensible `ComponentRegistry` so developers can plug in their own rotary knobs, scopes, or domain-specific controls.
>
> Highlights:
> - Preserves live component identity, user input focus, and rotary drags across streamed chunks and incremental patches
> - Verified against official OpenUI 1.0 conformance fixtures (57/59 pass, 0 fail, 2 skipped for upstream custom function hook; 12/12 interaction cases; 41/41 C++ core & GUI tests)
> - Includes two independent offline demos on the same library: a general-purpose Streaming Playground (`kitchen-sink`) and a lock-free real-time audio synthesizer (`morph`) where controls stream in mid-drag with zero audio xruns.
>
> Repository: https://github.com/Rio-M666/openui-juce
> Build entry: <PASTE_BURNTHECHAT_BUILD_URL>
>
> Tagging OpenUI — feedback welcome!
