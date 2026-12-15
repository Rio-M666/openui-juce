# OpenUI for JUCE — Native C++ Renderer

> **Native C++17 streaming OpenUI Lang renderer for JUCE — zero WebView, stable-ID reconciliation, and audio-safe live UI morphing.**
>
> *"The interface changes. The music never stops."*

`openui-juce` is a reusable C++17 library (`openui::juce`) that parses and renders [OpenUI Lang](https://github.com/thesysdev/openui) progressively into **native `juce::Component` trees**—with no embedded browser, no HTML/CSS runtime, and no audio-thread stalls. Host developers can drop `openui::RendererComponent` into any JUCE application and register their own custom native C++ controls via `openui::ComponentRegistry`.

---

## Highlights

- **Zero WebView, Pure Native JUCE**: Renders directly to native `juce::Component` widgets (`TextEditor`, `Slider`, `ToggleButton`, `ComboBox`, `TextButton`, custom rotary knobs, scopes, meters).
- **Streaming-First Stable-ID Reconciliation**: Matches live nodes by `(stable_id, component_type)`—preserving active rotary drags, text editor keyboard focus, user edits, and scroll state across streamed chunks and incremental patches (`spec §4` & `§7`).
- **Extensible Component Registry**: Ships with **18 built-in native components** plus an unknown-component diagnostic fallback (`spec §10`), and lets any host register custom JUCE components in a few lines.
- **Audio-Thread Safe by Construction**: All OpenUI parsing, JSON decoding, reconciliation, and layout run strictly on the JUCE message thread. Audio callbacks communicate solely via lock-free atomics and fixed-size SPSC ring buffers—never reinitializing `AudioDeviceManager` when new controls stream in.
- **Verified Against Official OpenUI 1.0 Conformance Fixtures**: Automated multi-layer test suite across the Rust C ABI bridge, headless C++17 core, and JUCE GUI renderer.
- **100% Offline Demos Included**: Two independent apps built on the exact same `openui::juce` library (`kitchen-sink` general-purpose playground and `morph` real-time audio synthesizer), plus a 90-line `minimal` host example—no API keys required.

---

## Architecture

```text
OpenUI Lang chunks / edit patches
        │
        ▼
┌────────────────────────────────────────────────────────┐
│ Rust C ABI Bridge (rust/openui_juce_bridge)            │
│  openui-lang 0.1.1 · Stream · Runtime · Merge · Rules  │
│  catch_unwind FFI guard · structured Snapshot JSON v1  │
└───────────────────────────┬────────────────────────────┘
                            │ bridge_c.h (UTF-8, RAII)
                            ▼
┌────────────────────────────────────────────────────────┐
│ Headless C++17 Core (openui::juce_core)                │
│  Session · Snapshot/UiNode · Stable-ID Reconciler      │
│  StreamController (Predefined / 1-char / Random)       │
└───────────────────────────┬────────────────────────────┘
                            │ create / update / reorder / deferred-remove
                            ▼
┌────────────────────────────────────────────────────────┐
│ Native JUCE Layer (openui::juce)                       │
│  RendererComponent · ComponentRegistry · Theme         │
│  18 Built-in Widgets + Host Custom Components          │
└───────────────────────────┬────────────────────────────┘
                            │ lock-free atomics / SPSC ring (optional host DSP)
                            ▼
                 Real-Time Audio Callback (0 locks, 0 allocs)
```

---

## Quick Start (Build & Run)

### Prerequisites
- C++17 compiler (Xcode Command Line Tools on macOS, or GCC/Clang on Linux)
- CMake `>= 3.22` and Ninja
- Rust stable (`cargo`)
- Internet access on first configure to fetch JUCE `8.0.6` via CMake `FetchContent` and Rust crates

### Clone, Build, and Test

```bash
git clone https://github.com/Rio-M666/openui-juce.git
cd openui-juce

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
```

Run the full automated verification suite:

```bash
# 1. Rust C ABI safety tests (13) + official OpenUI 1.0 conformance suite (59 fixtures)
cargo test --manifest-path rust/openui_juce_bridge/Cargo.toml --locked -j 2 -- --nocapture

# 2. C++17 core tests (30) + JUCE GUI integration tests (11)
ctest --test-dir build --output-on-failure -V

# 3. Headless end-to-end self-tests for all three example apps
./build/openui_minimal --self-test
./build/openui_kitchen_sink --self-test
./build/openui_morph --self-test
```

### Launch the Interactive Demos

```bash
# General-purpose Streaming Playground (forms, validation, queries, patches, live metrics)
./build/openui_kitchen_sink

# Real-time audio synthesizer demo (lower volume first; or pass --simulate without audio hardware)
./build/openui_morph
./build/openui_morph --simulate

# Minimal 90-line host example
./build/openui_minimal
```

---

## Integrating `openui-juce` Into Your JUCE Project

`CMakeLists.txt` respects an existing `juce::juce_core` / `juce::juce_gui_basics` target if your host already adds JUCE; otherwise it fetches JUCE `8.0.6` automatically.

### CMake

```cmake
add_subdirectory(third_party/openui-juce)
target_link_libraries(my_juce_app PRIVATE openui::juce)
```

### C++ Host Usage (With Custom Component Registration)

```cpp
#include <openui_juce/openui_juce.h>

class MyComponent : public juce::Component {
    openui::RendererComponent renderer;

public:
    MyComponent() {
        // Register your own native JUCE control alongside the 18 built-ins:
        renderer.registry().registerComponent(
            "Knob",
            [](const openui::UiNode& node, uint64_t token, const openui::RenderContext& ctx) {
                return std::make_unique<MyCustomKnobAdapter>(node, token, ctx);
            });

        renderer.onHostEvent = [](const openui::HostEvent& ev) {
            DBG("Host event: " << ev.kind << " / " << ev.message);
        };

        renderer.onToolFetch = [this](const openui::ToolFetch& req) {
            // Execute host-approved tools and deliver results back on the message thread:
            renderer.deliverToolResult(req.id, myApprovedTool(req.tool, req.args));
        };

        addAndMakeVisible(renderer);

        // Stream OpenUI Lang chunks progressively:
        renderer.pushChunk("root = Card([header, greeting])\nheader = Header(\"Live UI\")\n", false);
        renderer.pushChunk("greeting = Text(\"Streamed natively in C++17!\")\n", true);
    }

    void resized() override { renderer.setBounds(getLocalBounds()); }
};
```

See [examples/minimal/main.cpp](examples/minimal/main.cpp) for a complete, runnable 90-line application.

---

## Two Independent Demos on One Library

| Demo | Purpose | What It Demonstrates |
|---|---|---|
| [`examples/kitchen-sink`](examples/kitchen-sink/main.cpp) | General-purpose Renderer & Streaming Playground | 3 offline presets: **Support Form & Validation** (live `rules`, `$binding`, `Table`, `@Set`/`@Reset`/`@ToAssistant`/`@CopyToClipboard`), **Live Query & Tool Fetching** (deferred until `isFinal`, reactive re-fetch, `@Run`), and **Incremental Patch & Reconcile** (`spec §7` add/reorder/replace/remove while keeping edits). Switch between `Predefined`, `1-char`, and `Random` chunking with Play/Pause/Step and live per-stage latency telemetry. |
| [`examples/morph`](examples/morph/main.cpp) | Real-time Audio Synthesizer (*"The interface changes. The music never stops."*) | Extends the exact same `openui::RendererComponent` with 3 custom native audio widgets (`Knob`, `WaveformScope`, `LevelMeter`) backed by a fixed, click-free DSP synth over lock-free atomics and a double-buffered SPSC scope ring. Dragging **Gain** streams **Tone**, **Sub**, **Delay**, **Analog Warmth**, and `@Set` presets mid-drag without breaking pointer identity, drag continuity, or audio output. Includes `--simulate` for headless/no-audio environments. |
| [`examples/minimal`](examples/minimal/main.cpp) | Copy-paste Minimal Host | 90-line standalone JUCE app demonstrating chunked streaming, reactive `$name` binding, and host event handling. |

---

## Spec Coverage & Conformance Report

### Reference Versions
- **OpenUI Specification & Fixtures**: [`thesysdev/openui`](https://github.com/thesysdev/openui) commit `c279b04f27a1cd5b22eb8092618f67561197b989`, `spec/fixtures/1.0/` (vendored in `tests/fixtures/openui-1.0/`)
- **Parser / Runtime Core**: [`openui-lang = 0.1.1`](https://github.com/wenod/openui-lang) (OpenUI Lang 1.1 parser, streaming parser, evaluator, runtime, edit merge, and validation rules)
- **JUCE**: `8.0.6`

### Layer-by-Layer Test Results (Measured Separately)

| Verification Layer | Suite | Passed | Skipped | Failed | Notes |
|---|---|---:|---:|---:|---|
| **1. Rust C ABI Bridge** | `bridge_tests.rs` | 13 / 13 | 0 | 0 | FFI safety (NULL, bad UTF-8/JSON, unknown IDs, panic guard), 1-char vs batch equivalence, streaming state preservation, queries/mutations/wake, patches, rules |
| **1. Rust C ABI Conformance** | `conformance_bridge.rs` (`spec/fixtures/1.0`) | **57 / 59** | **2** | **0** | 7/7 `grammar`, 7/7 `entry`, 4/4 `streaming`, 8/9 `evaluation`, 5/5 `state` (+19 rule checks), 10/10 `actions`, 5/5 `editing`, 11/12 `errors`, **12/12 `interactions`**. The 2 skipped cases (`evaluation/010-function-registered`, `errors/014-function-literal-args`) depend on a custom `@Upper` function hook not exposed by `openui-lang 0.1.1`'s `Runtime`. |
| **2. C++17 Headless Core** | `openui_juce_core_tests` | **30 / 30** | 0 | 0 | Includes 19 official OpenUI 1.0 `streaming/`, `actions/`, and `state/` fixtures end-to-end through `Session` + `Reconciler` + `StreamController`, plus duplicate-ID repair, bottom-up removal, type replacement, UTF-8 chunk boundaries. Verified with LLVM ASan + UBSan. |
| **3. JUCE Native GUI** | `openui_juce_gui_tests` | **11 / 11** | 0 | 0 | Mid-stream `Slider` pointer identity & zero spurious reparent/resize, reactive `$binding`, live `rules` validation, form actions, all 18 built-ins layout, custom component & fallback, removal/reorder/replace, reentrant tool effects, teardown during callbacks, invalid prop recovery. |
| **4. Example Apps** | `--self-test` (`minimal`, `kitchen-sink`, `morph`) | **11 / 11** | 0 | 0 | `minimal` (1), `kitchen-sink` (3 presets × 3 modes = 9), `morph` (1; verified with ASan + TSan + UBSan). |

### Component Coverage

- **18 Built-in Components** (`openui::defaultLibrarySpecJson()`):
  - Containers: `Stack`, `Row`, `Card`, `Form`
  - Display & Data: `Header`, `Text`, `TextContent`, `Badge`, `Metric`, `Table`, `List`, `ErrorBanner`
  - Interactive Controls (`$binding` + form field state): `Button`, `TextInput`, `Input`, `Slider`, `Toggle`, `Select`
  - Unknown-component fallback: dashed diagnostic panel (`spec §10`) customizable via `ComponentRegistry::registerFallback()`.
- **3 Custom Audio Demo Components** (registered by `examples/morph` via `ComponentRegistry`): `Knob`, `WaveformScope`, `LevelMeter`.

---

## Real Measurements (Apple Silicon M1 Air, 8GB RAM, macOS arm64)

> **What is measured**: `parse_ms` (Rust streaming parse + eval) + `decode_ms` (`juce::JSON` -> `UiNode`) + `reconcile_ms` (C++ stable-ID diff) + `layout_ms` (JUCE bounds layout). This measures CPU pipeline time through component layout and **excludes** OS/GPU frame rasterization.

### Clean-Room Release Build (`cmake -DCMAKE_BUILD_TYPE=Release`)

| Scenario | Chunks | `parse_ms` | `decode_ms` | `reconcile_ms` | `layout_ms` | **`total_ms`** | Diff (`reused/created/replaced/removed/reordered`) |
|---|---:|---:|---:|---:|---:|---:|---|
| `kitchen-sink`: Support Form (Predefined, 20 nodes) | 23 | 0.271 | 0.096 | 0.076 | 0.954 | **1.400** | `19 / 1 / 0 / 0 / 1` |
| `kitchen-sink`: Support Form (1-char, 20 nodes) | 1,388 | 0.278 | 0.097 | 0.072 | 0.978 | **1.430** | `20 / 0 / 0 / 0 / 0` |
| `kitchen-sink`: Live Query (Predefined, 11 nodes) | 12 | 0.076 | 0.058 | 0.033 | 0.663 | **0.833** | `11 / 0 / 0 / 0 / 0` |
| `kitchen-sink`: Incremental Patch (1-char, 7 nodes) | Patch | 0.095 | 0.036 | 0.028 | 0.787 | **0.946** | `5 / 1 / 1 / 1 / 1` |
| `morph`: Tone knob insert mid-drag (9 nodes) | Chunk 2 | — | — | — | — | **3.644** | `8 / 1 / 0 / 0 / 0` (`Gain same_ptr=YES`) |
| `morph`: Sub + Delay + Presets insert (18 nodes) | Chunk 3 | — | — | — | — | **7.029** | `9 / 9 / 0 / 0 / 0` (`Gain same_ptr=YES`) |

### Real Audio Hardware Continuity Probe (macOS CoreAudio Built-in Output)
- Mid-drag `Tone` insertion latency (`push_to_layout_ms`): **0.723 ms** (initial frame: 1.70 ms)
- Audio callback progression: `blocks = 187 → 242 → 258 → 1426`, **`xruns = 0,0`**, audible check confirmed continuous tone with no dropouts or clicks
- UI continuity: `same_slider_ptr = true`, `value_before = 0.599`, `value_after = 0.599`
- Incremental C++ rebuild time on M1 Air (Debug, Ninja `-j2`): **1.62–1.93 s**

---

## Known Limitations

- **Custom `@Function` hooks (`@Upper`, etc.)**: `openui-lang 0.1.1`'s `Runtime` does not expose a host callback for custom pure functions, causing 2 of 59 official OpenUI 1.0 conformance fixtures to be skipped explicitly (0 failures).
- **Standalone focus**: Examples target standalone JUCE desktop applications. Audio plugin wrappers (VST3 / AU / AAX) are out of scope for this release, though `RendererComponent` is designed to sit inside any `juce::AudioProcessorEditor`.
- **Offline replay by default**: Demos replay deterministic offline OpenUI Lang streams so reviewers can test immediately without API keys; feeding chunks from a live LLM HTTP/SSE client simply calls `renderer.pushChunk(chunk, isFinal)` on the JUCE message thread.
- **No dynamic code execution**: Model output is parsed strictly as declarative OpenUI Lang. Queries and mutations never execute during streaming and always require host approval via `onToolFetch`.

---

## Licensing

- Original `openui-juce` code is licensed under the **MIT License** ([LICENSE](LICENSE)).
- Third-party notices—including `openui-lang` (MIT), OpenUI 1.0 fixtures / `@openuidev/lang-core` (MIT), and **JUCE 8.0.6** (AGPLv3 / Commercial, fetched by CMake and **not** vendored in this repository)—are documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Please review [JUCE licensing](https://juce.com/get-juce/) before distributing binaries linked with JUCE.
