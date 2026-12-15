#include <openui_juce/openui_juce.h>
#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <array>
#include <atomic>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace {
using juce::String;
using juce::var;
using openui::ChunkMode;
using Bounds = juce::Rectangle<int>;

const auto title = String::fromUTF8(u8"OpenUI for JUCE — Native C++ Renderer");

struct Preset {
    const char* name;
    const char* source;
    const char* patch = nullptr;
};

constexpr Preset presets[] {
    {"Support Form & Validation", R"oui(root = Form("support", [heading, stats, contact, settings, target, preview, actions, recent])
heading = Header("New support ticket", "Describe the issue and choose a response target.")
$hours = 8
$team = "Studio"
$notify = true
stats = Row([eta, queue, delivery])
eta = Metric("Response target", $hours + " h")
queue = Metric("Queue", $team)
delivery = Badge($notify ? "Email updates" : "No updates", "accent")
contact = Row([email, subject])
email = TextInput("email", "Email", "you@example.org", "", {required:true, email:true})
subject = TextInput("subject", "Subject", "At least 3 characters", "", {required:true, minLength:3})
settings = Row([team, notify])
team = Select("team", "Route to", ["Studio", "Billing", "Account"], $team)
notify = Toggle("notify", "Email me updates", $notify)
target = Slider("hours", "Respond within", $hours, 1, 24, 1, " h")
preview = Text($team + " will respond within " + $hours + " h.")
actions = Row([send, copy, rush, restore])
send = Button("Send ticket", @ToAssistant("New ticket for " + $team))
copy = Button("Copy target", @CopyToClipboard($team + " / " + $hours + " h"), "secondary")
rush = Button("Set to 1 h", @Set($hours, 1), "secondary")
restore = Button("Reset target", @Reset($hours), "secondary")
recent = Table(["Ticket", "Subject", "Status"], [["#104", "Export noise", "Open"], ["#103", "Seat transfer", "Closed"]], "Recent tickets")
)oui"},

    {"Live Query & Tool Fetching", R"oui(root = Stack([heading, filter, stats, result, actions])
heading = Header("Ticket queue", "Change the filter or refresh to run listTickets locally.")
$status = "Open"
filter = Select("status", "Status", ["Open", "Closed", "All"], $status)
tickets = Query("listTickets", {status: $status}, {rows: [], revision: 0})
stats = Row([count, revision, Badge("Offline", "accent")])
count = Metric("Tickets", @Count(tickets.rows))
revision = Metric("Fetch number", tickets.revision)
result = Table(["Ticket", "Subject", "Status"], tickets.rows, "Matching tickets")
actions = Row([refresh, send])
refresh = Button("Refresh", @Run(tickets))
send = Button("Share queue", @ToAssistant("Queue: " + $status), "secondary")
)oui"},

    {"Incremental Patch & Reconcile", R"oui(root = Stack([heading, hint, note, phase, summary, send])
heading = Header("Session notes", "Edit the note, then choose Apply Patch.")
hint = Text("The editor will move and keep your changes.")
$note = "Check the monitor mix"
note = TextInput("note", "Handoff note", "Your note", $note)
phase = Text("Draft")
summary = Text("Preview: " + $note)
send = Button("Send note", @ToAssistant($note))
)oui",
    R"oui(root = Stack([heading, phase, added, summary, note, send])
heading = Header("Session notes", "Updated layout. Your note is still editable.")
phase = Badge("Ready for review", "accent")
added = Metric("Revision", 2)
hint = null
)oui"}
};

struct Mode {
    const char* label;
    ChunkMode value;
    int intervalMs;
};

constexpr Mode modes[] {
    {"Predefined", ChunkMode::Predefined, 240},
    {"1-char", ChunkMode::SingleChar, 12},
    {"Random", ChunkMode::Random, 40}
};

juce::Font mono(float size) {
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), size, juce::Font::plain));
}

var listTickets(const String& status, int revision) {
    const auto data = juce::JSON::parse(R"([
        ["#107", "MIDI clock drift", "Open"],
        ["#106", "Plan renewal", "Closed"],
        ["#105", "Missing stems", "Open"],
        ["#104", "Export noise", "Open"],
        ["#103", "Seat transfer", "Closed"]
    ])");
    juce::Array<var> rows;
    for (const auto& row : *data.getArray())
        if (status == "All" || row[2].toString() == status)
            rows.add(row);

    var result(new juce::DynamicObject());
    result.getDynamicObject()->setProperty("rows", rows);
    result.getDynamicObject()->setProperty("revision", revision);
    return result;
}

