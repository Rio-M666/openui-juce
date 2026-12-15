# Burn The Chat — 60-Second Demo Video Script & Submission Kit

> **Submission Checklist (Verify live rules on https://www.burnthechat.com/ before submitting)**
> - Deadline: **December 20, 2026, 23:59 PT** (December 21, 16:59 JST)
> - Track: **Renderer**
> - Repo URL: `https://github.com/Rio-M666/openui-juce` (note: changing repo/package link after submission may require re-post/re-review — finalize before submitting!)
> - Required assets: Project name, 1-line description, Renderer track, repo URL, install instructions + working examples, ~60s YouTube or Loom video, public X (`@openuidev`) or LinkedIn (`OpenUI`) post with build link.

---

## 1. Submission Form Copy (English)

- **Project Name**: `OpenUI for JUCE`
- **One-line Description**: `Native C++17 streaming OpenUI Lang renderer for JUCE — zero WebView, live LLM SSE streaming, stable-ID reconciliation, and audio-safe UI morphing.`
- **Track**: `Renderer`
- **Repository URL**: `https://github.com/Rio-M666/openui-juce`

---

## 2. 60-Second Demo Video Script (High-Impact Narrative, English Subtitles)

*Keep the pacing crisp and visual—let live audio, waveforms, and native controls do the talking instead of crowding every feature into 60 seconds.*

### `0:00 – 0:05` | Hook: Live Audio + Moving Waveform First
- **Visual**: Open `./build/openui_morph` immediately (no static slide first!). Audio is already playing softly, WaveformScope and LevelMeter are moving, hand starts dragging the **Gain** knob.
- **Title overlay (top/subtle)**: `OpenUI for JUCE — Native C++ Renderer`
- **Subtitle**: *"What if AI could rebuild your interface while you're using it?"*

### `0:05 – 0:25` | Main Proof: Mid-Drag UI Morphing (Offline + Live LLM)
- **Visual**:
  1. (`0:05–0:15`) Keep dragging **Gain** upward without releasing. At ~600ms **Tone** streams in right beside it (`Gain same_ptr=YES`, `xruns=0`). Keep dragging Gain, then turn Tone, then let **Sub / Delay / Analog Warmth / Presets** arrive and click **Warm Pad** — waveform and sound visibly morph smoothly.
  2. (`0:15–0:25`, if API key or local Ollama is available) Click **Generate (LLM)** with `"Make this sound warmer and give me controls to adjust the ambience"` — real SSE tokens stream into the left pane and native JUCE controls build live on the right while audio never stops.
- **Subtitle**:
  - `0:06`: *"New controls stream in mid-drag — same JUCE Slider pointer, zero audio xruns."*
  - `0:16`: *"Powered by real OpenUI Lang SSE streaming over JUCE's native network stack."*

### `0:25 – 0:40` | General-Purpose Proof: Same Library, Zero Audio Code
- **Visual**: Cut cleanly to `./build/openui_kitchen_sink`. Switch mode to **`1-char`**, hit **Play** (or show completion + type an invalid email → red validation error → fix it → click **Send ticket** showing structured `onHostEvent`, then **Apply Patch** keeping the typed note intact).
- **Subtitle**:
  - `0:25`: *"Same C++17 library, completely general-purpose — zero WebView, zero HTML."*
  - `0:33`: *"Two-way $state bindings, live spec validation, and incremental patches that preserve user edits."*

### `0:40 – 0:52` | Credibility by the Numbers
- **Visual**: Clean dark typographic metrics card (matching the app's `#0f141a` / `#38d9a9` aesthetic) + 6-line CMake/C++ snippet (`openui::RendererComponent` + `registry().registerComponent`):
  - **`57 / 59`** OpenUI 1.0 conformance fixtures (`0 fail`, `12/12` interactions)
  - **`9.4 ms`** P50 update at **1,000 live native widgets** (`0.39 ms` @ 20 widgets, `0.24 ms` layout)
  - **`0`** CoreAudio XRuns mid-drag* · **`18`** built-in native widgets + custom registry
  - Footnote: `*Measured on Apple Silicon M1 Air (Release build; CoreAudio built-in speaker probe).`
- **Subtitle**:
  - `0:40`: *"57 of 59 OpenUI 1.0 fixtures passing, sub-10ms updates even at 1,000 native widgets."*
  - `0:47`: *"Drop it into any JUCE CMake app and register your own C++ components."*

### `0:52 – 1:00` | Closing Brand Card
- **Visual**:
  - **`OpenUI for JUCE`**
  - *`The interface changes. The music never stops.`*
  - `Native C++17 · Open Source · Zero WebView`
  - `github.com/Rio-M666/openui-juce`

---

## 3. Public Post Drafts (Post ONLY after saving build on burnthechat.com)

### X (Twitter) Draft
> Built **OpenUI for JUCE** for Burn The Chat (Renderer track) — a native C++17 streaming OpenUI Lang renderer for JUCE with zero WebView.
>
> - Mid-drag native UI morphing + Live LLM SSE streaming (`0` audio xruns)
> - 18 built-in widgets + extensible `ComponentRegistry`
> - 57/59 OpenUI 1.0 fixtures passing (0 fail) · 9.4 ms P50 at 1,000 widgets
>
> *"The interface changes. The music never stops."*
>
> Repo: https://github.com/Rio-M666/openui-juce
> Build: <PASTE_BURNTHECHAT_BUILD_URL>
>
> @openuidev #BurnTheChat #OpenUI #JUCE #Cpp

### LinkedIn Draft
> Excited to share my Burn The Chat (Renderer track) submission: **OpenUI for JUCE** — a native C++17 streaming OpenUI Lang renderer for JUCE with zero WebView.
>
> Generative UI shouldn't stop at the browser. `openui-juce` brings OpenUI Lang into real-time native C++ applications through a panic-safe Rust C ABI bridge, a headless stable-ID reconciler, 18 native JUCE widgets, an extensible `ComponentRegistry`, and a zero-extra-dependency OpenAI-compatible SSE streaming client.
>
> Highlights:
> - **Real-time continuity**: Dragging a live audio knob while new controls stream in preserves the exact `juce::Slider` instance with zero CoreAudio xruns
> - **General-purpose**: The same `openui::juce` library powers both a Streaming Playground (`kitchen-sink` with forms, live validation, queries, and §7 patches) and a lock-free audio synthesizer (`morph`)
> - **Verified at scale**: 57/59 official OpenUI 1.0 conformance fixtures passing (0 fail, 2 skipped for upstream custom function hook), 9.36 ms P50 updates at 1,000 live native widgets, and macOS + Ubuntu CI including third-party CMake consumer verification
>
> *"The interface changes. The music never stops."*
>
> Repository: https://github.com/Rio-M666/openui-juce
> Build entry: <PASTE_BURNTHECHAT_BUILD_URL>
>
> Tagging OpenUI — feedback welcome!
