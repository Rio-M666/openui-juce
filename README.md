# OpenUI for JUCE — Native C++ Renderer

[![CI](https://github.com/Rio-M666/openui-juce/actions/workflows/ci.yml/badge.svg)](https://github.com/Rio-M666/openui-juce/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C)
![JUCE 8.0.6](https://img.shields.io/badge/JUCE-8.0.6-38d9a9)
![OpenUI 1.0 Fixtures](https://img.shields.io/badge/OpenUI%201.0%20Fixtures-57%2F59%20Pass%20(0%20Fail)-38d9a9)
![License: MIT](https://img.shields.io/badge/Library%20License-MIT-blue)

## AI-generated native interfaces that evolve while you're using them.

An OpenUI renderer for **JUCE**. No WebView. No interrupted audio. No lost interaction during incremental updates.

> *"The interface changes. The music never stops."*

![OpenUI for JUCE Morph live streaming demo — real native JUCE offscreen frames](docs/assets/morph-demo.gif)

*Real native JUCE frames rendered by `examples/morph`: while actively dragging the **Gain** rotary knob and synthesizing live audio, OpenUI Lang streams **Tone**, **Sub**, **Delay**, **Analog Warmth**, and `@Set` presets into the rack without breaking pointer identity, drag continuity, or audio callbacks.*

---

## Why `openui-juce`? (What We Built)

Most generative UI stops at the browser. Real-time desktop and audio software in C++/JUCE cannot afford an embedded WebView or full-tree teardowns mid-drag.

Using the MIT-licensed [`openui-lang`](https://github.com/wenod/openui-lang) Rust parser/runtime for OpenUI Lang evaluation, **`openui-juce`'s own engineering contribution** is the native real-time rendering and streaming lifecycle layer on top:

1. **State-Preserving Live LLM Streaming Patches (`pushPatchChunk` / `cancelPatchStream`)**: Feeds the live program (`currentSource()`) back into follow-up LLM prompts and merges complete streamed lines onto the active session in place—preserving surviving widget pointers (`same_ptr=YES`), active drags, user edits, and audio callbacks whenever stable IDs and types remain in the tree, and restoring the pre-patch program source on cancel, truncation (`finish_reason=length`), or network error.
2. **Stable-ID Tree Reconciler (`openui::Reconciler`)**: UI-framework-independent C++17 diffing by `(stable_id, type)` with bottom-up teardown, type replacement, deterministic duplicate-ID disambiguation, and zero spurious reparent/resize calls.
3. **Hardened Rust ↔ C++17 C ABI Bridge (`bridge_c.h`)**: Panic-safe (`catch_unwind`) FFI preserving statement IDs, streaming `partial` flags, `$binding` values, indexed `Action` plans, validation rules, and `Effect` streams (`Event` / `Fetch` / `Wake` / `Redraw`).
4. **18 Built-In Native JUCE Widgets + Extensible `ComponentRegistry`**: Drop-in `openui::RendererComponent` with a studio-dark `Theme`, unknown-component diagnostic fallback (`spec §10`), deferred async teardown of self-removing widgets (anti-UAF), reentrant FIFO effect queuing, and a 5-line API to register custom C++ controls.
5. **Production-Hardened Native SSE Client (`openui::LlmStreamClient`)**: Zero-extra-dependency OpenAI-compatible SSE client (`POST /chat/completions`, `stream: true`) with per-request isolated chunk buffers, monotonic request generation tokens (rejecting stale async events across stop/restart), non-blocking cancellation, unexpected-disconnect and `finish_reason=length` truncation detection, response byte-cap protection, and instant zero-API-key offline replay.

---

## Two Independent Demos on One Library

<table>
  <tr>
    <td width="50%">
      <strong>1. Real-Time Audio Synth (<code>examples/morph</code>)</strong><br/>
      Custom <code>Knob</code>, <code>WaveformScope</code>, and <code>LevelMeter</code> registered on <code>openui::RendererComponent</code>. Supports mid-drag offline streaming and state-preserving Live LLM patching (<em>"Make this sound warmer and give me controls to adjust the ambience"</em>).<br/><br/>
      <img src="docs/assets/morph.png" alt="Morph real-time audio demo screenshot" />
    </td>
    <td width="50%">
      <strong>2. General-Purpose Playground (<code>examples/kitchen-sink</code>)</strong><br/>
      Same <code>openui::juce</code> library with zero audio code: forms, live spec validation rules, reactive <code>$state</code>, offline <code>Query</code> tools, <code>§7</code> incremental patches, <code>Predefined / 1-char / Random</code> chunking, Live LLM patching, and real-time latency telemetry.<br/><br/>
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

### Live LLM Mode (Optional — OpenAI, OpenRouter, Compatible APIs, or Local Ollama)

Both `openui_morph` and `openui_kitchen_sink` include a **Live LLM** bar powered by `openui::LlmStreamClient` and `RendererComponent::pushPatchChunk()`:

```bash
# With OpenAI (or any OpenAI-compatible API; optional OPENAI_REASONING_EFFORT=low for reasoning models)
OPENAI_API_KEY="sk-..." OPENAI_MODEL="gpt-4o-mini" ./build/openui_morph

# With local Ollama (no API key required)
OPENAI_BASE_URL="http://localhost:11434/v1" OPENAI_MODEL="qwen2.5-coder:7b" ./build/openui_kitchen_sink
```

Type a prompt such as *"Make this sound warmer and give me controls to adjust the ambience"* and click **Generate (LLM)**—tokens stream over SSE directly into `RendererComponent::pushPatchChunk()`, evolving the live native UI in place while existing knobs, user edits, and audio keep running.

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
        // Later, stream a live LLM edit without destroying existing native controls:
        // renderer.pushPatchChunk(sseDelta, isFinal);
    }

    void resized() override { renderer.setBounds(getLocalBounds()); }
};
```

---

## Native JUCE Widget Coverage Matrix

All 18 built-in OpenUI widgets (plus spec §10 unknown-component fallback and host-registered extensions) are implemented natively in [`src/juce/builtins.cpp`](src/juce/builtins.cpp) using JUCE primitives—zero HTML/WebView:

| OpenUI Widget | Native JUCE Implementation | Reactive `$binding` / Form State | Actions / Rules | Partial Streaming & Reuse |
|---|---|---|---|---|
| `Stack`, `Row`, `Card`, `List` | Custom `Component` layout container | — | — | In-place child diff & reorder |
| `Form` | Scoped `Component` container | Propagates `activeFormName` scope | Form-scoped action snapshots | Preserves child controls |
| `Header`, `Text`, `TextContent`, `ErrorBanner` | Native `juce::Graphics` + cached `TextLayout` | Renders reactive expressions | — | Incremental text updates, cached wrap |
| `Badge`, `Metric` | Native `juce::Graphics` vector cards | Renders reactive values / deltas | — | Reused by stable ID |
| `Table` | Clipped virtualized-paint `Component` | Renders query / reactive rows | — | Only visible rows painted |
| `Button` | `juce::TextButton` | — | `@Set`, `@Reset`, `@ToAssistant`, custom actions | Pointer & enabled state preserved |
| `TextInput`, `Input` | `juce::TextEditor` + inline error `Label` | Two-way `$binding` & unbound fields | Live spec §5.4 `rules` validation | Focus & user text preserved while streaming |
| `Slider` | `juce::Slider` (linear) | Two-way `$binding` & unbound fields | Clamped `min`/`max`/`step` | Pointer & active drag preserved |
| `Toggle` | `juce::ToggleButton` | Two-way `$binding` (`value`/`checked`) | — | Pointer & user toggle preserved |
| `Select` | `juce::ComboBox` | Two-way `$binding` & unbound fields | String or `{label, value}` options | Selection preserved across updates |
| *Unknown type* | Diagnostic fallback card (`spec §10`) | Displays type & props safely | Non-fatal | Never crashes on unknown LLM output |
| *Host extensions* | `Knob`, `WaveformScope`, `LevelMeter` (`morph`) | Two-way `$binding` + lock-free DSP atomics | Mid-drag stream trigger | `same_ptr=YES` across replay & live patches |

---

## Stable-ID Reconciliation: Guarantees & Boundaries

`decodeSnapshotJson()` assigns every `UiNode` a deterministic ID in priority order:

| Priority | Source | Generated ID | Continuity Guarantee |
|---:|---|---|---|
| 1 | OpenUI statement name (`gain = Knob(...)`) | `stmt:gain` | **Guaranteed** — exact `juce::Component` instance, active drag, focus & edits preserved across prepend, reorder, and live streaming patches |
| 2 | Explicit `id` / `key` / `name` prop | `<parent>/key:<val>` | **Guaranteed within parent** — exact instance preserved across prepend & reorder |
| 3 | Anonymous node (no statement, no key/name) | `<parent>/<Type>[<index>]` | **Positional fallback** (like React index keys): deterministic and crash-safe, but prepending shifts positional slots |

**Explicit boundaries**:
- **Conditions for instance reuse**: A native widget instance (and active drag/focus) is preserved when (1) its Stable-ID is kept, (2) its component type is unchanged, and (3) the node remains present in the tree across intermediate frames.
- **Duplicate IDs**: Duplicate IDs anywhere in a tree are deterministically disambiguated (`#2`, `#3`, ...) to guarantee crash- and overwrite-safety rather than logical identity across arbitrary reordering.
- **Type replacement & patch restore**: Changing a node's component type cleanly retires the old adapter via deferred async deletion and mounts the new widget. `cancelPatchStream()` / rejected final patches restore the pre-patch program source and reuse surviving stable-ID nodes (widgets removed mid-stream are recreated on restore, and host side effects are not transactionally rolled back).

---

## Performance Benchmarks (M1 Air 8GB, macOS arm64, Release)

> **Measurement scope**: `Parse` (Rust streaming parse/eval) + `Decode` (`juce::JSON` -> `UiNode`) + `Reconcile` (C++ stable-ID diff) + `Layout` (JUCE bounds layout). **OS/GPU rasterization is excluded**, so these numbers measure the renderer update pipeline rather than total compositor frame time.

### 1. Reactive State Updates (`./build/openui_juce_benchmark`, 100 iterations each, 100% reuse)

| Nodes | Iters | Init ms | **Total P50 ms** | **Total P95 ms** | **Total P99 ms** | **Max ms** | Parse P50 | Decode P50 | Reconcile P50 | Layout P50 | Reused / Created |
|------:|------:|--------:|-----------------:|-----------------:|-----------------:|-----------:|----------:|-----------:|--------------:|-----------:|-----------------:|
| **20** | 100 | 31.840 | **0.381** | 0.410 | **0.418** | 0.500 | 0.051 | 0.064 | 0.043 | 0.219 | 20 / 0 |
| **100** | 100 | 28.323 | **0.993** | 1.018 | **1.059** | 1.081 | 0.230 | 0.269 | 0.254 | 0.216 | 100 / 0 |
| **500** | 100 | 143.399 | **4.434** | 4.797 | **5.112** | 5.355 | 1.126 | 1.415 | 1.518 | 0.223 | 500 / 0 |
| **1,000** | 100 | 313.904 | **9.354** | 9.738 | **10.706** | 11.754 | 2.263 | 3.212 | 3.284 | 0.249 | 1,000 / 0 |

### 2. Structural Patch Churn (100 iterations each: +10 created / -10 removed + reorder in-place)

| Nodes | Iters | Churn | **Total P50 ms** | **Total P95 ms** | **Total P99 ms** | **Max ms** | Reconcile P50 | Layout P50 | Reused / Created / Removed |
|------:|------:|------:|-----------------:|-----------------:|-----------------:|-----------:|--------------:|-----------:|---------------------------:|
| **30** | 100 | +10 / -10 | **0.392** | 0.403 | **0.420** | 0.438 | 0.074 | 0.001 | 20 / 10 / 10 |
| **110** | 100 | +10 / -10 | **1.448** | 1.546 | **1.702** | 1.844 | 0.314 | 0.002 | 100 / 10 / 10 |
| **510** | 100 | +10 / -10 | **7.137** | 10.142 | **13.848** | 14.707 | 1.730 | 0.006 | 500 / 10 / 10 |

### 3. Continuous Streaming Soak (15 s, simulated 48 kHz / 256-sample audio thread, non-CoreAudio)
- **641 continuous UI stream frames** (`Random` chunking + periodic reset): `P50 = 2.050 ms`, `P95 = 3.989 ms`, `P99 = 10.834 ms`, **`Max = 11.579 ms`**
- **2,815 simulated audio blocks**, **`sim_late_callbacks = 0`**, non-eliminated DSP energy checksum `122.900`

### 4. Real Audio Hardware Probe (macOS CoreAudio, built-in speaker)
- Mid-drag `Tone` insert: **`0.723 ms`** parse-to-layout, `blocks = 187 -> 1426`, **`xruns = 0,0`**, audible verification confirmed zero dropouts or clicks.

---

## Conformance & Automated Test Suite

Reference spec: [`thesysdev/openui`](https://github.com/thesysdev/openui) commit `c279b04f27a1cd5b22eb8092618f67561197b989` (`spec/fixtures/1.0/`, vendored in `tests/fixtures/openui-1.0/`).

```bash
cargo test --manifest-path rust/openui_juce_bridge/Cargo.toml --locked -j 2 -- --nocapture
ctest --test-dir build --output-on-failure -V
./build/openui_minimal --self-test && ./build/openui_kitchen_sink --self-test && ./build/openui_morph --self-test
```

| Layer | Suite | Result | What It Proves |
|---|---|---:|---|
| **1. Rust C ABI Bridge** | `bridge_tests.rs` | **14 / 14 PASS** | FFI safety, panic boundary, 1-char vs batch, bindings, queries/mutations/wake, streaming patches + rollback, rules |
| **1. Official OpenUI 1.0 Conformance** | `conformance_bridge.rs` | **57 / 59 PASS** (2 skip, 0 fail) | Runtime/bridge evaluation across all 8 fixture areas + **12 / 12 interactions** (2 skipped `@Upper` custom function fixtures not exposed by `openui-lang 0.1.1`) |
| **2. C++17 Headless Core** | `openui_juce_core_tests` | **34 / 34 PASS** | 19 official `streaming/`/`actions/`/`state/` fixtures, streaming patch + rollback, mock HTTP SSE E2E (including truncated disconnect & byte cap), explicit vs anonymous Stable-ID tests. Verified with ASan + UBSan. |
| **3. JUCE Native GUI** | `openui_juce_gui_tests` | **12 / 12 PASS** | Native widget rendering, mid-stream Slider pointer reuse, state-preserving streaming patches + rollback, reactive text, live validation, all 18 built-ins, custom/fallback, deferred removal, reentrant tool effects, teardown safety. |
| **4. Examples & External Host** | `--self-test` + `external-consumer` | **12 / 12 PASS** | `minimal` (1), `kitchen-sink` (9), `morph` (1 — including **Mid-drag Live LLM Streaming Patch**; ASan + TSan + UBSan), `external-consumer` (1 — independent CMake host with pre-existing JUCE). |

---

## Known Limitations

- **Custom `@Function` hooks (`@Upper`, etc.)**: `openui-lang 0.1.1`'s `Runtime` does not expose a host callback for custom pure functions (2 of 59 conformance fixtures skipped explicitly, 0 failures).
- **Standalone desktop focus**: Examples are standalone JUCE desktop applications; VST3/AU/AAX plugin wrappers are not included in this release, though `RendererComponent` embeds cleanly inside any `juce::AudioProcessorEditor`.
- **No dynamic code execution**: Generated output is strictly declarative OpenUI Lang; queries and mutations never execute while streaming and always require host approval in `onToolFetch`.

---

## Licensing

- Original `openui-juce` source code is licensed under the **MIT License** ([LICENSE](LICENSE)).
- Third-party notices—including `openui-lang` (MIT), OpenUI 1.0 fixtures / `@openuidev/lang-core` (MIT), and **JUCE 8.0.6** (AGPLv3 / Commercial, fetched by CMake and **not** vendored in this repository)—are documented in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Review [JUCE licensing](https://juce.com/get-juce/) before distributing JUCE-linked binaries.