struct Playground final : juce::Component, private juce::Timer {
    juce::LookAndFeel_V4 look;
    openui::RendererComponent renderer;
    const openui::Theme& theme = renderer.theme();
    openui::StreamController stream;
    struct StreamRequest {
        const uint64_t generation;
        std::shared_ptr<std::atomic<Playground*>> liveOwner;
        std::mutex mutex;
        String pendingChunks;
        std::atomic<bool> flushScheduled {false};
        std::atomic<bool> cancelled {false};

        StreamRequest(uint64_t gen, std::shared_ptr<std::atomic<Playground*>> owner)
            : generation(gen), liveOwner(std::move(owner)) {}
    };

    std::shared_ptr<std::atomic<Playground*>> liveSelf = std::make_shared<std::atomic<Playground*>>(this);
    std::shared_ptr<StreamRequest> activeRequest;
    openui::LlmStreamClient llm;
    juce::ComboBox preset, mode;
    juce::TextButton play{"Play"}, step{"Step"}, reset{"Reset"}, patch{"Apply Patch"}, generate{"Generate (LLM)"};
    juce::TextEditor promptInput, source, log;
    Bounds llmBar, codeArea, metricsArea, logArea, previewArea;
    bool liveLlmMode = false;
    bool llmGotContent = false;
    bool llmPatchMode = false;
    int llmThinkingChunks = 0;
    uint64_t activeLlmGen = 0;
    int fetches = 0;
    bool patched = false;

    Playground() {
        look.setColour(juce::ComboBox::backgroundColourId, theme.surfaceRaised);
        look.setColour(juce::ComboBox::outlineColourId, theme.border);
        look.setColour(juce::ComboBox::textColourId, theme.textPrimary);
        look.setColour(juce::ComboBox::arrowColourId, theme.textMuted);
        look.setColour(juce::PopupMenu::backgroundColourId, theme.surface);
        look.setColour(juce::PopupMenu::textColourId, theme.textPrimary);
        look.setColour(juce::PopupMenu::highlightedBackgroundColourId, theme.accent);
        look.setColour(juce::PopupMenu::highlightedTextColourId, theme.accentText);
        look.setColour(juce::TextButton::buttonColourId, theme.surfaceRaised);
        look.setColour(juce::TextButton::textColourOffId, theme.textPrimary);
        look.setColour(juce::ScrollBar::thumbColourId, theme.textMuted.withAlpha(0.5f));
        setLookAndFeel(&look);
        play.setColour(juce::TextButton::buttonColourId, theme.accent);
        play.setColour(juce::TextButton::textColourOffId, theme.accentText);
        patch.setColour(juce::TextButton::textColourOffId, theme.accent);

        preset.setName("Preset");
        mode.setName("Mode");
        for (const auto& p : presets)
            preset.addItem(p.name, preset.getNumItems() + 1);
        for (const auto& m : modes)
            mode.addItem(m.label, mode.getNumItems() + 1);
        for (auto* box : {&preset, &mode}) {
            addAndMakeVisible(box);
            box->setSelectedId(1, juce::dontSendNotification);
            box->onChange = [this] { load(true); };
        }
        for (auto* button : {&play, &step, &reset, &patch, &generate})
            addAndMakeVisible(button);
        generate.setColour(juce::TextButton::buttonColourId, theme.surfaceRaised);
        generate.setColour(juce::TextButton::textColourOffId, theme.accent);
        addAndMakeVisible(promptInput);
        promptInput.setFont(juce::FontOptions(14.0f));
        promptInput.setColour(juce::TextEditor::backgroundColourId, theme.background);
        promptInput.setColour(juce::TextEditor::textColourId, theme.textPrimary);
        promptInput.setColour(juce::TextEditor::outlineColourId, theme.border);
        promptInput.setColour(juce::TextEditor::focusedOutlineColourId, theme.accent);
        promptInput.setText("Build a release readiness checklist form with severity selector, target score slider, and summary table", false);
        promptInput.setTextToShowWhenEmpty("Enter a prompt for Live LLM OpenUI Lang streaming...", theme.textMuted);
        promptInput.onReturnKey = [this] { startLiveLlm(); };
        generate.onClick = [this] {
            if (llm.isStreaming()) {
                cancelActiveLlm();
                if (llmPatchMode)
                    renderer.cancelPatchStream();
                generate.setButtonText("Generate (LLM)");
                append(log, "Live LLM stream stopped (previous UI restored).\n");
                repaint();
            } else {
                startLiveLlm();
            }
        };
        play.onClick = [this] {
            if (stream.isFinished())
                load(false);
            setPlaying(stream.isPaused());
        };
        step.onClick = [this] {
            setPlaying(false);
            advance();
        };
        reset.onClick = [this] { load(false); };
        patch.onClick = [this] { applyPatch(); };

        for (auto* editor : {&source, &log}) {
            addAndMakeVisible(editor);
            editor->setMultiLine(true, true);
            editor->setReadOnly(true);
            editor->setCaretVisible(false);
            editor->setFont(mono(14.0f));
            editor->setColour(juce::TextEditor::backgroundColourId, theme.surface);
            editor->setColour(juce::TextEditor::textColourId, theme.textPrimary);
            editor->setColour(juce::TextEditor::highlightColourId, theme.border);
            editor->setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
            editor->setColour(juce::TextEditor::focusedOutlineColourId, theme.border);
        }
        source.setTextToShowWhenEmpty("Press Play or Step to stream the source.", theme.textMuted);
        log.setTextToShowWhenEmpty("Waiting for a host event or tool request.", theme.textMuted);

        addAndMakeVisible(renderer);
        renderer.onRenderComplete = [this](const auto&, const openui::Snapshot& frame) {
            if (!frame.ok)
                append(log, "Error: " + frame.error + "\n");
            if (!frame.streaming)
                for (const auto& problem : frame.problems)
                    append(log, problem.code + " " + problem.message + "\n");
            repaint(metricsArea);
        };
        renderer.onHostEvent = [this](const openui::HostEvent& event) {
            append(log, "onHostEvent  kind=" + event.kind + "\nmessage=" + event.message
                       + "  formName=" + event.formName + "\nformState=" + juce::JSON::toString(event.formState, true)
                       + "\nparams=" + juce::JSON::toString(event.params, true) + "\n\n");
            if (event.kind == "CopyToClipboard" && isShowing())
                juce::SystemClipboard::copyTextToClipboard(event.params["text"].toString());
        };
        renderer.onToolFetch = [this](const openui::ToolFetch& request) {
            append(log, "onToolFetch  #" + String(request.id) + "  " + request.tool
                       + " " + juce::JSON::toString(request.args, true) + "\n");
            if (request.tool != "listTickets") {
                renderer.deliverToolNotFound(request.id, {"listTickets"});
                return;
            }
            const auto result = listTickets(request.args["status"].toString(), ++fetches);
            const auto frame = renderer.deliverToolResult(request.id, result);
            append(log, "deliverToolResult  " + (frame.ok ? String(result["rows"].size()) + " rows" : frame.error) + "\n\n");
        };

        setSize(1240, 820);
        load(false);
    }

