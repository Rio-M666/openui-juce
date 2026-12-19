#include <openui_juce/openui_juce.h>
#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace {
using juce::String;
using juce::var;
using Bounds = juce::Rectangle<int>;
constexpr uint32_t frameSize = 512;
using Samples = std::array<float, frameSize>;
using namespace std::chrono_literals;

static_assert(std::atomic<float>::is_always_lock_free && std::atomic<bool>::is_always_lock_free
              && std::atomic<uint32_t>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free);

// 512 サンプルずつ公開する SPSC リング。0 は読み取り完了、512 / 1024 は公開区間の終端。
// UI が遅れても待たず、公開していない側だけを再利用する。
class ScopeRing {
    float ring[1024] {};
    uint32_t cursor = 0;
    std::atomic<uint32_t> writeIndex {0};

public:
    void push(float sample) noexcept {
        ring[cursor++] = sample;
        if (cursor % frameSize != 0)
            return;
        if (writeIndex.load(std::memory_order_acquire) == 0) {
            writeIndex.store(cursor, std::memory_order_release);
            cursor %= std::size(ring);
        } else {
            cursor -= frameSize;
        }
    }

    bool read(Samples& samples) noexcept {
        const auto end = writeIndex.load(std::memory_order_acquire);
        if (end == 0)
            return false;
        std::copy_n(ring + end - samples.size(), samples.size(), samples.begin());
        writeIndex.store(0, std::memory_order_release);
        return true;
    }
};

class MorphSynth final : public juce::AudioIODeviceCallback {
    static constexpr float limit = 0.055f;
    static constexpr double pi = juce::MathConstants<double>::pi;
    std::array<float, 65536> delayL {}, delayR {};
    int delayLength = 0, tap = 0;
    double phase = 0, phaseScale = 0, lfoPhase = 0, lfoScale = 0;
    float coefficient = 0, muteCoefficient = 0;
    float level = 0, pitch = 0.55f, sub = 0, wet = 0, colour = 0, gate = 0;

    static void smooth(float& current, float target, float alpha) noexcept {
        current += alpha * (target - current);
        if (std::abs(target - current) < 0.000001f)
            current = target;
    }

public:
    std::atomic<float> gain {0.30f}, tone {0.55f}, subMix {0}, delayMix {0}, warmthAmount {0};
    std::atomic<bool> warmth {false}, muted {false};
    std::atomic<uint64_t> blocks {0};
    std::atomic<float> peakL {0}, peakR {0}, rms {0};
    ScopeRing scope;

    static float frequency(float value) noexcept { return 140.0f + 380.0f * value; }

    void audioDeviceAboutToStart(juce::AudioIODevice* device) override {
        const double rate = device ? device->getCurrentSampleRate() : 48000.0;
        phaseScale = pi / rate;
        lfoScale = (2.0 * pi * 0.42) / rate;
        coefficient = float(1.0 - std::exp(-1.0 / (rate * 0.012)));
        muteCoefficient = float(1.0 - std::exp(-1.0 / (rate * 0.003)));
        delayLength = std::clamp(int(rate * 0.23), 1, int(delayL.size()));
        tap = 0;
        delayL.fill(0);
        delayR.fill(0);
        gate = 0;
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const* out,
                                          int channels, int count,
                                          const juce::AudioIODeviceCallbackContext&) noexcept override {
        const auto targetGain = gain.load(std::memory_order_relaxed);
        const auto targetTone = tone.load(std::memory_order_relaxed);
        const auto targetSub = subMix.load(std::memory_order_relaxed);
        const auto targetDelay = delayMix.load(std::memory_order_relaxed);
        const auto targetWarmth = std::clamp(
            std::max(warmth.load(std::memory_order_relaxed) ? 1.0f : 0.0f,
                     warmthAmount.load(std::memory_order_relaxed)),
            0.0f, 1.0f);
        const auto targetGate = muted.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
        float leftPeak = 0, rightPeak = 0, power = 0;
        for (int i = 0; i < count; ++i) {
            smooth(level, targetGain, coefficient);
            smooth(pitch, targetTone, coefficient);
            smooth(sub, targetSub, coefficient);
            smooth(wet, targetDelay, coefficient);
            smooth(colour, targetWarmth, coefficient);
            smooth(gate, targetGate, muteCoefficient);

            lfoPhase += lfoScale;
            if (lfoPhase >= 2 * pi)
                lfoPhase -= 2 * pi;
            const float lfo = float(std::sin(lfoPhase));
            // Subtle pitch drift when ambience/delay is up so space is unmistakably audible on sustained tones.
            const float modFreq = frequency(pitch) * (1.0f + 0.008f * wet * lfo);
            phase += phaseScale * modFreq;
            if (phase >= 2 * pi)
                phase -= 2 * pi;
            const float main = float(std::sin(2 * phase));
            const float second = 1 - 2 * main * main;
            const float third = main * (3 - 4 * main * main);
            const float fifth = float(std::sin(3 * phase + 0.7 * lfo));
            const float dry = main + colour * (0.36f * second + 0.24f * third)
                                   + sub * 0.85f * float(std::sin(phase));
            const float ambientVoice = wet * 0.45f * fifth;

            const float echoL = delayL[tap], echoR = delayR[tap];
            delayL[tap] = dry + ambientVoice + echoR * 0.56f;
            delayR[tap] = echoL * 0.70f - ambientVoice * 0.8f;
            if (++tap == delayLength)
                tap = 0;

            const float stereoSpreadL = 1.0f + 0.22f * wet * lfo;
            const float stereoSpreadR = 1.0f - 0.22f * wet * lfo;
            const float direct = dry * (1 - 0.45f * wet);
            const float left = limit * std::tanh(level * (direct * stereoSpreadL + wet * (echoL + ambientVoice)));
            const float right = limit * std::tanh(level * (direct * stereoSpreadR + wet * (echoR - ambientVoice)));
            scope.push(0.5f * (left + right));
            const float l = gate * left, r = gate * right;
            for (int ch = 0; ch < channels; ++ch)
                if (out[ch])
                    out[ch][i] = ch == 0 ? l : ch == 1 ? r : 0.0f;
            leftPeak = std::max(leftPeak, std::abs(l));
            rightPeak = std::max(rightPeak, std::abs(r));
            power += l * l + r * r;
        }
        peakL.store(leftPeak, std::memory_order_relaxed);
        peakR.store(rightPeak, std::memory_order_relaxed);
        rms.store(count > 0 ? std::sqrt(power / (2 * count)) : 0, std::memory_order_relaxed);
        blocks.fetch_add(1, std::memory_order_release);
    }
};

// デバイスとシミュレータの寿命はストリームや Replay から独立させる。
struct AudioOutput {
    MorphSynth synth;
    std::unique_ptr<juce::AudioDeviceManager> manager;
    std::atomic<bool> running {true};
    std::atomic<uint64_t> missedDeadlines {0};
    std::thread worker;
    bool fallback = false;

    AudioOutput(bool simulate, bool hasDisplay) {
        if (!simulate) {
            manager = std::make_unique<juce::AudioDeviceManager>();
            const auto error = manager->initialiseWithDefaultDevices(0, 2);
            auto* device = manager->getCurrentAudioDevice();
            if (error.isEmpty() && device && device->isOpen() && !device->getActiveOutputChannels().isZero()) {
                synth.muted.store(!hasDisplay); // 画面がなく Mute を操作できないときは実出力を止める。
                manager->addAudioCallback(&synth);
                return;
            }
            manager.reset();
            fallback = true;
        }
        synth.audioDeviceAboutToStart(nullptr);
        worker = std::thread([this] {
            float left[256], right[256];
            float* outputs[] {left, right};
            auto next = std::chrono::steady_clock::now();
            while (running.load(std::memory_order_relaxed)) {
                synth.audioDeviceIOCallbackWithContext(nullptr, 0, outputs, 2, 256, {});
                next += 5333333ns; // 256 / 48000 s
                if (const auto now = std::chrono::steady_clock::now(); now > next) {
                    missedDeadlines.fetch_add(1, std::memory_order_relaxed);
                    next = now;
                }
                std::this_thread::sleep_until(next);
            }
        });
    }

    ~AudioOutput() {
        if (manager) {
            manager->removeAudioCallback(&synth);
        } else {
            running.store(false, std::memory_order_relaxed);
            worker.join();
            synth.audioDeviceStopped();
        }
    }
};

