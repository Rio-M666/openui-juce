#include <openui_juce/openui_juce.h>

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#endif

#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

namespace {

using namespace openui;
using juce::String;
using juce::var;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error( \
    std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #__VA_ARGS__); } while (false)

void success(const Snapshot& frame) {
    if (!frame.ok)
        throw std::runtime_error(frame.error.toStdString());
    for (const auto& problem : frame.problems)
        throw std::runtime_error((problem.component + problem.path + " " + problem.message).toStdString());
    CHECK(frame.root);
}

template <typename T>
T* find(juce::Component& component) {
    if (auto* result = dynamic_cast<T*>(&component))
        return result;
    for (auto* child : component.getChildren())
        if (auto* result = find<T>(*child))
            return result;
    return nullptr;
}

struct Page {
    RendererComponent renderer;
    std::vector<HostEvent> events;
    int renders = 0;

    Page() {
        CHECK(renderer.isReady());
        renderer.setSize(620, 480);
        renderer.setVisible(true);
        renderer.onHostEvent = [this](const HostEvent& event) { events.push_back(event); };
        renderer.onRenderComplete = [this](const RenderMetrics&, const Snapshot&) { ++renders; };
    }

    juce::Component& component(const String& statement) {
        auto* adapter = renderer.findAdapterById("stmt:" + statement);
        if (!adapter)
            throw std::runtime_error("Missing adapter for " + statement.toStdString());
        return adapter->component();
    }

    template <typename T>
    T& control(const String& statement) {
        auto* result = find<T>(component(statement));
        CHECK(result);
        return *result;
    }

    const UiNode& node(const String& statement) {
        const auto& root = renderer.lastSnapshot().root;
        CHECK(root);
        const auto* result = root->findById("stmt:" + statement);
        CHECK(result);
        return *result;
    }

    void bound(const String& statement, const String& target) {
        const auto* binding = node(statement).getBinding("value");
        CHECK(binding && binding->target == target);
    }

    uint64_t token(const String& statement) {
        return renderer.reconciler().tokenForId("stmt:" + statement).value();
    }
};

void streaming(Page& page) {
    auto& r = page.renderer;
    r.setSize(320, 42);
    const auto first = r.pushChunk(R"($gain = 0.2
root = Stack([gain, tone])
gain = Slider("gain", "Gain", $gain, 0, 1, 0.01, "dB")
)");
    CHECK(first.ok && first.streaming);
    page.bound("gain", "$gain");
    auto* gain = &page.control<juce::Slider>("gain");
    CHECK(gain->getSliderStyle() == juce::Slider::LinearHorizontal);
    CHECK(std::abs(gain->getValue() - 0.2) < 1e-6);
    const auto token = page.token("gain");
    auto* parent = page.component("gain").getParentComponent();
    struct Changes : juce::ComponentListener {
        void componentParentHierarchyChanged(juce::Component&) override { ++reparented; }
        void componentMovedOrResized(juce::Component&, bool, bool resized) override {
            if (resized)
                ++resizes;
        }
        int reparented = 0, resizes = 0;
    } changes;
    page.component("gain").addComponentListener(&changes);
    const juce::ScopeGuard removeListener { [&] {
        if (auto* adapter = r.findAdapterById("stmt:gain"))
            adapter->component().removeComponentListener(&changes);
    } };
    gain->setValue(0.73, juce::sendNotificationSync);
    CHECK(page.renders == 2);
    CHECK(std::abs(static_cast<double>(r.lastSnapshot().state["$gain"]) - 0.73) < 1e-6);
    success(r.pushChunk(R"(tone = Slider("tone", "Tone", 0.5))", true));
    CHECK(gain == &page.control<juce::Slider>("gain"));
    CHECK(page.component("gain").getParentComponent() == parent);
    CHECK(changes.reparented == 0 && changes.resizes == 0);
    CHECK(page.token("gain") == token && r.reconciler().isLive(token));
    CHECK(std::abs(gain->getValue() - 0.73) < 1e-6);
    CHECK(r.lastMetrics().reused >= 1 && r.lastMetrics().created >= 1);
    CHECK(&page.control<juce::Slider>("tone") != gain);
    CHECK(page.renders == 3);
}

void startTyping(Page& page) {
    success(page.renderer.pushChunk(R"($name = "Ada"
root = Stack([input, greeting])
input = TextInput("name", "Name", "Enter a name", $name)
greeting = Text("Hello, " + $name))", true));
    page.bound("input", "$name");
    CHECK(page.component("greeting").getName() == "Hello, Ada");
    auto& editor = page.control<juce::TextEditor>("input");
    CHECK(editor.getText() == "Ada");
    editor.setText("Lin", true);
}

void checkTyping(Page& page) {
    CHECK(page.renders == 2);
    CHECK(page.renderer.lastSnapshot().state["$name"].toString() == "Lin");
    CHECK(page.node("greeting").getStringProp("text") == "Hello, Lin");
    CHECK(page.component("greeting").getName() == "Hello, Lin");
    success(page.renderer.writeState("$name", "Mika"));
    CHECK(page.control<juce::TextEditor>("input").getText() == "Mika");
    CHECK(page.component("greeting").getName() == "Hello, Mika");
}

void invalidEmail(Page& page) {
    success(page.renderer.pushChunk(R"(root = Stack([contact])
contact = TextInput("email", "E-mail", "user@example.org", "", {required: true, email: true}))", true));
    page.control<juce::TextEditor>("contact").setText("broken", true);
}

juce::Label& validationError(Page& page) {
    auto* error = dynamic_cast<juce::Label*>(page.component("contact").findChildWithID("validation-error"));
    CHECK(error && !error->getBounds().isEmpty());
    return *error;
}

void validEmail(Page& page) {
    auto& error = validationError(page);
    CHECK(error.isVisible() && error.getText() == "Please enter a valid email");
    CHECK(page.renderer.lastSnapshot().state["email"]["value"].toString() == "broken");
    page.control<juce::TextEditor>("contact").setText("user@example.org", true);
}

void checkValidation(Page& page) {
    auto& error = validationError(page);
    CHECK(!error.isVisible() && error.getText().isEmpty());
    CHECK(page.renderer.lastSnapshot().state["email"]["value"].toString() == "user@example.org");
    CHECK(page.renders == 3);
}

void startForm(Page& page) {
    success(page.renderer.pushChunk(R"($saved = false
root = Stack([Form("order", [Card([field, Row([send, copy, plain, off])])], "Order")])
field = Input("note", "Note")
send = Button("Submit", Action([@Set($saved, true), @ToAssistant("Sent")]))
copy = Button("Copy", @CopyToClipboard("note"))
plain = Button("Continue")
off = Button("Disabled", null, "secondary", true))", true));
    CHECK(!page.control<juce::TextButton>("off").isEnabled());
    page.control<juce::TextEditor>("field").setText("rush", true);
}

void clickButtons(Page& page) {
    CHECK(page.renderer.lastSnapshot().state["order"]["note"]["value"].toString() == "rush");
    for (const auto* id : {"send", "copy", "plain", "off"})
        page.control<juce::TextButton>(id).triggerClick();
}

void checkButtons(Page& page) {
    CHECK(page.events.size() == 3);
    CHECK(static_cast<bool>(page.renderer.lastSnapshot().state["$saved"]));
    const auto& send = page.events[0];
    CHECK(send.kind == "continue_conversation" && send.message == "Sent");
    const auto& copy = page.events[1];
    CHECK(copy.kind == "CopyToClipboard" && copy.message.isEmpty());
    CHECK(copy.params["text"].toString() == "note");
    CHECK(page.events[2].kind == "continue_conversation" && page.events[2].message == "Continue");
    for (const auto& event : page.events) {
        CHECK(event.formName == "order");
        CHECK(event.formState.getDynamicObject() && event.formState.getDynamicObject()->getProperties().size() == 1);
        const auto field = event.formState["order"]["note"];
        CHECK(field["componentType"].toString() == "Input" && field["value"].toString() == "rush");
    }
    CHECK(page.renders == 5);
}

void paint(juce::Component& component) {
    CHECK(component.getWidth() > 0 && component.getHeight() > 0);
    const auto image = component.createComponentSnapshot(component.getLocalBounds());
    CHECK(image.isValid() && image.getBounds() == component.getLocalBounds());
}

void allBuiltins(Page& page) {
    auto& r = page.renderer;
    success(r.pushChunk(R"($user = "Ada"
$enabled = false
$mode = "a"
root = Stack([Header("Mixer", "Studio"), card, grid, List(["first", "second"]), List([TextContent("mono", "code")]), ErrorBanner("Offline", "Network")], "vertical", 12, 14)
card = Card([row, paragraph, controls], "Session", "Channel A")
row = Row([Metric("Level", -12, "+3 dB"), Badge("Ready", "accent")], 8)
paragraph = Text("The gain setting is remembered when a new channel is added to this session.", "body")
controls = Form("settings", [TextInput("memo", "Notes", "", "edit", null, true), alias, amount, enabled, mode, Button("Apply")], "Audio")
alias = Input("user", "User", "Name", $user)
amount = Slider("amount", "Amount", 25, 0, 100, 1, "%")
enabled = Toggle("enabled", "Enabled", $enabled)
mode = Select("mode", "Mode", ["a", {label:"Beta",value:"b"}], $mode)
grid = Table(["Name", {key:"level",label:"dB"}], [["A", 3], {Name:"B",level:4}], "Meters"))", true));
    const auto& root = page.node("root");
    std::set<String> seen;
    int count = 0;
    const auto visit = [&](auto& self, const UiNode& node) -> void {
        auto* adapter = r.findAdapterById(node.id);
        CHECK(adapter && r.reconciler().isLive(r.reconciler().tokenForId(node.id).value()));
        CHECK(adapter->preferredHeight(300) > 0);
        ++count;
        seen.insert(node.type);
        for (const auto& child : node.children) {
            auto* instance = r.findAdapterById(child.id);
            CHECK(instance);
            CHECK(instance->component().getParentComponent() == &adapter->component());
            CHECK(!instance->component().getBounds().isEmpty());
            self(self, child);
        }
    };
    visit(visit, root);
    CHECK(count == r.lastMetrics().totalNodes && count == static_cast<int>(r.liveAdapterCount()));
    CHECK(seen.size() == 18 && r.registry().registeredTypes().size() == 18);
    for (const auto& name : r.registry().registeredTypes())
        CHECK(seen.count(name) == 1 && r.registry().hasComponent(name));
    auto& content = page.component("root");
    CHECK(content.getHeight() > r.getHeight());
    CHECK(page.component("card").getX() == 14);
    auto& row = page.component("row");
    CHECK(row.getChildComponent(1)->getX() == row.getChildComponent(0)->getRight() + 8);
    const auto height = page.component("paragraph").getHeight();
    paint(content);
    r.setSize(260, 320);
    CHECK(page.component("paragraph").getHeight() > height);
    paint(content);

    page.bound("alias", "$user");
    page.bound("enabled", "$enabled");
    page.bound("mode", "$mode");
    auto& select = page.control<juce::ComboBox>("mode");
    CHECK(select.getSelectedId() == 1 && select.getItemText(1) == "Beta");
    select.setSelectedId(2, juce::sendNotificationSync);
    CHECK(r.lastSnapshot().state["$mode"].toString() == "b");
    auto& toggle = page.control<juce::ToggleButton>("enabled");
    toggle.setToggleState(true, juce::sendNotificationSync);
    CHECK(static_cast<bool>(r.lastSnapshot().state["$enabled"]));
    auto& slider = page.control<juce::Slider>("amount");
    slider.setValue(56, juce::sendNotificationSync);
    CHECK(static_cast<int>(r.lastSnapshot().state["settings"]["amount"]["value"]) == 56);
    success(r.writeState("$enabled", false));
    success(r.writeState("$mode", "a"));
    CHECK(!toggle.getToggleState() && select.getSelectedId() == 1 && slider.getValue() == 56);
    CHECK(page.renders == 6);
    page.control<juce::TextEditor>("alias").setText("June", true);
}

class Knob final : public ComponentAdapter {
public:
    juce::Component& component() override { return slider; }
    void update(const UiNode&, const RenderContext& ctx) override {
        slider.setSliderStyle(juce::Slider::Rotary);
        slider.setName(ctx.activeFormName);
    }
    juce::Slider slider;
};

void extensions(Page& page) {
    auto& r = page.renderer;
    // The language needs the type declarations. Only CustomKnob has a native factory.
    auto spec = juce::JSON::parse(defaultLibrarySpecJson());
    for (const String type : {"CustomKnob", "UnknownWidget"}) {
        var ref(new juce::DynamicObject());
        ref.getDynamicObject()->setProperty("$ref", "#/$defs/" + type);
        spec["schema"]["properties"].getDynamicObject()->setProperty(type, ref);
        spec["schema"]["$defs"].getDynamicObject()->setProperty(type, juce::JSON::parse(R"({"type":"object","properties":{}})"));
    }
    const auto library = juce::JSON::toString(spec, true);
    CHECK(r.setLibrarySpec(library));
    int created = 0;
    RenderContext saved;
    const AdapterFactory factory = [&](const UiNode& node, uint64_t token, const RenderContext& ctx) {
        CHECK(ctx.isLive(token));
        ++created;
        saved = ctx;
        auto adapter = std::make_unique<Knob>();
        adapter->update(node, ctx);
        return adapter;
    };
    r.registry().registerComponent("CustomKnob", factory);
    CHECK(!r.registry().hasComponent("UnknownWidget"));
    success(r.pushChunk(R"(root = Stack([Form("mix", [knob]), other])
knob = CustomKnob()
other = UnknownWidget())", true));
    CHECK(created == 1 && page.component("knob").getName() == "mix");
    CHECK(page.component("other").getName() == "[Unknown component: UnknownWidget]");
    paint(page.component("other"));
    const auto token = page.token("knob");
    success(r.applyPatch(R"(root = Stack([Form("fx", [knob]), other]))"));
    CHECK(created == 1 && saved.isLive(token) && page.component("knob").getName() == "fx");
    CHECK(r.reset().ok);
    CHECK(!saved.isLive(token));
    const int before = page.renders;
    saved.writeState("$late", "stale");
    saved.setField("mix", "CustomKnob", "late", 42);
    saved.triggerAction(0, "Stale", "mix");
    CHECK(page.renders == before && page.events.empty());
    r.registry().registerFallback(factory);
    success(r.pushChunk("root = Stack([other])\nother = UnknownWidget()", true));
    CHECK(created == 2 && dynamic_cast<juce::Slider*>(&page.component("other")));

    RenderContext afterDestruction;
    uint64_t gone = 0;
    {
        RendererComponent temporary(library);
        temporary.registry().registerComponent("CustomKnob", factory);
        success(temporary.pushChunk("root = Stack([knob])\nknob = CustomKnob()", true));
        gone = temporary.reconciler().tokenForId("stmt:knob").value();
        afterDestruction = saved;
    }
    CHECK(!afterDestruction.isLive(gone));
    afterDestruction.writeState("$late", "ignored");
    afterDestruction.setField({}, "CustomKnob", "late", 2);
    afterDestruction.triggerAction(0, "ignored", {});
}

void lifecycle(Page& page) {
    auto& r = page.renderer;
    success(r.pushChunk(R"(root = Stack([a, b, c])
a = Button("Old")
b = Text("B")
c = Slider("c", "C", 0.4))", true));
    const auto a = page.token("a"), b = page.token("b"), c = page.token("c");
    auto* slider = &page.control<juce::Slider>("c");
    const auto delayed = page.control<juce::TextButton>("a").onClick;
    page.control<juce::TextButton>("a").triggerClick();
    success(r.applyPatch("root = Stack([c, a])"));
    CHECK(!r.reconciler().isLive(b) && !r.findAdapterById("stmt:b"));
    CHECK(r.lastMetrics().removed == 1 && r.lastMetrics().reordered > 0);
    CHECK(page.component("c").getY() < page.component("a").getY());
    CHECK(page.component("root").getChildComponent(0) == &page.component("c"));
    CHECK(page.token("a") == a && page.token("c") == c);
    success(r.applyPatch(R"(a = Toggle("choice", "New", true))"));
    CHECK(!r.reconciler().isLive(a) && page.token("a") != a);
    CHECK(r.lastMetrics().replaced == 1);
    CHECK(page.component("a").getParentComponent() == &page.component("root"));
    CHECK(page.control<juce::ToggleButton>("a").getToggleState());
    CHECK(&page.control<juce::Slider>("c") == slider);
    delayed();
    CHECK(page.events.empty());
    paint(page.component("root"));
    CHECK(r.reset().ok && !r.reconciler().isLive(c) && !r.liveAdapterCount());
}

void toolEffects(Page& page) {
    auto& r = page.renderer;
    std::vector<String> order;
    r.onToolFetch = [&](const ToolFetch& request) {
        CHECK(request.tool == "count" && request.statement == "q" && !request.mutation);
        order.push_back("fetch");
        success(r.deliverToolResult(request.id, juce::JSON::parse(R"({"total":42})")));
        success(r.writeState("$name", "done"));
    };
    r.onRenderComplete = [&](const RenderMetrics& metrics, const Snapshot& snapshot) {
        CHECK(metrics.totalNodes == 3 && snapshot.root);
        order.push_back(snapshot.state["$name"].toString());
    };
    success(r.pushChunk(R"($name = "loading"
root = Stack([total, state])
total = Metric("Total", q.total)
state = Text($name)
q = Query("count", {}, {total:0}))", true));
    CHECK((order == std::vector<String>{"fetch", "loading", "loading", "done"}));
    CHECK(page.node("total").getDoubleProp("value") == 42);
    CHECK(page.component("state").getName() == "done");
    r.onToolFetch = nullptr;
    r.onRenderComplete = nullptr;
    CHECK(r.refreshQueries().ok);
    CHECK(!r.deliverToolError(9999, "stale").ok);
}

void hostTeardown(Page&) {
    auto renderer = std::make_unique<RendererComponent>();
    int callbacks = 0;
    renderer->onToolFetch = [&](const ToolFetch& fetch) {
        ++callbacks;
        renderer.reset();
        CHECK(fetch.tool == "count");
    };
    renderer->onRenderComplete = [&](const RenderMetrics&, const Snapshot&) { ++callbacks; };
    success(renderer->pushChunk(R"(root = Stack([Metric("Total", q.total)])
q = Query("count", {}, {total:0}))", true));
    CHECK(!renderer && callbacks == 1);

    renderer = std::make_unique<RendererComponent>();
    renderer->onRenderComplete = [&](const RenderMetrics& metrics, const Snapshot& frame) {
        ++callbacks;
        renderer.reset();
        CHECK(metrics.totalNodes == 1 && frame.root && frame.root->type == "Stack");
    };
    success(renderer->pushChunk("root = Stack([])", true));
    CHECK(!renderer && callbacks == 2);
}

void unboundFields(Page& page) {
    auto& r = page.renderer;
    success(r.pushChunk(R"(root = Stack([Form("mix", [enabled, kind])], "horizontal")
enabled = Toggle("power", "Power", false)
kind = Select("kind", "Kind", ["dry", "wet"], "dry"))", true));
    auto& toggle = page.control<juce::ToggleButton>("enabled");
    auto& combo = page.control<juce::ComboBox>("kind");
    toggle.setToggleState(true, juce::sendNotificationSync);
    combo.setSelectedId(2, juce::sendNotificationSync);
    CHECK(page.renders == 3);
    const auto mix = r.lastSnapshot().state["mix"];
    CHECK(mix["power"]["componentType"].toString() == "Toggle" && static_cast<bool>(mix["power"]["value"]));
    CHECK(mix["kind"]["componentType"].toString() == "Select" && mix["kind"]["value"].toString() == "wet");
    success(r.setField("mix", "Toggle", "power", false));
    CHECK(!toggle.getToggleState() && combo.getSelectedId() == 2);
    auto theme = r.theme();
    theme.accent = juce::Colours::orange;
    r.setTheme(theme);
    CHECK(toggle.findColour(juce::ToggleButton::tickColourId) == theme.accent);
    CHECK(page.renders == 5 && page.events.empty());
}

void malformed(Page& page) {
    auto& r = page.renderer;
    RendererComponent bad("{}");
    CHECK(!bad.isReady() && bad.initError().isNotEmpty() && !bad.pushChunk("root = Stack([])").ok);
    CHECK(bad.setLibrarySpec(defaultLibrarySpecJson()) && bad.isReady());
    RenderContext ctx;
    ctx.isLive = [](uint64_t) { return true; };
    UiNode node;
    node.props = juce::JSON::parse(R"({"name":[],"value":{},"label":false,"rules":"bad","children":[null,{},7],
        "options":[{},false,null,"",{"label":"","value":2}],"rows":[[],null,{},4,["short"]],
        "columns":["",{},false,"missing"],"gap":-9,"padding":1e30,"min":9,"max":-5,"step":-1})");
    for (const auto& type : r.registry().registeredTypes()) {
        node.type = type;
        auto adapter = r.registry().create(node, 1, ctx);
        CHECK(adapter);
        auto& component = adapter->component();
        component.setSize(120, adapter->preferredHeight(120));
        paint(component);
        UiNode empty;
        empty.type = type;
        adapter->update(empty, ctx);
        component.setSize(1, adapter->preferredHeight(1));
        paint(component);
    }
}

void streamingPatchGui(Page& page) {
    auto& r = page.renderer;
    success(r.pushChunk(R"($gain = 0.25
root = Stack([g])
g = Slider("gain", "Gain", $gain, 0, 1, 0.01)
)", true));
    auto* sliderBefore = &page.control<juce::Slider>("g");
    const auto tokenBefore = page.token("g");
    sliderBefore->setValue(0.75, juce::sendNotificationSync);
    CHECK(std::abs(double(r.lastSnapshot().state["$gain"]) - 0.75) < 1e-6);

    // Stream an incremental patch that declares a different $gain default and adds a second slider.
    success(r.pushPatchChunk("$gain = 0.10\n$tone = 0.60\n", false));
    CHECK(&page.control<juce::Slider>("g") == sliderBefore && page.token("g") == tokenBefore);
    success(r.pushPatchChunk("t = Slider(\"tone\", \"Tone\", $tone, 0, 1, 0.01)\nroot = Stack([g, t])\n", true));
    CHECK(&page.control<juce::Slider>("g") == sliderBefore && page.token("g") == tokenBefore);
    CHECK(std::abs(sliderBefore->getValue() - 0.75) < 1e-6);
    CHECK(std::abs(page.control<juce::Slider>("t").getValue() - 0.60) < 1e-6);
    CHECK(r.currentSource().contains("t = Slider"));

    // Start patch A, interrupt mid-stream via cancelPatchStream(), then start patch B:
    // verifies zero patch_buf residue from A leaks into B.
    success(r.pushPatchChunk("c = Text(\"TempA\")\nroot = Stack([g, t, c])\n", false));
    CHECK(r.findAdapterById("stmt:c") != nullptr);
    success(r.cancelPatchStream());
    CHECK(r.findAdapterById("stmt:c") == nullptr);
    CHECK(&page.control<juce::Slider>("g") == sliderBefore && std::abs(sliderBefore->getValue() - 0.75) < 1e-6);

    success(r.pushPatchChunk("d = Text(\"CleanB\")\nroot = Stack([g, t, d])\n", true));
    CHECK(r.findAdapterById("stmt:c") == nullptr && r.findAdapterById("stmt:d") != nullptr);
    CHECK(&page.control<juce::Slider>("g") == sliderBefore && std::abs(sliderBefore->getValue() - 0.75) < 1e-6);
}

using Step = void (*)(Page&);
struct Test {
    const char* name;
    std::vector<Step> steps;
};

// JUCE posts editor changes and triggerClick() to the same FIFO as callAsync.
// Queue each assertion after the real notification, without sleeps or modal loops.
struct Runner {
    std::vector<Test> tests {
        {"streaming reuse", {streaming}},
        {"reactive text", {startTyping, checkTyping, [](Page& p) { CHECK(p.renders == 3); }}},
        {"validation", {invalidEmail, validEmail, checkValidation}},
        {"form actions", {startForm, clickButtons, checkButtons}},
        {"builtins and layout", {allBuiltins, [](Page& p) {
            CHECK(p.renderer.lastSnapshot().state["$user"].toString() == "June" && p.renders == 7);
        }}},
        {"custom and fallback", {extensions}},
        {"removal, reorder and replacement", {lifecycle, [](Page& p) { CHECK(p.events.empty()); }}},
        {"reentrant tool effects", {toolEffects}},
        {"host teardown during callbacks", {hostTeardown}},
        {"unbound form fields and theme", {unboundFields}},
        {"invalid props and recovery", {malformed}},
        {"state-preserving streaming patch", {streamingPatchGui}}
    };
    size_t test = 0, step = 0;
    std::unique_ptr<Page> page;
    int failures = 0;
    bool finished = false;

    void stop() {
        finished = true;
       #if !JUCE_MAC
        juce::MessageManager::getInstance()->stopDispatchLoop();
       #endif
    }

    void next() {
        if (test == tests.size()) {
            stop();
            return;
        }
        const auto& current = tests[test];
        try {
            if (!page)
                page = std::make_unique<Page>();
            current.steps.at(step)(*page);
            if (++step == current.steps.size())
                std::cout << "PASS " << current.name << std::endl;
        } catch (const std::exception& error) {
            std::cerr << "FAIL " << current.name << " " << error.what() << std::endl;
            ++failures;
            step = current.steps.size();
        }
        if (step == current.steps.size()) {
            page.reset();
            step = 0;
            ++test;
        }
        if (!juce::MessageManager::callAsync([this] { next(); })) {
            ++failures;
            stop();
        }
    }
};

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI init;
    Runner runner;
    if (!juce::MessageManager::callAsync([&] { runner.next(); }))
        return 1;
   #if JUCE_MAC
    // A headless executable has no NSApplication. JUCE enqueues messages on
    // the main CFRunLoop, so service that source directly.
    while (!runner.finished) {
        if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 2.0, true) != kCFRunLoopRunHandledSource) {
            std::cerr << "GUI test message loop stopped before completion\n";
            return 1;
        }
    }
   #else
    juce::MessageManager::getInstance()->runDispatchLoop();
   #endif
    return runner.test == runner.tests.size() && runner.failures == 0 ? 0 : 1;
}
