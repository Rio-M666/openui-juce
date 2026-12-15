# Burn The Chat — 60-Second Demo Video Script & Submission Kit

> **Submission Checklist (Verify live rules on https://www.burnthechat.com/ before submitting)**
> - Deadline: **December 20, 2026, 23:59 PT** (December 21, 16:59 JST)
> - Track: **Renderer**
> - Repo URL: `https://github.com/Rio-M666/openui-juce` (note: changing repo/package link after submission may require re-post/re-review — finalize before submitting!)
> - Required assets: Project name, 1-line description, Renderer track, repo URL, install instructions + working examples, ~60s YouTube or Loom video, public X (`@openuidev`) or LinkedIn (`OpenUI`) post with build link.

---

## 1. Submission Form Copy (English)

- **Project Name**: `OpenUI for JUCE`
- **One-line Description**: `AI-generated native JUCE interfaces in C++17 that evolve mid-interaction — zero WebView, live LLM streaming patches, and uninterrupted real-time audio.`
- **Track**: `Renderer`
- **Repository URL**: `https://github.com/Rio-M666/openui-juce`

---

## 2. 60-Second Demo Video Script (Focused 5-Beat Arc, English Subtitles)

*Keep the pacing visual and uncut where it counts—prove mid-drag continuity first, then general-purpose library reuse, then hard engineering numbers.*

### `0:00 – 0:05` | Hook: Live Audio + Moving Waveform Immediately
- **Visual**: Open `./build/openui_morph` directly (no intro slide). Audio is already playing softly, `WaveformScope` and `LevelMeter` are alive, cursor starts dragging the **Gain** rotary knob.
- **Title overlay (top/subtle)**: `OpenUI for JUCE — Native C++ Renderer`
- **Subtitle**: *"What if AI could rebuild your interface while you're using it?"*

### `0:05 – 0:25` | Main Proof (Uncut): Mid-Drag Streaming & Live LLM Patch
- **Visual**:
  1. (`0:05–0:14`) Keep dragging **Gain** upward without releasing. **Tone**, then **Sub / Delay / Analog Warmth / Presets** stream into the rack beside it (`Gain same_ptr=YES`, `xruns=0`). Turn **Tone** and click **Warm Pad** so the sound and waveform visibly transform.
  2. (`0:14–0:25`) Type `"Make this sound warmer and add ambience controls"` and click **Generate (LLM)** — live SSE tokens patch the running UI in place (`pushPatchChunk`) while audio keeps playing and new AI-generated controls immediately modulate the synth.
- **Subtitle**:
  - `0:06`: *"New native controls stream in mid-drag — same JUCE Slider pointer, zero audio xruns."*
  - `0:15`: *"Live LLM streaming patches evolve the interface in place without dropping interaction or sound."*

### `0:25 – 0:40` | General-Purpose Proof: Same Library, Zero Audio Code
- **Visual**: Cut cleanly to `./build/openui_kitchen_sink`. Stream a form (`1-char` or `Predefined`), type an invalid email → instant inline validation error → fix it → click **Send ticket** showing structured `onHostEvent`, then click **Apply Patch** preserving the typed note.
- **Subtitle**:
  - `0:25`: *"Same C++17 renderer library, zero audio code — zero WebView, zero HTML."*
  - `0:33`: *"Two-way $state bindings, live validation rules, and incremental patches that keep user input."*

### `0:40 – 0:50` | Credibility by the Numbers
- **Visual**: Clean dark typographic metrics card (`#0f141a` / `#38d9a9`):
  - **`57 / 59`** OpenUI 1.0 conformance fixtures (`0 fail`, `12/12` interactions)
  - **`18`** built-in native JUCE widgets + custom `ComponentRegistry`
  - **`9.35 ms`** P50 pipeline update at **1,000 live widgets** (`0.38 ms` @ 20 widgets, 100 iters, excl. GPU raster)
  - **`0`** CoreAudio XRuns mid-drag*
  - Footnote: `*Apple Silicon M1 Air Release build; CoreAudio built-in speaker continuity probe.`
- **Subtitle**:
  - `0:40`: *"57 of 59 OpenUI 1.0 fixtures passing, 18 native widgets, 9.35 ms P50 update at 1,000 nodes."*

### `0:50 – 1:00` | Drop-In CMake SDK & Closing
- **Visual**: 6-line CMake + C++ snippet (`add_subdirectory` + `openui::RendererComponent` + `registry().registerComponent`) fading cleanly into the closing brand card:
  - **`OpenUI for JUCE`**
  - *`The interface changes. The music never stops.`*
  - `Native C++17 · Open Source · Zero WebView`
  - `github.com/Rio-M666/openui-juce`
- **Subtitle**:
  - `0:50`: *"Drop openui-juce into any JUCE CMake project and register your own native C++ widgets."*

---

## 3. Public Post Drafts (Post ONLY after saving build on burnthechat.com)

### X (Twitter) Draft
> Built **OpenUI for JUCE** for Burn The Chat (Renderer track) — AI-generated native JUCE interfaces in C++17 that evolve while you're using them. Zero WebView.
>
> - Mid-drag native UI morphing & Live LLM streaming patches (`same_ptr=YES`, `0` CoreAudio xruns)
> - 18 native JUCE widgets + extensible `ComponentRegistry`
> - 57/59 OpenUI 1.0 fixtures passing (0 fail) · 9.35 ms P50 at 1,000 widgets
>
> *"The interface changes. The music never stops."*
>
> Repo: https://github.com/Rio-M666/openui-juce
> Build: <PASTE_BURNTHECHAT_BUILD_URL>
>
> @openuidev #BurnTheChat #OpenUI #JUCE #Cpp

### LinkedIn Draft
> Excited to share my Burn The Chat (Renderer track) submission: **OpenUI for JUCE** — AI-generated native interfaces in C++17 that evolve while you're using them, with zero WebView.
>
> `openui-juce` brings OpenUI Lang into real-time native C++ applications through a panic-safe Rust C ABI bridge, a headless stable-ID reconciler, 18 native JUCE widgets, an extensible `ComponentRegistry`, and a native SSE client supporting state-preserving live LLM streaming patches (`pushPatchChunk`).
>
> Highlights:
> - **Mid-drag continuity**: Streaming new controls — offline or from a live LLM — preserves existing `juce::Component` instances, active drags, user edits, and uninterrupted CoreAudio synthesis (`0` xruns)
> - **General-purpose library**: The same `openui::juce` CMake target powers both a Streaming Playground (`kitchen-sink` with forms, live validation, queries, and §7 patches) and a lock-free audio synthesizer (`morph`), plus a verified standalone third-party CMake consumer
> - **Verified rigorously**: 57/59 official OpenUI 1.0 fixtures passing (0 fail, 2 skipped for upstream custom function hook), 100-iteration Release benchmarks (9.35 ms P50 state update at 1,000 widgets; 1.45 ms P50 structural churn at 110 widgets), and macOS + Ubuntu CI
>
> *"The interface changes. The music never stops."*
>
> Repository: https://github.com/Rio-M666/openui-juce
> Build entry: <PASTE_BURNTHECHAT_BUILD_URL>
>
> Tagging OpenUI — feedback welcome!