juce::Font mono(float size) {
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), size, juce::Font::plain));
}

void text(juce::Graphics& g, Bounds area, const String& value, juce::Colour colour, float size,
          juce::Justification align = juce::Justification::centredLeft, bool fixed = false) {
    g.setColour(colour);
    g.setFont(fixed ? mono(size) : juce::Font(juce::FontOptions(size, juce::Font::bold)));
    g.drawText(value, area, align);
}

int panelHeight(const juce::Component& control) {
    // 見出し、カードの余白、プリセットに 290px を残し、残りを上下の Row で等分する。
    if (auto* view = control.findParentComponentOfClass<openui::RendererComponent>())
        return std::clamp((view->getHeight() - 290) / 2, 108, 162);
    return 162;
}

bool matchesAny(const String& haystack, std::initializer_list<const char*> needles) {
    const auto lower = haystack.toLowerCase();
    for (const auto* n : needles)
        if (lower.contains(n))
            return true;
    return false;
}

float normalizeRange(double value, double lo = 0.0, double hi = 1.0, bool hasExplicitRange = false) {
    if (!std::isfinite(value))
        return 0.0f;
    if (hasExplicitRange && lo < hi && std::isfinite(hi - lo))
        return std::clamp(float((value - lo) / (hi - lo)), 0.0f, 1.0f);
    if (value > 1.0 && value <= 100.0)
        return std::clamp(float(value / 100.0), 0.0f, 1.0f);
    if (value > 100.0 && value <= 2000.0)
        return std::clamp(float((value - 140.0) / 380.0), 0.0f, 1.0f);
    return std::clamp(float(value), 0.0f, 1.0f);
}

enum class ParamSlot { None, Gain, Tone, Sub, Delay, Warmth };

ParamSlot classifyParam(const String& hint) {
    if (matchesAny(hint, {"sub", "bass", "low", "body", "weight", "octave", "thick", "bottom", "rumble"}))
        return ParamSlot::Sub;
    if (matchesAny(hint, {"warm", "drive", "sat", "color", "colour", "analog", "grit", "tube", "tape",
                          "harmonic", "character", "texture", "glow", "overdrive", "fuzz"}))
        return ParamSlot::Warmth;
    if (matchesAny(hint, {"delay", "ambien", "space", "reverb", "echo", "room", "width", "chorus",
                          "air", "tail", "decay", "feedback", "bloom", "shimmer", "detune", "spread", "lush", "hall"}))
        return ParamSlot::Delay;
    if (matchesAny(hint, {"tone", "freq", "pitch", "cutoff", "bright", "filter", "presence",
                          "clarity", "sparkle", "treble", "high", "resonance"}))
        return ParamSlot::Tone;
    if (matchesAny(hint, {"gain", "vol", "amp", "master", "loud"}))
        return ParamSlot::Gain;
    if (matchesAny(hint, {"wet", "mix", "depth", "size", "time", "mod"}))
        return ParamSlot::Delay;
    if (matchesAny(hint, {"level", "output"}))
        return ParamSlot::Gain;
    return ParamSlot::None;
}

bool applyNamedParam(MorphSynth& synth, const String& hint, float norm) {
    norm = std::clamp(norm, 0.0f, 1.0f);
    switch (classifyParam(hint)) {
        case ParamSlot::Gain:   synth.gain.store(norm, std::memory_order_relaxed); return true;
        case ParamSlot::Tone:   synth.tone.store(norm, std::memory_order_relaxed); return true;
        case ParamSlot::Sub:    synth.subMix.store(norm, std::memory_order_relaxed); return true;
        case ParamSlot::Delay:  synth.delayMix.store(norm, std::memory_order_relaxed); return true;
        case ParamSlot::Warmth: synth.warmthAmount.store(norm, std::memory_order_relaxed); return true;
        case ParamSlot::None:   return false;
    }
    return false;
}

struct ControlMeta {
    String hint;
    double lo = 0.0, hi = 1.0;
    bool hasRange = false;
};

void collectControlMeta(const openui::UiNode& node, std::unordered_map<String, ControlMeta>& meta) {
    if (node.type == "Knob" || node.type == "Slider" || node.type == "Toggle") {
        const auto name = node.getStringProp("name");
        const auto label = node.getStringProp("label");
        const auto* binding = node.getBinding("value");
        if (!binding && node.type == "Toggle")
            binding = node.getBinding("checked");
        const auto target = binding ? binding->target : String{};
        double lo = node.getDoubleProp("min", 0.0), hi = node.getDoubleProp("max", 1.0);
        const bool validRange = (node.type == "Knob" || node.type == "Slider")
                                && lo < hi && std::isfinite(hi - lo);
        const ControlMeta entry {name + " " + label + " " + target, validRange ? lo : 0.0, validRange ? hi : 1.0, validRange};
        if (target.isNotEmpty())
            meta[target] = entry;
        if (name.isNotEmpty()) {
            meta[name] = entry;
            meta["$" + name] = entry;
        }
    }
    for (const auto& child : node.children)
        collectControlMeta(child, meta);
}

void syncStateObject(MorphSynth& synth, const var& state, const std::unordered_map<String, ControlMeta>& meta,
                     bool syncAllParams, bool& sawWarmthBool, bool& sawWarmthNumeric) {
    auto* obj = state.getDynamicObject();
    if (!obj)
        return;
    for (const auto& entry : obj->getProperties()) {
        const auto key = entry.name.toString();
        auto val = entry.value;
        if (auto* wrapped = val.getDynamicObject()) {
            if (wrapped->hasProperty("value")) {
                val = wrapped->getProperty("value");
            } else {
                // Nested form state container (e.g. Form("synth", ...))
                syncStateObject(synth, val, meta, syncAllParams, sawWarmthBool, sawWarmthNumeric);
                continue;
            }
        }
        const auto it = meta.find(key);
        const String hint = it != meta.end() ? (key + " " + it->second.hint) : key;
        if (val.isBool()) {
            const bool flag = static_cast<bool>(val);
            const auto slot = classifyParam(hint);
            if (slot == ParamSlot::Warmth) {
                synth.warmth.store(flag, std::memory_order_relaxed);
                sawWarmthBool = true;
            } else if (syncAllParams && slot == ParamSlot::Sub) {
                synth.subMix.store(flag ? 0.65f : 0.0f, std::memory_order_relaxed);
            } else if (syncAllParams && slot == ParamSlot::Delay) {
                synth.delayMix.store(flag ? 0.50f : 0.0f, std::memory_order_relaxed);
            }
            continue;
        }
        if (syncAllParams && (val.isInt() || val.isInt64() || val.isDouble())) {
            const float norm = it != meta.end()
                ? normalizeRange(static_cast<double>(val), it->second.lo, it->second.hi, it->second.hasRange)
                : normalizeRange(static_cast<double>(val));
            if (classifyParam(hint) == ParamSlot::Warmth)
                sawWarmthNumeric = true;
            applyNamedParam(synth, hint, norm);
        }
    }
}

void syncFrameToSynth(MorphSynth& synth, const openui::Snapshot& frame, bool syncAllParams) {
    std::unordered_map<String, ControlMeta> meta;
    if (frame.root)
        collectControlMeta(*frame.root, meta);
    bool sawWarmthBool = false, sawWarmthNumeric = false;
    syncStateObject(synth, frame.state, meta, syncAllParams, sawWarmthBool, sawWarmthNumeric);
    if (!sawWarmthBool && frame.state.hasProperty("$warmth"))
        synth.warmth.store(bool(frame.state["$warmth"]), std::memory_order_relaxed);
    if (syncAllParams && !sawWarmthNumeric)
        synth.warmthAmount.store(0.0f, std::memory_order_relaxed);
}

class Knob final : public openui::ComponentAdapter, public juce::Slider {
    MorphSynth& synth;
    const uint64_t token;
    openui::RenderContext context;
    String name, target, unit;
    bool dragging = false;
    bool syncing = false;