    ~Playground() override {
        liveSelf->store(nullptr, std::memory_order_release);
        cancelActiveLlm();
        stopTimer();
        setLookAndFeel(nullptr);
    }

    void cancelActiveLlm() {
        ++activeLlmGen;
        if (activeRequest) {
            activeRequest->cancelled.store(true, std::memory_order_release);
            activeRequest.reset();
        }
        llm.cancel();
    }

    const Preset& program() const { return presets[preset.getSelectedItemIndex()]; }
    const Mode& speed() const { return modes[mode.getSelectedItemIndex()]; }

    static void append(juce::TextEditor& editor, const String& text) {
        editor.moveCaretToEnd();
        editor.insertTextAtCaret(text);
        editor.moveCaretToEnd();
    }

    void load(bool autoplay) {
        cancelActiveLlm();
        liveLlmMode = false;
        llmPatchMode = false;
        generate.setButtonText("Generate (LLM)");
        stopTimer();
        source.clear();
        log.clear();
        patched = false;
        fetches = 0;
        renderer.reset();
        stream.loadProgram(program().source);
        stream.setMode(speed().value);
        setPlaying(autoplay);
    }

    void flushRequestChunks(const std::shared_ptr<StreamRequest>& req) {
        if (!req || req->cancelled.load(std::memory_order_acquire) || req->generation != activeLlmGen)
            return;
        req->flushScheduled.store(false, std::memory_order_release);
        String batch;
        {
            const std::lock_guard<std::mutex> lock(req->mutex);
            batch = std::move(req->pendingChunks);
            req->pendingChunks.clear();
        }
        if (batch.isEmpty())
            return;
        if (!llmGotContent) {
            llmGotContent = true;
            if (llmPatchMode)
                append(source, "\n// Live LLM incremental patch\n");
            else
                source.clear();
        }
        append(source, batch);
        if (llmPatchMode)
            renderer.pushPatchChunk(batch, false);
        else
            renderer.pushChunk(batch, false);
        repaint();
    }

