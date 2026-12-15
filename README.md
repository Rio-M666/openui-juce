# OpenUI for JUCE — Native C++ Renderer

[![CI](https://github.com/Rio-M666/openui-juce/actions/workflows/ci.yml/badge.svg)](https://github.com/Rio-M666/openui-juce/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C)
![JUCE 8.0.6](https://img.shields.io/badge/JUCE-8.0.6-38d9a9)
![OpenUI 1.0 Fixtures](https://img.shields.io/badge/OpenUI%201.0%20Fixtures-57%2F59%20Pass%20(0%20Fail)-38d9a9)
![License: MIT](https://img.shields.io/badge/Library%20License-MIT-blue)

> **Native C++17 streaming OpenUI Lang renderer for JUCE — zero WebView, live LLM SSE streaming, stable-ID reconciliation, and audio-safe UI morphing.**
>
> *"The interface changes. The music never stops."*

![OpenUI for JUCE Morph live streaming demo — real native JUCE offscreen frames](docs/assets/morph-demo.gif)

*Real native JUCE frames rendered by `examples/morph`: while dragging the **Gain** rotary knob and synthesizing live audio, OpenUI Lang streams **Tone**, **Sub**, **Delay**, **Analog Warmth**, and `@Set` presets into the rack without breaking pointer identity, drag continuity, or audio callbacks.*

---

## Why `openui-juce`? (What We Built)

Generative UI usually stops at the browser. Real-time desktop and audio applications in C++/JUCE cannot afford an embedded WebView or full-tree teardowns mid-interaction.

Built on top of the MIT-licensed [`openui-lang`](https://github.com/wenod/openui-lang) Rust parser/runtime, **`openui-juce`'s core engineering contribution** is bringing streaming generative UI safely into native real-time C++ applications:

1. **Stable-ID Tree Reconciler (`openui::Reconciler`)**: UI-framework-independent diffing matching nodes by `(stable_id, type)` with bottom-up removal, type replacement, duplicate-ID repair, and pointer/drag/focus continuity.
2. **Hardened Rust ↔ C++17 Runtime Bridge (`bridge_c.h`)**: Panic-safe (`catch_unwind`) C ABI preserving statement IDs, streaming `partial` flags, `$binding` values, indexed `Action` plans, validation rules, and `Effect` streams (`Event` / `Fetch` / `Wake` / `Redraw`).
3. **Extensible Native `ComponentRegistry` + 18 Built-In JUCE Widgets**: Drop-in `openui::RendererComponent` with a studio-dark `Theme`, unknown-component diagnostic fallback (`spec §10`), and a 5-line API to register custom native C++ controls (`Knob`, `WaveformScope`, `LevelMeter`, etc.).
4. **Live LLM SSE Client (`openui::LlmStreamClient`) + Offline Replay**: Zero-extra-dependency OpenAI-compatible SSE streaming (`POST /chat/completions`, `stream: true`) using JUCE's native networking stack—works with OpenAI, OpenRouter, or local Ollama, while keeping instant zero-API-key offline replay.
5. **Lifecycle & Real-Time Performance Engineering**: Deferred async teardown of self-removing JUCE widgets (eliminating mid-callback UAF), reentrant FIFO effect queuing, cached text/scrollbar layout (**1,000-node update in 9.36 ms P50**), and lock-free atomic/SPSC audio separation.

---

## Two Independent Demos on One Library

<table>
  <tr>
    <td width="50%">
      <strong>1. Real-Time Audio Synth (<code>examples/morph</code>)</strong><br/>
      Custom <code>Knob</code>, <code>WaveformScope</code>, and <code>LevelMeter</code> registered on <code>openui::RendererComponent</code>. Supports both mid-drag offline streaming and Live LLM prompts (<em>"Make this sound warmer and give me controls to adjust the ambience"</em>).<br/><br/>
      <img src="docs/assets/morph.png" alt="Morph real-time audio demo screenshot" />
    </td>
    <td width="50%">
      <strong>2. General-Purpose Playground (<code>examples/kitchen-sink</code>)</strong><br/>
      Same <code>openui::juce</code> library with zero audio code: forms, live spec validation rules, reactive <code>$state</code>, offline <code>Query</code> tools, <code>§7</code> incremental patches, <code>Predefined / 1-char / Random</code> chunking, Live LLM bar, and real-time latency telemetry.<br/><br/>
      <img src="docs/assets/kitchen-sink.png" alt="Kitchen-sink streaming playground screenshot" />
    </td>
  </tr>
</table>

Plus [`examples/minimal/main.cpp`](examples/minimal/main.cpp) (90-line copy-paste host) and [`examples/external-consumer/`](examples/external-consumer/CMakeLists.txt) (independent third-party CMake project verifying `add_subdirectory` with a pre-existing host JUCE target).

---

## Quick Start

### Prerequisites
- C++17 compiler (Xcode Command Line Tools on macOS, GCC/Clang on Linux)
- CMake `>= 3.22`, Ninja, Rust stable (`cargo`)
- On Linux: JUCE system packages (`libasound2-dev libcurl4-openssl-dev libfontconfig1-dev libfreetype-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev`)

### Clone, Build & Run

```bash
git clone https://github.com/Rio-M666/openui-juce.git
cd openui-juce

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
```

Launch the demos (works 100% offline, no API key needed):

```bash
# Real-time audio demo (lower speaker volume first; or pass --simulate without audio hardware)
./build/openui_morph
./build/openui_morph --simulate

# General-purpose Streaming Playground
./build/openui_kitchen_sink

# Minimal 90-line host example
./build/openui_minimal
```

### Live LLM Mode (Optional — OpenAI, OpenRouter, or Local Ollama)

Both `openui_morph` and `openui_kitchen_sink` include a **Live LLM** prompt bar powered by `openui::LlmStreamClient`:

```bash
# With OpenAI (or any OpenAI-compatible API)
OPENAI_API_KEY="sk-..." OPENAI_MODEL="gpt-4o-mini" ./build/openui_morph

# With local Ollama (no API key required)
OPENAI_BASE_URL="http://localhost:11434/v1" OPENAI_MODEL="qwen2.5-coder:7b" ./build/openui_kitchen_sink
```

Type a prompt such as *"Make this sound warmer and give me controls to adjust the ambience"* and click **Generate (LLM)**—tokens stream over SSE directly into `RendererComponent::pushChunk()` while audio keeps running uninterrupted.

---

## Integrating Into Your JUCE Project

`CMakeLists.txt` respects an existing `juce::juce_core` / `juce::juce_gui_basics` target if your host already adds JUCE (verified in CI via [`examples/external-consumer/`](examples/external-consumer/CMakeLists.txt)).

```cmake
add_subdirectory(third_party/openui-juce)
target_link_libraries(my_juce_app PRIVATE openui::juce)
```

```cpp
#include <openui_juce/openui_juce.h>

class MyComponent : public juce::Component {
    openui::RendererComponent renderer;

public:
    MyComponent() {
        // Extend the 18 built-in widgets with your own native JUCE control:
        renderer.registry().registerComponent(
            "Knob",
            [](const openui::UiNode& node, uint64_t token, const openui::RenderContext& ctx) {
                return std::make_unique<MyCustomKnobAdapter>(node, token, ctx);
            });

        renderer.onHostEvent = [](const openui::HostEvent& ev) {
            DBG("Host event: " << ev.kind << " / " << ev.message);
        };
        renderer.onToolFetch = [this](const openui::ToolFetch& req) {
            renderer.deliverToolResult(req.id, runApprovedHostTool(req.tool, req.args));
        };

        addAndMakeVisible(renderer);
        renderer.pushChunk("root = Card([h, msg])\nh = Header(\"Live UI\")\n", false);
        renderer.pushChunk("msg = Text(\"Streamed natively in C++17.\")\n", true);
    }

    void resized() override { renderer.setBounds(getLocalBounds()); }
};
```

---

## Stable-ID Reconciliation Guarantee

`decodeSnapshotJson()` assigns every `UiNode` a deterministic ID in priority order:

| Priority | Source | Generated ID | Continuity on Prepend / Reorder |
|---:|---|---|---|
| 1 | OpenUI statement name (`gain = Knob(...)`) | `stmt:gain` | **Guaranteed** — exact `juce::Component` instance, drag, focus & edits preserved |
| 2 | Explicit `id` / `key` / `name` prop | `<parent>/key:<val>` | **Guaranteed** within parent — exact instance preserved across prepend & reorder |
| 3 | Anonymous node (no statement, no key/name) | `<parent>/<Type>[<index>]` | **Positional fallback** (like React index keys): prepending shifts slots deterministically without crashing or duplicating IDs |

Duplicate IDs anywhere in a tree are deterministically disambiguated (`#2`, `#3`, ...) so malformed or hostile streams never overwrite or crash live adapters. Both explicit-key preservation and anonymous prepend fallback are explicitly verified in `Stable ID vs anonymous prepend boundary` (`tests/core_tests.cpp`).

---

## Performance Benchmarks (M1 Air 8GB, macOS arm64, Release)

> **Measurement scope**: `Parse` (Rust streaming parse/eval) + `Decode` (`juce::JSON` -> `UiNode`) + `Reconcile` (C++ stable-ID diff) + `Layout` (JUCE bounds layout). Excludes OS/GPU rasterization.

### Scalability: 20 to 1,000 Live Native Widgets (`./build/openui_juce_benchmark`)

Reproducing reactive state updates across 20–1,000 live native JUCE components (100% instance reuse, `created = 0`):

| Nodes | Init ms | **Total P50 ms** | **Total P95 ms** | **Total P99 ms** | **Max ms** | Parse P50 | Decode P50 | Reconcile P50 | Layout P50 | Reused / Created |
|------:|--------:|-----------------:|-----------------:|-----------------:|-----------:|----------:|-----------:|--------------:|-----------:|-----------------:|
| **20** | 22.535 | **0.387** | 0.417 | 0.515 | 0.515 | 0.055 | 0.068 | 0.043 | 0.220 | 20 / 0 |
| **100** | 27.613 | **1.004** | 1.039 | 1.108 | 1.108 | 0.239 | 0.270 | 0.255 | 0.216 | 100 / 0 |
| **500** | 143.847 | **4.556** | 4.866 | 4.933 | 4.933 | 1.173 | 1.448 | 1.555 | 0.226 | 500 / 0 |
| **1,000** | 287.122 | **9.357** | 10.170 | 10.258 | 10.258 | 2.260 | 3.219 | 3.304 | 0.244 | 1,000 / 0 |

*Even at **1,000 live native widgets**, P99 update time is **10.26 ms** (comfortably inside a 16.67 ms 60 fps frame budget). Eliminating scrollbar-width cache ping-pong in `RendererComponent::updateLayout()` plus prop-equality short-circuiting in `TextBlock` cut 1,000-node Layout P50 from 272.6 ms down to **0.244 ms**.*

### Continuous Streaming & Audio Soak (15 s, 48 kHz / 256-sample Simulated Audio Thread)
- **718 continuous UI stream frames** (`Random` chunking + periodic reset): `P50 = 1.694 ms`, `P95 = 3.930 ms`, `P99 = 10.401 ms`, **`Max = 13.325 ms`**
- **2,814 audio blocks**, **`sim_late_callbacks = 0`**

### Demo & Real Audio Hardware Measurements
- `kitchen-sink` Release (`Support Form` 20 nodes / 1,388 1-char chunks): **`1.43 ms`**, `Live Query` (11 nodes): **`0.83 ms`**, `Incremental Patch`: **`0.95 ms`**
- `morph` Release (`--self-test`): Chunk 2 Tone insert **`3.64 ms`**, Chunk 3 Sub+Delay+Presets insert **`7.03 ms`**, `Gain same_ptr=YES`
- Real macOS CoreAudio hardware continuity probe (built-in speaker): mid-drag `Tone` insert **`0.723 ms`**, `blocks = 187 -> 1426`, **`xruns = 0,0`**, audible check confirmed no dropouts or clicks

---

## Conformance & Automated Test Suite

Reference spec: [`thesysdev/openui`](https://github.com/thesysdev/openui) commit `c279b04f27a1cd5b22eb8092618f67561197b989` (`spec/fixtures/1.0/`, vendored in `tests/fixtures/openui-1.0/`).

```bash
cargo test --manifest-path rust/openui_juce_bridge/Cargo.toml --locked -j 2 -- --nocapture
ctest --test-dir build --output-on-failure -V
./build/openui_minimal --self-test && ./build/openui_kitchen_sink --self-test && ./build/openui_morph --self-test
```

| Layer | Suite | Result | Details |
|---|---|---:|---|
| **1. Rust C ABI Bridge** | `bridge_tests.rs` | **13 / 13 PASS** | FFI safety, panic boundary, 1-char vs batch, bindings, queries/mutations/wake, patches, rules |
| **1. Official OpenUI 1.0 Conformance** | `conformance_bridge.rs` | **57 / 59 PASS** (2 skip, 0 fail) | All 8 fixture areas + **12 / 12 interactions**. The 2 skipped cases (`evaluation/010-function-registered`, `errors/014-function-literal-args`) rely on a custom `@Upper` hook not exposed by `openui-lang 0.1.1`'s `Runtime`. |
| **2. C++17 Headless Core** | `openui_juce_core_tests` | **33 / 33 PASS** | Includes 19 official `streaming/`/`actions/`/`state/` fixtures, `SseContentExtractor`, mock local HTTP SSE `LlmStreamClient` E2E, explicit vs anonymous Stable-ID regression tests. Verified with ASan + UBSan. |
| **3. JUCE Native GUI** | `openui_juce_gui_tests` | **11 / 11 PASS** | Mid-stream Slider pointer reuse & zero spurious reparent/resize, reactive text, live validation, form actions, all 18 built-ins, custom/fallback, deferred removal, reentrant tool effects, teardown safety. |
| **4. Examples & External Host** | `--self-test` + `external-consumer` | **12 / 12 PASS** | `minimal` (1), `kitchen-sink` (9), `morph` (1; ASan + TSan + UBSan), `external-consumer` (1; separate CMake host with pre-existing JUCE). |

---

## Known Limitations

- **Custom `@Function` hooks (`@Upper`, etc.)**: `openui-lang 0.1.1`'s `Runtime` does not expose a host callback for custom pure functions (2 of 59 conformance fixtures skipped explicitly, 0 failures).
- **Standalone desktop focus**: Examples are standalone JUCE desktop applications; VST3/AU/AAX plugin wrappers are not included in this release, though `RendererComponent` embeds cleanly inside any `juce::AudioProcessorEditor`.
- **No dynamic code execution**: Generated output is strictly declarative OpenUI Lang; queries and mutations never execute while streaming and always require host approval in `onToolFetch`.

---

## Licensing

- Original `openui-juce` source code is licensed under the **MIT License** ([LICENSE](LICENSE)).
- Third-party notices—including `openui-lang` (MIT), OpenUI 1.0 fixtures / `@openuidev/lang-core` (MIT), and **JUCE 8.0.6** (AGPLv3 / Commercial, fetched by CMake and **not** vendored in this repository)—are documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Review [JUCE licensing](https://juce.com/get-juce/) before distributing JUCE-linked binaries.