    void publish() {
        const auto norm = std::clamp(float(valueToProportionOfLength(getValue())), 0.0f, 1.0f);
        applyNamedParam(synth, name + " " + target + " " + getName(), norm);
    }

public:
    Knob(MorphSynth& engine, uint64_t instance, std::function<void()> startStream)
        : Slider(RotaryVerticalDrag, NoTextBox), synth(engine), token(instance) {
        setScrollWheelEnabled(false);
        setMouseDragSensitivity(200);
        onDragStart = [this, startStream] {
            dragging = true;
            repaint();
            if (name == "gain" && context.isLive(token))
                startStream();
        };
        onDragEnd = [this] {
            dragging = false;
            repaint();
        };
        onValueChange = [this] {
            if (syncing || !context.isLive(token))
                return;
            publish();
            const auto ctx = context;
            const auto binding = target;
            if (binding.isNotEmpty())
                ctx.writeState(binding, getValue());
            else
                ctx.setField(ctx.activeFormName, "Knob", name, getValue());
        };
    }

    juce::Component& component() override { return *this; }
    int preferredHeight(int) const override { return panelHeight(*this); }

    void update(const openui::UiNode& node, const openui::RenderContext& ctx) override {
        context = ctx;
        name = node.getStringProp("name");
        setName(node.getStringProp("label", name));
        unit = node.getStringProp("unit");
        const auto* binding = node.getBinding("value");
        target = binding ? binding->target : String{};
        if (isMouseButtonDown() || dragging)
            return;

        double lo = node.getDoubleProp("min", 0), hi = node.getDoubleProp("max", 1);
        if (!(lo < hi) || !std::isfinite(hi - lo)) {
            lo = 0;
            hi = 1;
        }
        const juce::ScopedValueSetter<bool> guard(syncing, true);
        if (lo != getMinimum() || hi != getMaximum())
            setRange(lo, hi);
        const double v = binding ? double(binding->value) : node.getDoubleProp("value", lo);
        setValue(std::isfinite(v) ? v : lo, juce::dontSendNotification);
        publish(); // @Set の反映も同じメッセージスレッド内で完了する。
        repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto& t = context.theme;
        const auto centre = getLocalBounds().getCentre().toFloat();
        const auto radius = std::min(getHeight() * 0.5f - 30.0f, getWidth() * 0.5f - 12.0f);
        if (radius < 8)
            return;
        const float begin = -2.38f, end = 2.38f;
        const float angle = begin + (end - begin) * float(valueToProportionOfLength(getValue()));
        const auto ring = [&](float stop, float width, juce::Colour colour) {
            juce::Path arc;
            arc.addCentredArc(centre.x, centre.y, radius, radius, 0, begin, stop, true);
            g.setColour(colour);
            g.strokePath(arc, juce::PathStrokeType(width, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        };
        for (int i = 0; i <= 20; ++i) {
            const float a = begin + i * (end - begin) / 20;
            g.setColour(a <= angle ? t.accent : t.textMuted.withAlpha(0.5f));
            g.drawLine({centre.getPointOnCircumference(radius + 6, a),
                        centre.getPointOnCircumference(radius + (i % 5 ? 8 : 11), a)}, 1.2f);
        }
        ring(end, 6, t.background);
        if (dragging || hasKeyboardFocus(false))
            ring(angle, 12, t.accent.withAlpha(0.22f));
        ring(angle, 4.5f, t.accent);
        const auto face = juce::Rectangle<float>(2 * radius, 2 * radius).withCentre(centre).reduced(7);
        g.setGradientFill(juce::ColourGradient(dragging ? t.border.brighter(0.24f) : t.border,
                                              face.getCentreX(), face.getY(), t.background,
                                              face.getCentreX(), face.getBottom(), false));
        g.fillEllipse(face);
        g.setColour(dragging ? t.accent : t.border);
        g.drawEllipse(face, 1.3f);
        g.setColour(t.accent);
        g.drawLine({centre.getPointOnCircumference(radius * 0.40f, angle),
                    centre.getPointOnCircumference(radius - 10, angle)}, 3.0f);

        const float prop = std::clamp(float(valueToProportionOfLength(getValue())), 0.0f, 1.0f);
        String value(getValue(), 2);
        if (unit == "%") value = String(juce::roundToInt(prop * 100.0f)) + "%";
        else if (unit == "Hz") value = String(juce::roundToInt(getMaximum() > 20.0 ? getValue() : MorphSynth::frequency(prop))) + " Hz";
        else value += unit;
        text(g, getLocalBounds().removeFromTop(22), getName(), t.textPrimary, 16, juce::Justification::centred);
        text(g, getLocalBounds().removeFromBottom(26), value, t.accent, 19, juce::Justification::centred, true);
    }
};

class Monitor : public openui::ComponentAdapter, public juce::Component, private juce::Timer {
public:
    explicit Monitor(MorphSynth& engine) : synth(engine) {}
    juce::Component& component() override { return *this; }
    int preferredHeight(int) const override { return panelHeight(*this); }

    void update(const openui::UiNode& node, const openui::RenderContext& ctx) override {
        theme = ctx.theme;
        setName(node.getStringProp("title", node.type));
        repaint();
    }

    void visibilityChanged() override {
        if (isVisible()) startTimerHz(30);
        else stopTimer(); // reset() で切り離された旧スコープは読み取らない。
    }

protected:
    MorphSynth& synth;
    openui::Theme theme;

    Bounds panel(juce::Graphics& g, const String& caption) {
        const auto box = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(theme.surface);
        g.fillRoundedRectangle(box, theme.cornerRadius);
        g.setColour(theme.border);
        g.drawRoundedRectangle(box, theme.cornerRadius, 1);
        const bool compact = getHeight() < 148;
        auto area = getLocalBounds().reduced(16, compact ? 8 : 14);
        auto heading = area.removeFromTop(compact ? 20 : 24);
        text(g, heading.removeFromRight(86), caption, theme.textMuted, 13, juce::Justification::centredRight, true);
        text(g, heading, getName(), theme.textPrimary, 17);
        area.removeFromTop(compact ? 4 : 10);
        return area;
    }
};

class WaveformScope final : public Monitor {
    Samples trace {};

public:
    using Monitor::Monitor;

    void timerCallback() override {
        if (synth.scope.read(trace))
            repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto plot = panel(g, "PRE-MUTE").toFloat();
        g.setColour(theme.background);
        g.fillRoundedRectangle(plot, 4);
        for (int i = 1; i < 12; ++i) {
            g.setColour(theme.border.withAlpha(i == 6 ? 0.9f : 0.45f));
            const auto x = plot.getX() + plot.getWidth() * i / 12;
            g.drawLine(x, plot.getY(), x, plot.getBottom());
        }
        for (int i = 1; i < 6; ++i) {
            g.setColour(theme.border.withAlpha(i == 3 ? 1.0f : 0.45f));
            const auto y = plot.getY() + plot.getHeight() * i / 6;
            g.drawLine(plot.getX(), y, plot.getRight(), y);
        }
        juce::Path path;
        for (size_t i = 0; i < trace.size(); ++i) {
            const float x = plot.getX() + 2 + (plot.getWidth() - 4) * i / (trace.size() - 1);
            const float y = plot.getCentreY() - trace[i] * (plot.getHeight() - 6) / 0.11f;
            if (i == 0) path.startNewSubPath(x, y);
            else path.lineTo(x, y);
        }
        g.setColour(theme.accent.withAlpha(0.16f));
        g.strokePath(path, juce::PathStrokeType(7, juce::PathStrokeType::curved));
        g.setColour(theme.accent);
        g.strokePath(path, juce::PathStrokeType(2, juce::PathStrokeType::curved));
    }
};

class LevelMeter final : public Monitor {
    float left = 0, right = 0, rms = 0;

    void timerCallback() override {
        left = synth.peakL.load();
        right = synth.peakR.load();
        rms = synth.rms.load();
        repaint();
    }

    static float db(float sample) {
        return 20 * std::log10(std::max(sample, 0.000001f));
    }

public:
    using Monitor::Monitor;

    void paint(juce::Graphics& g) override {
        auto area = panel(g, "dBFS");
        const int rowHeight = (area.getHeight() - 38) / 2;
        const auto bar = [&](String channel, float peak) {
            auto row = area.removeFromTop(rowHeight);
            text(g, row.removeFromLeft(20), channel, theme.textPrimary, 15);
            const auto step = float(row.getWidth()) / 40;
            const float decibels = db(peak);
            for (int i = 0; i < 40; ++i) {
                const float threshold = -60 + 1.5f * i;
                const auto lit = threshold >= -6 ? theme.danger : threshold >= -12 ? theme.warning : theme.accent;
                g.setColour(decibels > threshold ? lit : theme.border);
                g.fillRoundedRectangle(row.getX() + i * step, row.getY() + 3.0f, step - 2, rowHeight - 6.0f, 1.5f);
            }
        };
        bar("L", left);
        bar("R", right);
        auto scale = area.removeFromTop(18).withTrimmedLeft(20);
        for (int i = 0; i <= 5; ++i) {
            const int x = scale.getX() + (scale.getWidth() - 2) * i / 5;
            text(g, {x - 14, scale.getY(), 28, 18}, String(-60 + i * 12),
                 theme.textMuted, 12.5f, juce::Justification::centred, true);
        }
        text(g, area, "RMS", theme.textMuted, 13, juce::Justification::centredLeft, true);
        text(g, area, rms > 0 ? String(db(rms), 1) + " dBFS" : "-inf dBFS",
             theme.accent, 16, juce::Justification::centredRight, true);
    }
};

String librarySpec() {
    auto spec = juce::JSON::parse(openui::defaultLibrarySpecJson());
    const auto defs = spec["schema"]["$defs"];
    const auto add = [&](const String& type, const String& signature, const var& schema) {
        var ref(new juce::DynamicObject());
        ref.getDynamicObject()->setProperty("$ref", "#/$defs/" + type);
        spec["schema"]["properties"].getDynamicObject()->setProperty(type, ref);
        defs["Children"]["items"]["anyOf"].getArray()->add(ref);
        defs.getDynamicObject()->setProperty(type, schema);
        var component(new juce::DynamicObject());
        component.getDynamicObject()->setProperty("signature", type + signature);
        spec["components"].getDynamicObject()->setProperty(type, component);
    };
    auto knob = defs["Slider"].clone();
    knob["properties"].getDynamicObject()->removeProperty("step");
    add("Knob", "(name: string, label?: string, value?: $binding<number>, min?: number, max?: number, unit?: string)", knob);
    for (const auto* type : {"WaveformScope", "LevelMeter"})
        add(type, "(title?: string)", juce::JSON::parse(R"({"type":"object","properties":{"title":{"type":"string"}}})"));
    return juce::JSON::toString(spec, true);
}

openui::ComponentRegistry registry(MorphSynth& synth, std::function<void()> onDrag) {
    auto result = openui::ComponentRegistry::createDefault();
    result.registerComponent("Knob", [&synth, onDrag](const auto& node, uint64_t token, const auto& ctx) {
        auto adapter = std::make_unique<Knob>(synth, token, onDrag);
        adapter->update(node, ctx);
        return adapter;
    });
    const auto monitor = [&](const String& type, auto factory) {
        result.registerComponent(type, [factory](const auto& node, uint64_t, const auto& ctx) {
            auto adapter = factory();
            adapter->update(node, ctx);
            return adapter;
        });
    };
    monitor("WaveformScope", [&synth] { return std::make_unique<WaveformScope>(synth); });
    monitor("LevelMeter", [&synth] { return std::make_unique<LevelMeter>(synth); });
    return result;
}

constexpr const char* chunks[] {
    u8R"oui(root = Stack([header, monitors, rack, fxCard], "vertical", 12)
header = Header("OpenUI for JUCE — Native C++ Renderer", "The interface changes. The music never stops.")
monitors = Row([scope, meter])
scope = WaveformScope("Waveform")
meter = LevelMeter("Stereo output")

$gain = 0.30
$tone = 0.55
$sub = 0.0
$delay = 0.0
$warmth = false

rack = Card([controls], "Live Synth Rack")
controls = Row([gainKnob, toneKnob, subKnob, delayKnob])
gainKnob = Knob("gain", "Gain", $gain, 0, 1, "%")
)oui",
    R"oui(
toneKnob = Knob("tone", "Tone", $tone, 0, 1, "Hz")
)oui",
    R"oui(
subKnob = Knob("sub", "Sub", $sub, 0, 1, "%")
delayKnob = Knob("delay", "Delay", $delay, 0, 1, "%")

fxCard = Card([warmth, presets], "Effects & Presets")
warmth = Toggle("warmth", "Analog Warmth", $warmth)
presets = Row([pad, lead, reset, describe])
pad = Button("Warm Pad", Action([@Set($gain, 0.48), @Set($tone, 0.24), @Set($sub, 0.68), @Set($delay, 0.42), @Set($warmth, true)]))
lead = Button("Bright Lead", Action([@Set($gain, 0.62), @Set($tone, 0.88), @Set($sub, 0.12), @Set($delay, 0.19), @Set($warmth, false)]), "secondary")
reset = Button("Reset", Action([@Set($gain, 0.30), @Set($tone, 0.55), @Set($sub, 0), @Set($delay, 0), @Set($warmth, false)]), "secondary")
describe = Button("Describe Patch", @ToAssistant("Gain " + $gain + " / Tone " + $tone + " / Sub " + $sub + " / Delay " + $delay + " / Warmth " + $warmth), "secondary")
)oui"
};