    void startLiveLlm() {
        auto config = openui::LlmConfig::fromEnvironment();
        const bool defaultOpenAi = config.baseUrl.containsIgnoreCase("api.openai.com");
        if (config.apiKey.isEmpty() && defaultOpenAi) {
            append(log, "Live LLM requires OPENAI_API_KEY (or set OPENAI_BASE_URL for local Ollama/OpenAI-compatible server).\n"
                        "Example: OPENAI_API_KEY=sk-... ./build/openui_kitchen_sink\n\n");
            return;
        }
        const auto userPrompt = promptInput.getText().trim();
        if (userPrompt.isEmpty())
            return;
        stopTimer();
        stream.pause();
        play.setButtonText("Play");
        cancelActiveLlm();
        log.clear();
        patched = false;
        liveLlmMode = true;
        llmGotContent = false;
        llmThinkingChunks = 0;
        const auto existingSource = renderer.currentSource().trim();
        llmPatchMode = existingSource.isNotEmpty();
        String domain =
            "Return an interactive OpenUI Lang app using ONLY the exact component signatures listed above "
            "(no CSS/Tailwind classes or extra positional arguments). Use Stack, Card, Form, Header, Row, Metric, "
            "Badge, TextInput, Select, Toggle, Slider, Table, and Button.";
        if (llmPatchMode) {
            domain << " An interactive UI is already live; prefer preserving existing statement names when evolving it "
                      "so live controls and user edits stay intact.\nCurrent live OpenUI Lang program:\n"
                   << existingSource;
        }
        config.systemPrompt = openui::buildOpenUiSystemPrompt(openui::defaultLibrarySpecJson(), domain);
        append(log, "Live LLM request -> " + config.model + " (" + config.baseUrl + ")\n"
                  + (llmPatchMode ? "Streaming state-preserving incremental patch...\n" : "Waiting for first tokens...\n"));
        generate.setButtonText("Stop LLM");
        auto req = std::make_shared<StreamRequest>(++activeLlmGen, liveSelf);
        activeRequest = req;
        const bool started = llm.start(config, userPrompt, {
            [req](const String& chunk) {
                if (req->cancelled.load(std::memory_order_acquire))
                    return;
                {
                    const std::lock_guard<std::mutex> lock(req->mutex);
                    req->pendingChunks += chunk;
                }
                if (!req->flushScheduled.exchange(true, std::memory_order_acq_rel)) {
                    juce::MessageManager::callAsync([req] {
                        if (auto* self = req->liveOwner->load(std::memory_order_acquire))
                            self->flushRequestChunks(req);
                    });
                }
            },
            [req] {
                if (req->cancelled.load(std::memory_order_acquire))
                    return;
                juce::MessageManager::callAsync([req] {
                    auto* self = req->liveOwner->load(std::memory_order_acquire);
                    if (self == nullptr || req->cancelled.load(std::memory_order_acquire)
                        || self->activeLlmGen != req->generation)
                        return;
                    self->flushRequestChunks(req);
                    if (!self->llmGotContent) {
                        if (self->llmPatchMode)
                            self->renderer.cancelPatchStream();
                        append(self->log, "Live LLM finished with no OpenUI content.\n\n");
                    } else {
                        const auto finalSnap = self->llmPatchMode
                            ? self->renderer.pushPatchChunk({}, true)
                            : self->renderer.pushChunk({}, true);
                        if (!finalSnap.ok)
                            append(self->log, "Live LLM output rejected (previous UI restored): " + finalSnap.error + "\n\n");
                        else if (!finalSnap.problems.empty())
                            append(self->log, "Live LLM stream finished with " + String(finalSnap.problems.size()) + " warning(s).\n\n");
                        else
                            append(self->log, "Live LLM stream complete.\n\n");
                    }
                    self->activeRequest.reset();
                    self->generate.setButtonText("Generate (LLM)");
                    self->repaint();
                });
            },
            [req](const String& err) {
                if (req->cancelled.load(std::memory_order_acquire))
                    return;
                juce::MessageManager::callAsync([req, err] {
                    auto* self = req->liveOwner->load(std::memory_order_acquire);
                    if (self == nullptr || req->cancelled.load(std::memory_order_acquire)
                        || self->activeLlmGen != req->generation)
                        return;
                    if (self->llmPatchMode)
                        self->renderer.cancelPatchStream();
                    self->activeRequest.reset();
                    self->generate.setButtonText("Generate (LLM)");
                    append(self->log, "Live LLM error (previous UI restored): " + err + "\n\n");
                    self->repaint();
                });
            },
            [req](const String&) {
                if (req->cancelled.load(std::memory_order_acquire))
                    return;
                juce::MessageManager::callAsync([req] {
                    auto* self = req->liveOwner->load(std::memory_order_acquire);
                    if (self == nullptr || req->cancelled.load(std::memory_order_acquire)
                        || self->activeLlmGen != req->generation || self->llmGotContent)
                        return;
                    ++self->llmThinkingChunks;
                    if (self->llmThinkingChunks == 1 || self->llmThinkingChunks % 20 == 0)
                        self->repaint(self->codeArea);
                });
            }
        });
        if (!started) {
            req->cancelled.store(true, std::memory_order_release);
            activeRequest.reset();
            ++activeLlmGen;
            generate.setButtonText("Generate (LLM)");
            append(log, "Could not start Live LLM worker thread.\n");
        }
        repaint();
    }

