#include <openui_juce/openui_juce.h>

#include <iostream>
#include <stdexcept>

namespace {

// Minimal custom native component registered by a third-party host application.
class StatusPill final : public openui::ComponentAdapter, public juce::Component {
public:
    juce::Component& component() override { return *this; }
    int preferredHeight(int) const override { return 30; }

    void update(const openui::UiNode& node, const openui::RenderContext& ctx) override {
        theme_ = ctx.theme;
        text_ = node.getStringProp("text", "OK");
        setName(text_);
        repaint();
    }

    void paint(juce::Graphics& g) override {
        g.setColour(theme_.accent.withAlpha(0.18f));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.0f);
        g.setColour(theme_.accent);
        g.drawText(text_, getLocalBounds(), juce::Justification::centred);
    }

private:
    openui::Theme theme_;
    juce::String text_;
};

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI init;

    const juce::String spec = R"spec({
      "id": "external-host",
      "version": "1.0.0",
      "root": "Stack",
      "schema": {
        "properties": {
          "Stack": { "$ref": "#/$defs/Stack" },
          "Text": { "$ref": "#/$defs/Text" },
          "StatusPill": { "$ref": "#/$defs/StatusPill" }
        },
        "$defs": {
          "Stack": {
            "type": "object",
            "properties": { "children": { "type": "array", "items": {} } },
            "required": ["children"]
          },
          "Text": {
            "type": "object",
            "properties": { "text": { "type": "string" } },
            "required": ["text"]
          },
          "StatusPill": {
            "type": "object",
            "properties": { "text": { "type": "string" } },
            "required": ["text"]
          }
        }
      }
    })spec";

    openui::ComponentRegistry reg = openui::ComponentRegistry::createDefault();
    reg.registerComponent("StatusPill", [](const openui::UiNode& node, uint64_t, const openui::RenderContext& ctx) {
        auto pill = std::make_unique<StatusPill>();
        pill->update(node, ctx);
        return pill;
    });

    openui::RendererComponent renderer(spec, std::move(reg));
    renderer.setBounds(0, 0, 640, 360);
    if (!renderer.isReady()) {
        std::cerr << "Init failed: " << renderer.initError() << "\n";
        return 1;
    }

    const auto s1 = renderer.pushChunk("root = Stack([pill, note])\npill = StatusPill(\"Connected\")\n", false);
    if (!s1.ok || !renderer.findAdapterById("stmt:pill"))
        return 2;
    auto* pillPtr = &renderer.findAdapterById("stmt:pill")->component();

    const auto s2 = renderer.pushChunk("note = Text(\"External JUCE host integration verified.\")\n", true);
    if (!s2.ok || !s2.problems.empty())
        return 3;
    if (!renderer.findAdapterById("stmt:pill") || &renderer.findAdapterById("stmt:pill")->component() != pillPtr)
        return 4;

    std::cout << "PASS external-consumer integration test (nodes="
              << renderer.lastMetrics().totalNodes
              << ", reused=" << renderer.lastMetrics().reused << ")\n";
    return 0;
}