struct FocusEditor : juce::TextEditor {
    void mouseDown(const juce::MouseEvent& e) override {
        if (!hasKeyboardFocus(true))
            grabKeyboardFocus();
        juce::TextEditor::mouseDown(e);
    }
};

struct PromptPreset {
    const char* label;
    const char* prompt;
};

constexpr PromptPreset morphPrompts[] {
    {"Dreamy Pad",  "Create a dreamy ambient pad controller with warm tone, sub, and ambience controls"},
    {"Deep Sub",    "Build a deep warm sub-bass synth with analog warmth, sub, and punchy presets"},
    {"Bright Lead", "Create a bright shimmering lead synth with crisp tone, delay, and 3 presets"},
    {"Compact",     "Simplify the rack to a compact Gain, Tone, and Analog Warmth layout"}
};

struct Morph final : juce::Component, private juce::Timer {
    AudioOutput audio;
    openui::RendererComponent renderer;
    const openui::Theme& theme = renderer.theme();
    openui::LlmStreamClient llm;
    juce::TextButton step {"Stream Next"}, automatic {"Auto Stream"}, replay {"Replay"}, mute {"Mute"}, generate {"Generate (LLM)"};
    std::array<juce::TextButton, std::size(morphPrompts)> promptChips;
    FocusEditor promptInput;
    juce::TextEditor source;
    Bounds top, llmBar, code, telemetry;
    juce::Component::SafePointer<juce::Component> initialGain;
    openui::RenderMetrics lastPush;
    String hostMessage;
    bool liveLlmMode = false;
    bool llmGotContent = false;
    bool llmPatchActive = false;
    int llmThinkingChunks = 0;
    int baselineXRuns = -1;
    size_t stage = 0;
    double due = 0;