    void setPlaying(bool playing) {
        if (playing) {
            stream.resume();
            startTimer(speed().intervalMs);
        } else {
            stopTimer();
            stream.pause();
        }
        play.setButtonText(playing ? "Pause" : "Play");
        step.setEnabled(!stream.isFinished());
        patch.setEnabled(program().patch && stream.isFinished() && !patched);
        repaint();
    }

    void timerCallback() override { advance(); }

    void advance() {
        if (stream.isFinished())
            return;
        if (const auto part = stream.isPaused() ? stream.stepOnce() : stream.nextStep()) {
            append(source, part->chunk);
            renderer.pushChunk(part->chunk, part->isFinal);
            if (part->isFinal)
                setPlaying(false);
            else
                repaint(codeArea);
        }
    }

    void applyPatch() {
        if (!patch.isEnabled())
            return;
        const auto frame = renderer.applyPatch(program().patch);
        patched = frame.ok && frame.problems.empty();
        if (patched)
            append(source, String::fromUTF8(u8"\n// §7 patch\n") + program().patch);
        setPlaying(false);
    }

    void resized() override {
        auto area = getLocalBounds().reduced(20, 12);
        area.removeFromTop(44);
        auto controls = area.removeFromTop(34);
        patch.setBounds(controls.removeFromRight(114));
        controls.removeFromRight(8);
        reset.setBounds(controls.removeFromRight(76));
        controls.removeFromRight(8);
        step.setBounds(controls.removeFromRight(72));
        controls.removeFromRight(8);
        play.setBounds(controls.removeFromRight(86));
        controls.removeFromLeft(52);
        preset.setBounds(controls.removeFromLeft(juce::jmin(330, controls.getWidth() - 206)));
        controls.removeFromLeft(66);
        mode.setBounds(controls.removeFromLeft(124));

        area.removeFromTop(10);
        llmBar = area.removeFromTop(34);
        auto promptRow = llmBar;
        generate.setBounds(promptRow.removeFromRight(138));
        promptRow.removeFromRight(8);
        promptRow.removeFromLeft(74);
        promptInput.setBounds(promptRow);

        area.removeFromTop(12);
        auto left = area.removeFromLeft(juce::roundToInt((area.getWidth() - 16) * 0.4f));
        area.removeFromLeft(16);
        previewArea = area;
        renderer.setBounds(area.withTrimmedTop(36).reduced(14, 12));
        codeArea = left.removeFromTop(juce::roundToInt((left.getHeight() - 226) * 0.64f));
        left.removeFromTop(12);
        metricsArea = left.removeFromTop(202);
        left.removeFromTop(12);
        logArea = left;
        source.setBounds(codeArea.withTrimmedTop(36).reduced(10, 6));
        log.setBounds(logArea.withTrimmedTop(36).reduced(10, 6));
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(theme.background);
        g.setColour(theme.accent);
        int x = 20;
        for (const int h : {10, 22, 16, 8}) {
            g.fillRoundedRectangle(float(x), 30.0f - h / 2.0f, 3.0f, float(h), 1.5f);
            x += 6;
        }
        g.setFont(juce::FontOptions(23.0f, juce::Font::bold));
        g.setColour(theme.textPrimary);
        g.drawText(title, 56, 10, getWidth() - 270, 40, juce::Justification::centredLeft);
        g.setFont(juce::FontOptions(15.0f));
        g.setColour(theme.textMuted);
        g.drawText("Streaming Playground", 0, 10, getWidth() - 20, 40, juce::Justification::centredRight);
        for (auto* box : {&preset, &mode})
            g.drawText(box->getName(), box->getX() - 52, box->getY(), 52, box->getHeight(), juce::Justification::centredLeft);
        g.setFont(juce::FontOptions(13.5f, juce::Font::bold));
        g.setColour(theme.accent);
        g.drawText("Live LLM", llmBar.getX(), llmBar.getY(), 70, llmBar.getHeight(), juce::Justification::centredLeft);

        const auto panel = [&](Bounds bounds, const String& name, const String& detail = {}) {
            const auto rect = bounds.toFloat().reduced(0.5f);
            g.setColour(bounds == previewArea ? theme.background : theme.surface);
            g.fillRoundedRectangle(rect, theme.cornerRadius);
            g.setColour(theme.border);
            g.drawRoundedRectangle(rect, theme.cornerRadius, 1.0f);
            auto header = bounds.removeFromTop(36).reduced(14, 0);
            g.drawHorizontalLine(bounds.getY() - 1, rect.getX(), rect.getRight());
            g.setColour(theme.textPrimary);
            g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
            g.drawText(name, header, juce::Justification::centredLeft);
            g.setColour(theme.accent);
            g.setFont(mono(13.5f));
            g.drawText(detail, header, juce::Justification::centredRight);
        };
        panel(codeArea, "OpenUI Lang",
              liveLlmMode ? (llm.isStreaming()
                                 ? (llmGotContent ? "Live LLM streaming"
                                                  : (llmThinkingChunks > 0
                                                         ? "Thinking... (" + String(llmThinkingChunks) + ")"
                                                         : "Connecting..."))
                                 : "Live LLM")
                          : "chunk " + String(stream.currentIndex()) + " / " + String(stream.totalChunks()));
        g.fillRect(codeArea.getX() + 1, codeArea.getY() + 34,
                   juce::roundToInt((codeArea.getWidth() - 2) * stream.progress()), 2);
        panel(metricsArea, "Render metrics");
        panel(logArea, "Host events & tools");
        panel(previewArea, "Native preview", patched ? "Patch applied" : stream.isFinished() ? "Complete"
                                                : stream.isPaused() ? "Paused" : "Streaming");
        paintMetrics(g);
    }