    Morph(bool simulate, bool hasDisplay)
        : audio(simulate, hasDisplay), renderer(librarySpec(), registry(audio.synth, [this] {
            if (stage == 1 && !due && !isLiveLlmActive())
                schedule();
        })) {
        for (auto* button : {&step, &automatic, &replay, &mute, &generate}) {
            addAndMakeVisible(button);
            button->setColour(juce::TextButton::buttonColourId, theme.surfaceRaised);
            button->setColour(juce::TextButton::textColourOffId, theme.textPrimary);
            button->setColour(juce::ComboBox::outlineColourId, theme.border);
        }
        generate.setColour(juce::TextButton::textColourOffId, theme.accent);
        for (size_t i = 0; i < promptChips.size(); ++i) {
            auto& chip = promptChips[i];
            chip.setButtonText(morphPrompts[i].label);
            chip.setColour(juce::TextButton::buttonColourId, theme.background);
            chip.setColour(juce::TextButton::textColourOffId, theme.textMuted);
            chip.setColour(juce::ComboBox::outlineColourId, theme.border);
            chip.onClick = [this, i] {
                promptInput.setText(morphPrompts[i].prompt, false);
                promptInput.grabKeyboardFocus();
            };
            addAndMakeVisible(chip);
        }
        addAndMakeVisible(promptInput);
        promptInput.setFont(juce::FontOptions(14.0f));
        promptInput.setColour(juce::TextEditor::backgroundColourId, theme.background);
        promptInput.setColour(juce::TextEditor::textColourId, theme.textPrimary);
        promptInput.setColour(juce::TextEditor::outlineColourId, theme.border);
        promptInput.setColour(juce::TextEditor::focusedOutlineColourId, theme.accent);
        promptInput.setText("Make this sound warmer and give me controls to adjust the ambience", false);
        promptInput.setTextToShowWhenEmpty("Prompt an OpenAI-compatible LLM to morph this synth UI live...", theme.textMuted);
        promptInput.onReturnKey = [this] { startLiveLlm(); };
        generate.onClick = [this] {
            if (llm.isStreaming()) {
                cancelActiveLlm();
                generate.setButtonText("Generate (LLM)");
                hostMessage = "Live LLM stopped. Existing UI & audio preserved.";
                repaint();
            } else {
                startLiveLlm();
            }
        };
        step.setColour(juce::TextButton::buttonColourId, theme.accent);
        step.setColour(juce::TextButton::textColourOffId, theme.accentText);
        step.onClick = [this] {
            if (isLiveLlmActive())
                return;
            due = 0;
            pushNext();
        };
        automatic.onClick = [this] {
            if (isLiveLlmActive())
                return;
            if (due) {
                due = 0;
                automatic.setButtonText("Auto Stream");
            } else {
                schedule();
            }
            repaint(code);
        };
        replay.onClick = [this] {
            cancelActiveLlm();
            liveLlmMode = false;
            generate.setButtonText("Generate (LLM)");
            due = 0;
            stage = 0;
            hostMessage.clear();
            renderer.reset();
            source.clear();
            pushNext();
        };
        mute.onClick = [this] {
            const bool silent = !audio.synth.muted.load();
            audio.synth.muted.store(silent);
            mute.setButtonText(silent ? "Unmute" : "Mute");
            mute.setColour(juce::TextButton::textColourOffId, silent ? theme.warning : theme.textPrimary);
        };

        addAndMakeVisible(source);
        source.setMultiLine(true, true);
        source.setReadOnly(true);
        source.setCaretVisible(false);
        source.setFont(mono(13.5f));
        source.setColour(juce::TextEditor::backgroundColourId, theme.surface);
        source.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        source.setColour(juce::TextEditor::focusedOutlineColourId, theme.border);
        source.setColour(juce::TextEditor::highlightColourId, theme.border);
        addAndMakeVisible(renderer);
        renderer.theme().cardPadding = 12;
        renderer.theme().defaultGap = 8;
        renderer.onRenderComplete = [this](const auto&, const openui::Snapshot& frame) {
            if (!frame.ok || (!frame.streaming && !frame.problems.empty())) {
                hostMessage = frame.ok ? frame.problems.front().message : frame.error;
                repaint(code);
                return;
            }
            if (!frame.root)
                return;
            // In Live LLM mode (or initial Replay), sync all reactive $state / form
            // parameters (including built-in Sliders and Toggles) directly into DSP.
            syncFrameToSynth(audio.synth, frame, liveLlmMode || stage == 1);
            if (!liveLlmMode && stage == 1)
                audio.synth.warmthAmount.store(0.0f, std::memory_order_relaxed);
        };
        renderer.onHostEvent = [this](const openui::HostEvent& event) {
            hostMessage = event.kind + "\n" + event.message;
            repaint(code);
        };
        setSize(1220, 820);
        pushNext();
        startTimerHz(30);
    }

    ~Morph() override {
        cancelActiveLlm();
        stopTimer();
    }

    bool isLiveLlmActive() const {
        return liveLlmMode || llm.isStreaming() || llmPatchActive;
    }

    void cancelActiveLlm() {
        llm.cancel();
        if (llmPatchActive) {
            llmPatchActive = false;
            renderer.cancelPatchStream();
        }
    }

    void enterLiveLlmMode() {
        due = 0;
        cancelActiveLlm();
        liveLlmMode = true;
        step.setEnabled(false);
        automatic.setEnabled(false);
        automatic.setButtonText("Auto Stream");
        llmGotContent = false;
        llmThinkingChunks = 0;
    }

    void startLiveLlm() {
        auto config = openui::LlmConfig::fromEnvironment();
        const bool defaultOpenAi = config.baseUrl.containsIgnoreCase("api.openai.com");
        if (config.apiKey.isEmpty() && defaultOpenAi) {
            hostMessage = "Set OPENAI_API_KEY (or OPENAI_BASE_URL for Ollama) to stream live LLM UI.";
            repaint(code);
            return;
        }
        const auto userPrompt = promptInput.getText().trim();
        if (userPrompt.isEmpty())
            return;
        const bool wasLive = liveLlmMode;
        const double previousDue = due;
        const bool stepWasEnabled = step.isEnabled();
        const bool automaticWasEnabled = automatic.isEnabled();
        const auto previousAutoText = automatic.getButtonText();
        const bool previousGotContent = llmGotContent;
        const int previousThinkingChunks = llmThinkingChunks;
        enterLiveLlmMode();
        const auto existingSource = renderer.currentSource();
        hostMessage = "Connecting to " + config.model + " (existing UI & audio stay live)...";
        // Stream an incremental OpenUI patch onto the live session so existing widgets
        // (including any knob being actively dragged) and audio keep running untouched.
        String domain =
            "You are patching a LIVE JUCE audio synthesizer UI in place. Use ONLY the exact component signatures listed above "
            "(never pass CSS/Tailwind class strings or extra arguments). Output ONLY the OpenUI Lang statements to add or update "
            "(incremental patch). PRESERVE existing statement names (root, header, monitors, scope, meter, rack, controls, gainKnob, "
            "toneKnob, subKnob, delayKnob, fxCard) when modifying containers so live widgets and active user drags are never destroyed. "
            "CRITICAL: Every identifier you reference in controls = Row([...]) or any container MUST be explicitly defined—either already "
            "defined in the live program below OR newly defined in your output (never leave unresolved references!). "
            "Keep the UI compact (no long explanatory Text blocks) so WaveformScope, LevelMeter, all Knobs, Toggle, and preset Buttons "
            "fit cleanly in a single desktop window without vertical clipping. "
            "Prefer the five MorphSynth DSP parameter names: gain (output level), tone (oscillator pitch/brightness), "
            "sub (sub-octave mix), delay (stereo feedback delay mix), and warmth (soft-clip saturation drive and toggle). "
            "Morph checks the name, label, and binding for keyword substrings in priority order "
            "(sub, warmth, delay, tone, gain, then fallback keywords), so Warm Reverb can match warmth before delay. "
            "Use Knob (0..1 range) or Slider bound to $vars, Toggle for warmth, and Button with @Set(...) for presets. "
            "Choose sensible values matching the user's request.";
        const auto& snapBefore = renderer.lastSnapshot();
        if (!snapBefore.unresolved.empty()) {
            juce::StringArray missing;
            for (const auto& u : snapBefore.unresolved)
                missing.add(u);
            domain << "\nNOTE: These forward references are NOT yet defined in the current partial program and MUST be defined if referenced: "
                   << missing.joinIntoString(", ");
        }
        if (existingSource.isNotEmpty())
            domain << "\nCurrent live OpenUI Lang program:\n" << existingSource;
        config.systemPrompt = openui::buildOpenUiSystemPrompt(librarySpec(), domain);
        generate.setButtonText("Stop LLM");
        const bool started = llm.start(config, userPrompt, {
            [this](const String& batch) {
                if (!llmGotContent) {
                    llmGotContent = true;
                    llmPatchActive = true;
                    hostMessage = "Patching live UI incrementally (existing knobs & audio preserved)...";
                    source.applyColourToAllText(theme.textPrimary);
                    source.setColour(juce::TextEditor::textColourId, theme.accent);
                    source.moveCaretToEnd();
                    source.insertTextAtCaret("\n// Live LLM incremental patch\n");
                }
                renderer.pushPatchChunk(batch, false);
                lastPush = renderer.lastMetrics();
                if (initialGain == nullptr)
                    initialGain = find("gainKnob");
                source.setColour(juce::TextEditor::textColourId, theme.accent);
                source.moveCaretToEnd();
                source.insertTextAtCaret(batch);
                source.moveCaretToEnd();
                repaint();
            },
            [this] {
                if (llmGotContent) {
                    llmPatchActive = false;
                    const auto finalSnap = renderer.pushPatchChunk({}, true);
                    lastPush = renderer.lastMetrics();
                    if (!finalSnap.ok) {
                        hostMessage = "Live LLM patch rejected (previous UI restored): " + finalSnap.error;
                    } else if (!finalSnap.unresolved.empty()) {
                        juce::StringArray missing;
                        for (const auto& u : finalSnap.unresolved)
                            missing.add(u);
                        hostMessage = "Live LLM warning — missing definitions: " + missing.joinIntoString(", ");
                    } else if (!finalSnap.problems.empty()) {
                        hostMessage = "Live LLM patch applied with " + String(finalSnap.problems.size())
                                    + " warning(s): " + finalSnap.problems.front().message;
                    } else {
                        hostMessage = sameGain()
                            ? "Live LLM patch applied. Gain pointer & audio preserved."
                            : "Live LLM UI ready. Audio never stopped.";
                    }
                } else {
                    if (llmPatchActive) {
                        llmPatchActive = false;
                        renderer.cancelPatchStream();
                    }
                    hostMessage = "LLM finished without OpenUI content.";
                }
                generate.setButtonText("Generate (LLM)");
                repaint();
            },
            [this](const String& err) {
                if (llmPatchActive) {
                    llmPatchActive = false;
                    renderer.cancelPatchStream();
                }
                generate.setButtonText("Generate (LLM)");
                hostMessage = "LLM error (previous UI restored): " + err;
                repaint();
            },
            [this](const String&) {
                if (llmGotContent)
                    return;
                ++llmThinkingChunks;
                if (llmThinkingChunks == 1 || llmThinkingChunks % 15 == 0) {
                    hostMessage = "Thinking... (" + String(llmThinkingChunks)
                                + " reasoning chunks, UI & audio stay live)";
                    repaint(code);
                }
            },
            openui::messageThreadDispatcher()
        });
        if (!started) {
            liveLlmMode = wasLive;
            due = previousDue;
            step.setEnabled(stepWasEnabled);
            automatic.setEnabled(automaticWasEnabled);
            automatic.setButtonText(previousAutoText);
            llmGotContent = previousGotContent;
            llmThinkingChunks = previousThinkingChunks;
            generate.setButtonText("Generate (LLM)");
            hostMessage = "Could not start LLM stream.";
        }
        repaint();
    }

    juce::Component* find(const String& name) const {
        auto* adapter = renderer.findAdapterById("stmt:" + name);
        return adapter ? &adapter->component() : nullptr;
    }

    bool sameGain() const {
        return initialGain != nullptr && initialGain.getComponent() == find("gainKnob");
    }

    void schedule() {
        if (isLiveLlmActive())
            return;
        due = juce::Time::getMillisecondCounterHiRes() + (stage == 1 ? 600 : 800);
        automatic.setButtonText("Pause");
        repaint(code);
    }

    void pushNext() {
        if (isLiveLlmActive() || stage == std::size(chunks))
            return;
        const auto chunk = String::fromUTF8(chunks[stage++]);
        const bool final = stage == std::size(chunks);
        renderer.pushChunk(chunk, final);
        lastPush = renderer.lastMetrics();
        if (stage == 1)
            initialGain = find("gainKnob");
        source.applyColourToAllText(theme.textPrimary);
        source.setColour(juce::TextEditor::textColourId, theme.accent);
        source.moveCaretToEnd();
        source.insertTextAtCaret(chunk);
        source.moveCaretToEnd();
        step.setEnabled(!final);
        automatic.setEnabled(!final);
        if (due && !final) {
            schedule();
        } else {
            due = 0;
            automatic.setButtonText("Auto Stream");
        }
        repaint();
    }

    void timerCallback() override {
        if (audio.manager && baselineXRuns < 0 && audio.synth.blocks.load(std::memory_order_relaxed) >= 16)
            baselineXRuns = audio.manager->getXRunCount();
        if (due && !isLiveLlmActive() && juce::Time::getMillisecondCounterHiRes() >= due)
            pushNext();
        repaint(telemetry);
    }

    void resized() override {
        auto area = getLocalBounds();
        const bool compact = getHeight() < 780;
        top = area.removeFromTop(compact ? 56 : 66);
        auto controls = top.reduced(22, compact ? 11 : 16);
        for (auto* button : {&mute, &replay, &automatic, &step}) {
            button->setBounds(controls.removeFromRight(button == &mute || button == &replay ? 82 : 116));
            controls.removeFromRight(9);
        }
        llmBar = area.removeFromTop(compact ? 68 : 74);
        auto llmInner = llmBar.reduced(22, 6);
        auto promptRow = llmInner.removeFromTop(compact ? 30 : 32);
        generate.setBounds(promptRow.removeFromRight(138));
        promptRow.removeFromRight(10);
        promptRow.removeFromLeft(78);
        promptInput.setBounds(promptRow);
        llmInner.removeFromTop(5);
        auto chipRow = llmInner.withTrimmedLeft(78);
        for (auto& chip : promptChips) {
            const int w = juce::jlimit(76, 112, chip.getButtonText().length() * 8 + 22);
            chip.setBounds(chipRow.removeFromLeft(w).withHeight(22));
            chipRow.removeFromLeft(6);
        }
        telemetry = area.removeFromBottom(compact ? 56 : 64);
        area.reduce(22, compact ? 8 : 16);
        code = area.removeFromLeft(juce::roundToInt((area.getWidth() - 22) * 0.32));
        source.setBounds(code.reduced(12, 0).withTrimmedTop(52).withTrimmedBottom(80));
        renderer.setBounds(area.withTrimmedLeft(22));
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(theme.background);
        g.setColour(theme.surface);
        g.fillRect(top);
        g.fillRect(llmBar);
        g.fillRect(telemetry);
        g.fillRoundedRectangle(code.toFloat(), theme.cornerRadius);
        g.setColour(theme.border);
        g.drawHorizontalLine(top.getBottom() - 1, 0, float(getWidth()));
        g.drawHorizontalLine(llmBar.getBottom() - 1, 0, float(getWidth()));
        g.drawHorizontalLine(telemetry.getY(), 0, float(getWidth()));
        text(g, llmBar.reduced(22, 6).removeFromTop(32).removeFromLeft(74), "LIVE LLM", theme.accent, 13, juce::Justification::centredLeft, true);
        text(g, llmBar.reduced(22, 6).removeFromBottom(24).removeFromLeft(74), "PROMPTS", theme.textMuted, 11.5f, juce::Justification::centredLeft, true);
        g.drawRoundedRectangle(code.toFloat().reduced(0.5f), theme.cornerRadius, 1);
        g.drawHorizontalLine(code.getY() + 42, float(code.getX()), float(code.getRight()));
        g.drawHorizontalLine(code.getBottom() - 70, float(code.getX()), float(code.getRight()));

        auto title = top.reduced(22, 0);
        g.setColour(theme.accent);
        for (int h : {8, 18, 30, 14, 22, 10})
            g.fillRoundedRectangle(title.removeFromLeft(5).withSizeKeepingCentre(3, h).toFloat(), 1.5f);
        title.removeFromLeft(12);
        text(g, title.removeFromLeft(107), "MORPH", theme.textPrimary, 26);
        const auto colour = audio.manager ? theme.accent : theme.warning;
        auto badge = title.removeFromLeft(158).withSizeKeepingCentre(158, 28);
        g.setColour(colour.withAlpha(0.11f));
        g.fillRoundedRectangle(badge.toFloat(), 5);
        text(g, badge, audio.manager ? "DEVICE AUDIO" : "SIMULATED AUDIO",
             colour, 14, juce::Justification::centred, true);
        if (audio.fallback)
            text(g, title.withTrimmedLeft(12), "Device unavailable", colour, 14);

        auto line = code.reduced(16, 0).removeFromTop(42);
        text(g, line.removeFromRight(140),
             liveLlmMode ? (llm.isStreaming()
                                ? (llmGotContent ? "LIVE STREAM"
                                                 : (llmThinkingChunks > 0 ? "THINKING..." : "CONNECTING..."))
                                : "LIVE LLM")
                         : "CHUNK " + String(int(stage)) + " / 3",
             theme.accent, 13, juce::Justification::centredRight, true);
        text(g, line, "OpenUI Lang", theme.textPrimary, 17);
        auto info = code.reduced(16, 0).removeFromBottom(70);
        if (hostMessage.isNotEmpty()) {
            g.setFont(mono(13));
            g.setColour(theme.accent);
            g.drawFittedText(hostMessage, info, juce::Justification::centredLeft, 4);
        } else {
            const String hint = due ? "Streaming..." : stage == 1 ? "Drag Gain to grow the rack."
                                : stage == 2 ? "Stream Next adds effects and presets."
                                             : "Try a preset or describe this patch.";
            text(g, info, hint, theme.textPrimary, 15);
        }

        auto stats = telemetry.reduced(22, (telemetry.getHeight() - 46) / 2);
        const auto metric = [&](int percent, String label, String value, juce::Colour ink) {
            auto cell = stats.removeFromLeft((getWidth() - 44) * percent / 100);
            text(g, cell.removeFromTop(20), label, theme.textMuted, 13, juce::Justification::centredLeft, true);
            text(g, cell, value, ink, 17, juce::Justification::centredLeft, true);
        };
        metric(19, "push_to_layout_ms", String(lastPush.totalMs, 2), theme.accent);
        metric(28, "reused / created / totalNodes", String(lastPush.reused) + " / " +
               String(lastPush.created) + " / " + String(lastPush.totalNodes), theme.textPrimary);
        metric(19, "audio blocks", String(juce::int64(audio.synth.blocks.load())), theme.textPrimary);
        const int liveXRuns = audio.manager
            ? std::max(0, audio.manager->getXRunCount() - std::max(0, baselineXRuns))
            : int(audio.missedDeadlines.load());
        metric(14, audio.manager ? "xruns (live)" : "xruns (sim)",
               String(liveXRuns),
               liveXRuns == 0 ? theme.accent : theme.warning);
        auto gainCell = stats.removeFromLeft((getWidth() - 44) * 20 / 100);
        text(g, gainCell.removeFromTop(20), "Gain continuity", theme.textMuted, 13, juce::Justification::centredLeft, true);
        const bool same = sameGain();
        const auto pillColour = same ? theme.accent : theme.danger;
        auto pill = gainCell.reduced(0, 1);
        g.setColour(pillColour.withAlpha(0.16f));
        g.fillRoundedRectangle(pill.toFloat(), 5.0f);
        g.setColour(pillColour.withAlpha(0.55f));
        g.drawRoundedRectangle(pill.toFloat().reduced(0.5f), 5.0f, 1.0f);
        text(g, pill.reduced(8, 0), same ? "same_ptr=YES" : "same_ptr=NO", pillColour, 15.5f, juce::Justification::centred, true);
    }
};