    void paintMetrics(juce::Graphics& g) const {
        const auto& m = renderer.lastMetrics();
        auto body = metricsArea.withTrimmedTop(44).reduced(14, 0);
        auto timing = body.removeFromLeft(body.getWidth() / 2);
        timing.removeFromRight(10);
        body.removeFromLeft(10);
        g.setFont(mono(13.5f));
        const auto row = [&](Bounds& column, const String& name, const String& value) {
            const auto line = column.removeFromTop(19);
            g.setColour(theme.textMuted);
            g.drawText(name, line, juce::Justification::centredLeft);
            g.setColour(name == "total_ms" || name == "totalNodes" ? theme.accent : theme.textPrimary);
            g.drawText(value, line, juce::Justification::centredRight);
        };
        row(timing, "parse_ms", String(m.parseMs, 3));
        row(timing, "decode_ms", String(m.decodeMs, 3));
        row(timing, "reconcile_ms", String(m.reconcileMs, 3));
        row(timing, "layout_ms", String(m.layoutMs, 3));
        row(timing, "total_ms", String(m.totalMs, 3));
        row(body, "reused", String(m.reused));
        row(body, "created", String(m.created));
        row(body, "replaced", String(m.replaced));
        row(body, "removed", String(m.removed));
        row(body, "reordered", String(m.reordered));
        row(body, "totalNodes", String(m.totalNodes));
        g.setColour(theme.textMuted);
        g.setFont(juce::FontOptions(13.0f));
        g.drawFittedText("Rust parse + JSON decode + C++ reconcile + JUCE layout (not GPU raster)",
                         metricsArea.reduced(14, 6).removeFromBottom(34), juce::Justification::centredLeft, 2, 1.0f);
    }
};

void require(bool condition, const String& message) {
    if (!condition)
        throw std::runtime_error(message.toStdString());
}

void checkProblems(const openui::Snapshot& frame) {
    require(frame.ok, frame.error);
    if (!frame.problems.empty()) {
        const auto& p = frame.problems.front();
        throw std::runtime_error((p.statementId + " " + p.component + p.path + " " + p.code + " " + p.message).toStdString());
    }
}

void checkFrame(const openui::Snapshot& frame) {
    checkProblems(frame);
    require(frame.root && !frame.streaming && !frame.incomplete && frame.unresolved.empty(), "Incomplete program");
}

const openui::UiNode& node(const Playground& app, const String& name) {
    const auto& frame = app.renderer.lastSnapshot();
    checkFrame(frame);
    const auto* n = frame.root->findById("stmt:" + name);
    require(n != nullptr, "Missing node: " + name);
    return *n;
}

template <typename T>
T& control(Playground& app, const String& name) {
    const auto find = [](auto& self, juce::Component& c) -> T* {
        if (auto* match = dynamic_cast<T*>(&c))
            return match;
        for (auto* child : c.getChildren())
            if (auto* match = self(self, *child))
                return match;
        return nullptr;
    };
    auto* adapter = app.renderer.findAdapterById(node(app, name).id);
    auto* widget = adapter ? find(find, adapter->component()) : nullptr;
    require(widget != nullptr, "Missing control: " + name);
    return *widget;
}