void require(bool ok, const String& message) {
    if (!ok)
        throw std::runtime_error(message.toStdString());
}

int selfTest() {
    try {
        Morph app(true, false);
        auto& renderer = app.renderer;
        auto& synth = app.audio.synth;
        require(renderer.isReady(), renderer.initError());
        const auto& frame = renderer.lastSnapshot();
        const auto check = [&] {
            require(frame.ok, frame.error);
            if (!frame.problems.empty()) {
                const auto& p = frame.problems.front();
                throw std::runtime_error((p.statementId + " " + p.code + " " + p.message).toStdString());
            }
            require(frame.root.has_value(), "Missing root");
        };
        const auto report = [&] {
            const auto& m = app.lastPush;
            require(m.totalNodes == int(renderer.liveAdapterCount()) && m.created > 0, "Node counts");
            std::cout << "chunk=" << app.stage << " push_to_layout_ms=" << m.totalMs
                      << " reused=" << m.reused << " created=" << m.created << " totalNodes=" << m.totalNodes
                      << " blocks=" << synth.blocks.load() << " rms=" << synth.rms.load()
                      << " Gain same_ptr=" << (app.sameGain() ? "YES" : "NO") << std::endl;
        };
        const auto parameter = [&](const String& name, const std::atomic<float>& atomic, double expected) {
            const auto* slider = dynamic_cast<Knob*>(app.find(name + "Knob"));
            const juce::Identifier key("$" + name);
            require(slider && frame.state.hasProperty(key)
                    && std::abs(double(frame.state[key]) - expected) < 1e-6
                    && std::abs(slider->getValue() - expected) < 1e-6
                    && std::abs(atomic.load() - expected) < 1e-6, "Parameter mismatch " + name);
        };

        check();
        require(frame.streaming && app.find("scope") && app.find("meter"), "Initial monitors");
        for (auto name : {"toneKnob", "subKnob", "delayKnob", "fxCard"})
            require(!app.find(name), "Premature control " + String(name));
        parameter("gain", synth.gain, 0.30);
        auto* gain = dynamic_cast<Knob*>(app.find("gainKnob"));
        auto* parent = gain->getParentComponent();
        require(parent && parent->getNumChildComponents() == 1, "Expected Gain only");
        const auto start = gain->getLocalBounds().getCentre().toFloat();
        const auto downTime = juce::Time::getCurrentTime();
        const auto mouse = [&](float delta) {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                    start.translated(0, -delta * gain->getMouseDragSensitivity()),
                                    juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, gain, gain,
                                    juce::Time::getCurrentTime(), start, downTime, 1, delta != 0);
        };
        gain->mouseDown(mouse(0));
        gain->mouseDrag(mouse(0.42f));
        juce::Component* original = app.find("gainKnob");
        check();
        parameter("gain", synth.gain, 0.72);
        report();

        const auto advance = [&](size_t stage) {
            const auto before = synth.blocks.load();
            const auto deadline = std::chrono::steady_clock::now() + 3s;
            // ウィンドウなしでメッセージスレッドのタイマー処理を進める。
            while (app.stage < stage && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(5ms);
                app.timerCallback();
            }
            check();
            require(app.stage == stage && app.lastPush.reused > 0, "Auto stream or reuse failed");
            require(app.sameGain() && app.find("gainKnob") == original && gain->getParentComponent() == parent,
                    "Gain was replaced or reparented");
            require(gain->getThumbBeingDragged() == 0, "Lost Gain drag");
            parameter("gain", synth.gain, 0.72);
            require(synth.blocks.load() > before && synth.rms.load() > 0, "Audio stopped");
            require(synth.peakL.load() <= 0.055f && synth.peakR.load() <= 0.055f, "Output limit");
            report();
        };

        Samples samples {};
        synth.scope.read(samples); // 初期ランプのフレームを捨てる。
        advance(2);
        require(frame.streaming && parent->getNumChildComponents() == 2 && !app.find("fxCard"), "Tone stage");
        parameter("tone", synth.tone, 0.55);
        require(synth.scope.read(samples), "Missing scope data");
        double power = 0;
        for (float x : samples)
            power += x * x;
        const double scopeRms = std::sqrt(power / samples.size());
        require(scopeRms > 0, "Silent waveform");
        std::cout << "scope_rms=" << scopeRms << std::endl;

        advance(3);
        gain->mouseDrag(mouse(0.43f));
        gain->mouseUp(mouse(0.43f));
        parameter("gain", synth.gain, 0.73);
        require(!frame.streaming && !frame.incomplete && frame.unresolved.empty()
                && parent->getNumChildComponents() == 4 && app.find("fxCard"), "Incomplete rack");
        parameter("sub", synth.subMix, 0);
        parameter("delay", synth.delayMix, 0);
        auto* warmth = app.find("warmth");
        auto* toggle = warmth ? dynamic_cast<juce::ToggleButton*>(warmth->getChildComponent(0)) : nullptr;
        require(toggle && !toggle->getToggleState(), "Missing Analog Warmth");
        const auto click = [&](const String& id, const String& label) {
            auto* component = app.find(id);
            auto* button = component ? dynamic_cast<juce::TextButton*>(component->getChildComponent(0)) : nullptr;
            require(button && button->isEnabled() && button->getButtonText() == label && button->onClick, label);
            button->onClick();
            check();
        };
        click("pad", "Warm Pad");
        parameter("gain", synth.gain, 0.48);
        parameter("tone", synth.tone, 0.24);
        parameter("sub", synth.subMix, 0.68);
        parameter("delay", synth.delayMix, 0.42);
        require(bool(frame.state["$warmth"]) && synth.warmth.load() && toggle->getToggleState(), "Warm Pad warmth");
        click("describe", "Describe Patch");
        require(app.hostMessage.startsWith("continue_conversation") && app.hostMessage.contains("0.48"),
                "Missing @ToAssistant event");
        click("lead", "Bright Lead");
        parameter("tone", synth.tone, 0.88);
        click("reset", "Reset");
        parameter("gain", synth.gain, 0.30);
        require(!synth.warmth.load() && app.sameGain(), "Preset reset");
        toggle->setToggleState(true, juce::sendNotificationSync);
        require(bool(frame.state["$warmth"]) && synth.warmth.load(), "Toggle binding");
        require(app.createComponentSnapshot(app.getLocalBounds()).isValid(), "Native paint");

        app.mute.onClick();
        const auto before = synth.blocks.load();
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (synth.blocks.load() < before + 12 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(5ms);
        require(synth.rms.load() == 0 && synth.peakL.load() == 0 && synth.peakR.load() == 0, "Mute");
        synth.scope.read(samples);
        while (!synth.scope.read(samples)) {
            require(std::chrono::steady_clock::now() < deadline, "Scope timed out while muted");
            std::this_thread::sleep_for(5ms);
        }
        require(std::any_of(samples.begin(), samples.end(), [](float sample) { return std::abs(sample) > 0.001f; }),
                "Scope stopped while muted");
        app.replay.onClick();
        check();
        require(app.stage == 1 && !app.find("toneKnob") && synth.muted.load()
                && !synth.warmth.load() && synth.blocks.load() > before, "Replay reset audio");

        // Gain だけの初期状態と完成後の両方で、ドラッグ中にパッチを適用する。
        const auto testLivePatch = [&](size_t expectedStage) {
            app.enterLiveLlmMode();
            require(!app.due && !app.step.isEnabled() && !app.automatic.isEnabled()
                    && app.automatic.getButtonText() == "Auto Stream", "Live LLM offline controls");
            auto* liveGain = dynamic_cast<Knob*>(app.find("gainKnob"));
            require(liveGain != nullptr, "Missing liveGain before LLM patch");
            const auto patchStart = liveGain->getLocalBounds().getCentre().toFloat();
            const auto patchDown = juce::Time::getCurrentTime();
            const auto patchMouse = [&](float delta) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                        patchStart.translated(0, -delta * liveGain->getMouseDragSensitivity()),
                                        juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, liveGain, liveGain,
                                        juce::Time::getCurrentTime(), patchStart, patchDown, 1, delta != 0);
            };
            liveGain->mouseDown(patchMouse(0));
            liveGain->mouseDrag(patchMouse(0.35f)); // 0.30 + 0.35 = 0.65
            const double draggedGain = liveGain->getValue();
            require(std::abs(draggedGain - 0.65) < 1e-4, "Mid-drag gain setup");
            require(app.due == 0, "Live LLM Gain drag scheduled an offline chunk");

            const auto blocksBeforePatch = synth.blocks.load();
            app.llmPatchActive = true;
            renderer.pushPatchChunk("$gain = 0.15\n$drive = 0.75\n", false);
            app.automatic.onClick();
            app.step.onClick();
            require(!app.due && app.stage == expectedStage, "Offline controls advanced during Live LLM patch");
            app.pushNext();
            require(app.stage == expectedStage && !app.due, "pushNext advanced during Live LLM patch");
            app.schedule();
            require(app.stage == expectedStage && !app.due, "schedule queued a chunk during Live LLM patch");
            {
                // 予約が残って期限を過ぎた場合も、パッチ中にオフラインのチャンクを送らない。
                const juce::ScopedValueSetter<double> expired(app.due, -1.0);
                app.timerCallback();
            }
            require(app.stage == expectedStage, "Offline timer advanced during Live LLM patch");
            renderer.pushPatchChunk("driveKnob = Knob(\"drive\", \"Tube Drive\", $drive, 0, 1, \"%\")\n", false);
            app.llmPatchActive = false;
            renderer.pushPatchChunk(expectedStage == 1
                ? "root = Stack([header, monitors, rack], \"vertical\", 12)\n"
                  "controls = Row([gainKnob, driveKnob])\n"
                : "controls = Row([gainKnob, toneKnob, subKnob, delayKnob, driveKnob])\n", true);
            check();
            require(frame.unresolved.empty(), "Live LLM patch left unresolved references");
            require(app.stage == expectedStage && !app.due, "Live LLM patch advanced offline stream");
            require(app.find("gainKnob") == liveGain && app.sameGain(), "Live LLM patch replaced gainKnob");
            require(liveGain->getThumbBeingDragged() == 0, "Live LLM patch dropped active drag");
            require(std::abs(double(frame.state["$gain"]) - 0.65) < 1e-4 && std::abs(synth.gain.load() - 0.65f) < 1e-4f,
                    "Live LLM patch overwrote user-dragged $gain");
            require(app.find("driveKnob") != nullptr && std::abs(synth.warmthAmount.load() - 0.75f) < 1e-4f,
                    "Live LLM patch did not mount driveKnob or sync warmthAmount");
            liveGain->mouseUp(patchMouse(0.35f));
            std::this_thread::sleep_for(15ms);
            require(synth.blocks.load() > blocksBeforePatch, "Audio stalled during Live LLM patch");

            app.llmPatchActive = true;
            renderer.pushPatchChunk("preview = Text(\"Preview\")\ncontrols = Row([gainKnob, preview])\n", false);
            require(frame.streaming && app.find("preview"), "Missing in-progress patch before Replay");
            app.replay.onClick();
            check();
            require(!app.isLiveLlmActive() && !app.find("preview") && app.stage == 1 && !app.due
                    && app.step.isEnabled() && app.automatic.isEnabled(), "Replay during Live LLM patch");
        };
        app.automatic.onClick();
        require(app.due != 0, "Auto Stream did not schedule before Live LLM");
        testLivePatch(1);
        app.step.onClick();
        app.step.onClick();
        check();
        require(app.stage == 3 && app.sameGain() && !app.due, "Manual stream");
        testLivePatch(3);

        // Verify Live LLM-style UI (built-in Sliders, custom ranges, aliased names) drives DSP atomics.
        app.liveLlmMode = true;
        renderer.reset();
        renderer.pushChunk(
            "root = Stack([amb, drv, warm])\n"
            "$ambience = 6.0\n"
            "$drive = 80\n"
            "$warm = true\n"
            "amb = Slider(\"ambience\", \"Ambience\", $ambience, 0, 10, 0.5)\n"
            "drv = Knob(\"drive\", \"Analog Drive\", $drive, 0, 100, \"%\")\n"
            "warm = Toggle(\"warm\", \"Tube Warmth\", $warm)\n",
            true);
        check();
        require(std::abs(synth.delayMix.load() - 0.6f) < 1e-4f, "LLM Slider ambience sync");
        require(std::abs(synth.warmthAmount.load() - 0.8f) < 1e-4f, "LLM Knob 0..100 drive sync");
        require(synth.warmth.load(), "LLM Toggle warmth sync");
        if (auto* ambComp = app.find("amb")) {
            if (auto* ambSlider = dynamic_cast<juce::Slider*>(ambComp->getChildComponent(0))) {
                ambSlider->setValue(9.0, juce::sendNotificationSync);
                require(std::abs(synth.delayMix.load() - 0.9f) < 1e-4f, "LLM Slider user drag -> DSP");
            } else {
                require(false, "Missing inner juce::Slider for amb");
            }
        } else {
            require(false, "Missing amb Slider");
        }
        std::cout << "PASS morph self-test\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL morph self-test: " << error.what() << std::endl;
        return 1;
    }
}