#if JUCE_MAC
// JUCE の入力通知と同じキューに目印を置く。ウィンドウなしでも待ち時間に上限を設ける。
void dispatchNotifications() {
    const auto done = std::make_shared<bool>(false);
    require(juce::MessageManager::callAsync([done] { *done = true; }), "Message queue unavailable");
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + 2000.0;
    while (!*done && juce::Time::getMillisecondCounterHiRes() < deadline)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, true);
    require(*done, "JUCE notification timed out");
}
#endif

void click(Playground& app, const String& name) {
    auto& button = control<juce::TextButton>(app, name);
    require(button.isEnabled() && button.onClick, "Inactive button: " + name);
   #if JUCE_MAC
    button.triggerClick();
    dispatchNotifications();
   #else
    button.onClick();
   #endif
    checkFrame(app.renderer.lastSnapshot());
}

void printMetrics(const String& stage, const openui::RenderMetrics& m) {
    std::cout << stage << "  parse_ms=" << m.parseMs << " decode_ms=" << m.decodeMs
              << " reconcile_ms=" << m.reconcileMs << " layout_ms=" << m.layoutMs
              << " total_ms=" << m.totalMs << " reused=" << m.reused << " created=" << m.created
              << " replaced=" << m.replaced << " removed=" << m.removed << " reordered=" << m.reordered
              << " totalNodes=" << m.totalNodes << std::endl;
}

void testForm(Playground& app) {
    const auto emailRules = node(app, "email").getProp("rules");
    const auto subjectRules = node(app, "subject").getProp("rules");
    require(!openui::Session::validateRules("", emailRules).valid
            && !openui::Session::validateRules("broken", emailRules).valid
            && openui::Session::validateRules("studio@example.org", emailRules).valid
            && !openui::Session::validateRules("", subjectRules).valid
            && !openui::Session::validateRules("hi", subjectRules).valid
            && openui::Session::validateRules("hey", subjectRules).valid, "Form rules");
    checkFrame(app.renderer.setField("support", "TextInput", "email", "studio@example.org"));
    checkFrame(app.renderer.setField("support", "TextInput", "subject", "Playback"));
    control<juce::Slider>(app, "target").setValue(12, juce::sendNotificationSync);
    require(node(app, "eta").getStringProp("value") == "12 h"
            && node(app, "preview").getStringProp("text").contains("12 h"), "Slider binding");
    click(app, "rush");
    require(node(app, "eta").getStringProp("value") == "1 h", "@Set");
    click(app, "restore");
    require(node(app, "eta").getStringProp("value") == "8 h", "@Reset");
    click(app, "copy");
    require(app.log.getText().contains("kind=CopyToClipboard") && app.log.getText().contains("Studio / 8 h"), "Copy event");
    click(app, "send");
    require(app.log.getText().contains("formName=support") && app.log.getText().contains("Playback"), "Form event");
}

void testQuery(Playground& app) {
    const auto verify = [&](int requests, int rows) {
        require(app.fetches == requests && node(app, "revision").getDoubleProp("value") == requests,
                "listTickets fetch count");
        require(node(app, "count").getDoubleProp("value") == rows
                && node(app, "result").getProp("rows").size() == rows, "Query metric/table mismatch");
    };
    verify(1, 3);
    control<juce::ComboBox>(app, "filter").setSelectedId(2, juce::sendNotificationSync);
    verify(2, 2);
    click(app, "refresh");
    verify(3, 2);
    require(app.log.getText().contains("onToolFetch") && app.log.getText().contains("deliverToolResult"), "Tool log");
    click(app, "send");
}

void testPatch(Playground& app) {
    auto* editor = &control<juce::TextEditor>(app, "note");
   #if JUCE_MAC
    editor->setText("Keep this take", true);
    dispatchNotifications();
   #else
    checkFrame(app.renderer.writeState("$note", "Keep this take"));
   #endif
    require(node(app, "summary").getStringProp("text") == "Preview: Keep this take", "Note binding");
    const auto& reconciler = app.renderer.reconciler();
    const auto token = reconciler.tokenForId("stmt:note");
    const auto phase = reconciler.tokenForId("stmt:phase");
    require(app.patch.isEnabled(), "Patch disabled");
    app.patch.onClick();
    checkFrame(app.renderer.lastSnapshot());
    const auto& m = app.renderer.lastMetrics();
    printMetrics("  Patch", m);
    require(app.patched && m.created > 0 && m.reused > 0 && m.reordered > 0 && m.removed > 0 && m.replaced > 0,
            "Patch did not exercise all reconciliation operations");
    require(token && token == reconciler.tokenForId("stmt:note") && editor == &control<juce::TextEditor>(app, "note")
            && editor->getText() == "Keep this take" && app.renderer.lastSnapshot().state["$note"].toString() == editor->getText(),
            "Patch lost the editor or its value");
    require(phase && !reconciler.isLive(*phase) && node(app, "phase").type == "Badge"
            && node(app, "added").type == "Metric" && !app.renderer.findAdapterById("stmt:hint"), "Patch node types");
    click(app, "send");
    require(app.log.getText().contains("message=Keep this take"), "Patched action");
}