class MorphApp final : public juce::JUCEApplication {
    struct Window final : juce::DocumentWindow {
        explicit Window(bool simulate) : DocumentWindow("Morph", openui::Theme{}.background, allButtons, false) {
            setUsingNativeTitleBar(true);
            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto area = display ? display->userArea.reduced(20) : Bounds{};
            setContentOwned(new Morph(simulate, !area.isEmpty()), true);
            if (area.isEmpty()) {
                std::cerr << "No display available. Running offscreen with device output muted.\n";
                return;
            }
            addToDesktop();
            setResizable(true, false);
            setResizeLimits(960, 640, 3000, 2000);
            centreWithSize(juce::jlimit(960, 1220, area.getWidth()), juce::jlimit(640, 820, area.getHeight()));
            setVisible(true);
            juce::Component::SafePointer<Window> safeWin(this);
            juce::MessageManager::callAsync([safeWin] {
                openui::activateNativeGuiApplication();
                if (safeWin != nullptr)
                    safeWin->toFront(true);
            });
        }
        void closeButtonPressed() override { juce::JUCEApplication::quit(); }
    };
    std::unique_ptr<Window> window;

public:
    const String getApplicationName() override { return "Morph"; }
    const String getApplicationVersion() override { return "1.0"; }
    void initialise(const String& args) override {
        const auto options = juce::StringArray::fromTokens(args, true);
        if (options.contains("--self-test")) {
            setApplicationReturnValue(selfTest());
            return quit();
        }
        if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
            openui::activateNativeGuiApplication();
        window = std::make_unique<Window>(options.contains("--simulate"));
    }
    void shutdown() override { window.reset(); }
};
} // namespace

START_JUCE_APPLICATION(MorphApp)