void testStream(Playground& app) {
    app.reset.onClick();
    require(app.stream.isPaused() && app.stream.currentIndex() == 0 && !app.renderer.liveAdapterCount(),
            "Reset did not clear the stream");
    app.play.onClick();
    require(!app.stream.isPaused(), "Play did not start");
    app.play.onClick();
    require(app.stream.isPaused(), "Pause did not stop");
    app.step.onClick();
    require(app.stream.isPaused() && app.stream.currentIndex() == 1, "Step did not pause");

    app.reset.onClick();
    app.play.onClick();
    const auto chunks = app.stream.totalChunks();
    if (app.speed().value == ChunkMode::SingleChar)
        require(chunks == size_t(String(app.program().source).length()), "Not a single-character stream");
    for (size_t i = 0; i < chunks; ++i) {
        app.advance();
        const auto& frame = app.renderer.lastSnapshot();
        require(frame.ok, frame.error);
        require(app.stream.currentIndex() == i + 1, "Stream did not advance");
        if (i + 1 < chunks)
            require(app.fetches == 0 && frame.streaming, "Premature finalization or fetch");
        // 1文字ずつ送る場合、式の途中では必須引数がまだ届いていないことがある。
        if (app.speed().value == ChunkMode::Predefined || app.source.getText().endsWithChar('\n'))
            checkProblems(frame);
    }
    checkFrame(app.renderer.lastSnapshot());
    require(app.stream.isFinished() && app.source.getText() == app.program().source, "Source mismatch");
    const auto& metrics = app.renderer.lastMetrics();
    require(metrics.reused > 0 && metrics.totalNodes == int(app.renderer.liveAdapterCount()), "Component reuse");
    printMetrics("  Final " + String(chunks) + " chunks", metrics);
}

int selfTest() {
    try {
        Playground app;
        require(app.renderer.isReady(), app.renderer.initError());
        std::cout << "Rust parse + JSON decode + C++ reconcile + JUCE layout (not GPU raster)\n";
        const auto tests = std::array{testForm, testQuery, testPatch};
        for (size_t index = 0; index < tests.size(); ++index) {
            app.preset.setSelectedItemIndex(int(index), juce::sendNotificationSync);
            for (int mode = 0; mode < app.mode.getNumItems(); ++mode) {
                app.mode.setSelectedItemIndex(mode, juce::sendNotificationSync);
                std::cout << app.program().name << " / " << app.speed().label << std::endl;
                testStream(app);
                tests[index](app);
                require(app.log.getText().contains("onHostEvent  kind=continue_conversation"), "No host event");
                require(app.createComponentSnapshot(app.getLocalBounds()).isValid(), "Native paint");
                std::cout << "  PASS  problems=0  fetches=" << app.fetches << "  onHostEvent received\n";
            }
        }
        std::cout << "PASS kitchen-sink self-test\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL kitchen-sink: " << error.what() << std::endl;
        return 1;
    }
}

class KitchenSinkApp final : public juce::JUCEApplication {
    struct Window final : juce::DocumentWindow {
        Window() : DocumentWindow(title, openui::Theme{}.background, allButtons) {
            setUsingNativeTitleBar(true);
            auto* app = new Playground();
            setContentOwned(app, true);
            setResizable(true, false);
            setResizeLimits(940, 640, 3000, 2000);
            if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
                const auto area = display->userArea.reduced(24);
                centreWithSize(juce::jlimit(940, 1240, area.getWidth()), juce::jlimit(640, 820, area.getHeight()));
            }
            setVisible(true);
            if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr) {
                juce::Component::SafePointer<Window> safeWin(this);
                juce::MessageManager::callAsync([safeWin] {
                    openui::activateNativeGuiApplication();
                    if (safeWin != nullptr)
                        safeWin->toFront(true);
                });
            }
            app->setPlaying(true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::quit(); }
    };
    std::unique_ptr<Window> window;

public:
    const String getApplicationName() override { return title; }
    const String getApplicationVersion() override { return "1.0"; }
    void initialise(const String& args) override {
        if (args == "--self-test") {
            setApplicationReturnValue(selfTest());
            return quit();
        }
        if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
            openui::activateNativeGuiApplication();
        window = std::make_unique<Window>();
    }
    void shutdown() override { window.reset(); }
};
} // namespace

START_JUCE_APPLICATION(KitchenSinkApp)
