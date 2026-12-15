#include <openui_juce/component_registry.h>

#include <utility>

namespace openui {
namespace {

class UnknownComponent final : public ComponentAdapter, public juce::Component {
public:
    juce::Component& component() override { return *this; }

    void update(const UiNode& node, const RenderContext& ctx) override {
        setName("[Unknown component: " + node.type + "]");
        colour_ = ctx.theme.warning;
        repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto box = getLocalBounds().toFloat().reduced(0.5f);
        if (box.isEmpty())
            return;
        g.setColour(colour_);
        const float dash[] { 5.0f, 4.0f };
        g.drawDashedLine({box.getTopLeft(), box.getTopRight()}, dash, 2);
        g.drawDashedLine({box.getBottomLeft(), box.getBottomRight()}, dash, 2);
        g.drawDashedLine({box.getTopLeft(), box.getBottomLeft()}, dash, 2);
        g.drawDashedLine({box.getTopRight(), box.getBottomRight()}, dash, 2);
        g.setFont(14.0f);
        g.drawText(getName(), getLocalBounds().reduced(10, 0), juce::Justification::centredLeft);
    }

private:
    juce::Colour colour_;
};

} // namespace

void ComponentRegistry::registerComponent(const juce::String& typeName, AdapterFactory factory) {
    if (factory)
        factories_.insert_or_assign(typeName, std::move(factory));
    else
        factories_.erase(typeName);
}

void ComponentRegistry::registerFallback(AdapterFactory factory) {
    fallback_ = std::move(factory);
}

bool ComponentRegistry::hasComponent(const juce::String& typeName) const {
    return factories_.find(typeName) != factories_.end();
}

std::vector<juce::String> ComponentRegistry::registeredTypes() const {
    std::vector<juce::String> types;
    types.reserve(factories_.size());
    for (const auto& entry : factories_)
        types.push_back(entry.first);
    return types;
}

std::unique_ptr<ComponentAdapter> ComponentRegistry::create(const UiNode& node,
                                                            uint64_t token,
                                                            const RenderContext& ctx) const {
    const auto it = factories_.find(node.type);
    if (it != factories_.end())
        if (auto adapter = it->second(node, token, ctx))
            return adapter;
    if (fallback_)
        if (auto adapter = fallback_(node, token, ctx))
            return adapter;

    auto adapter = std::make_unique<UnknownComponent>();
    adapter->update(node, ctx);
    return adapter;
}

ComponentRegistry ComponentRegistry::createDefault() {
    ComponentRegistry registry;
    registerBuiltinComponents(registry);
    return registry;
}

juce::String defaultLibrarySpecJson() {
    // Library::from_text uses property insertion order for positional arguments
    // and reads the literal "$binding<...>" annotations from component signatures.
    return R"spec({
  "id":"openui-juce", "version":"1.0.0", "root":"Stack",
  "schema":{
    "properties":{
      "Stack":{"$ref":"#/$defs/Stack"}, "Row":{"$ref":"#/$defs/Row"},
      "Card":{"$ref":"#/$defs/Card"}, "Form":{"$ref":"#/$defs/Form"},
      "Header":{"$ref":"#/$defs/Header"}, "Text":{"$ref":"#/$defs/Text"},
      "TextContent":{"$ref":"#/$defs/TextContent"}, "Badge":{"$ref":"#/$defs/Badge"},
      "Metric":{"$ref":"#/$defs/Metric"}, "Button":{"$ref":"#/$defs/Button"},
      "TextInput":{"$ref":"#/$defs/TextInput"}, "Input":{"$ref":"#/$defs/Input"},
      "Slider":{"$ref":"#/$defs/Slider"}, "Toggle":{"$ref":"#/$defs/Toggle"},
      "Select":{"$ref":"#/$defs/Select"}, "Table":{"$ref":"#/$defs/Table"},
      "List":{"$ref":"#/$defs/List"}, "ErrorBanner":{"$ref":"#/$defs/ErrorBanner"}
    },
    "$defs":{
      "Children":{"type":"array","items":{"anyOf":[
        {"$ref":"#/$defs/Stack"},{"$ref":"#/$defs/Row"},{"$ref":"#/$defs/Card"},
        {"$ref":"#/$defs/Form"},{"$ref":"#/$defs/Header"},{"$ref":"#/$defs/Text"},
        {"$ref":"#/$defs/TextContent"},{"$ref":"#/$defs/Badge"},{"$ref":"#/$defs/Metric"},
        {"$ref":"#/$defs/Button"},{"$ref":"#/$defs/TextInput"},{"$ref":"#/$defs/Input"},
        {"$ref":"#/$defs/Slider"},{"$ref":"#/$defs/Toggle"},{"$ref":"#/$defs/Select"},
        {"$ref":"#/$defs/Table"},{"$ref":"#/$defs/List"},{"$ref":"#/$defs/ErrorBanner"}
      ]}},
      "ActionExpression":{"anyOf":[
        {"type":"object","properties":{"type":{"type":"string","const":"open_url"},"url":{"type":"string"}},"required":["type","url"]},
        {"type":"object","properties":{"type":{"type":"string","const":"continue_conversation"},"context":{}},"required":["type"]},
        {"type":"object","properties":{"type":{"type":"string"},"params":{"type":"object"}},"required":["type"]}
      ]},
      "Stack":{"type":"object","properties":{
        "children":{"$ref":"#/$defs/Children"},"direction":{"type":"string"},
        "gap":{"type":"number"},"padding":{"type":"number"}},"required":["children"]},
      "Row":{"type":"object","properties":{
        "children":{"$ref":"#/$defs/Children"},"gap":{"type":"number"}},"required":["children"]},
      "Card":{"type":"object","properties":{
        "children":{"$ref":"#/$defs/Children"},"title":{"type":"string"},"subtitle":{"type":"string"}},"required":["children"]},
      "Form":{"type":"object","properties":{
        "name":{"type":"string"},"children":{"$ref":"#/$defs/Children"},"title":{"type":"string"}},"required":["name","children"]},
      "Header":{"type":"object","properties":{
        "title":{"type":"string"},"subtitle":{"type":"string"}},"required":["title"]},
      "Text":{"type":"object","properties":{
        "text":{"type":"string"},"variant":{"type":"string"}},"required":["text"]},
      "TextContent":{"type":"object","properties":{
        "text":{"type":"string"},"variant":{"type":"string"}},"required":["text"]},
      "Badge":{"type":"object","properties":{
        "label":{"type":"string"},"tone":{"type":"string"}},"required":["label"]},
      "Metric":{"type":"object","properties":{
        "label":{"type":"string"},"value":{"anyOf":[{"type":"number"},{"type":"string"}]},
        "delta":{"anyOf":[{"type":"number"},{"type":"string"}]}},"required":["label","value"]},
      "Button":{"type":"object","properties":{
        "label":{"type":"string"},"action":{"$ref":"#/$defs/ActionExpression"},
        "variant":{"type":"string"},"disabled":{"type":"boolean"}},"required":["label"]},
      "TextInput":{"type":"object","properties":{
        "name":{"type":"string"},"label":{"type":"string"},"placeholder":{"type":"string"},
        "value":{"type":"string"},"rules":{"type":"object"},"multiline":{"type":"boolean"}},"required":["name"]},
      "Input":{"type":"object","properties":{
        "name":{"type":"string"},"label":{"type":"string"},"placeholder":{"type":"string"},
        "value":{"type":"string"},"rules":{"type":"object"},"multiline":{"type":"boolean"}},"required":["name"]},
      "Slider":{"type":"object","properties":{
        "name":{"type":"string"},"label":{"type":"string"},"value":{"type":"number"},
        "min":{"type":"number"},"max":{"type":"number"},"step":{"type":"number"},"unit":{"type":"string"}},"required":["name"]},
      "Toggle":{"type":"object","properties":{
        "name":{"type":"string"},"label":{"type":"string"},"value":{"type":"boolean"}},"required":["name"]},
      "Select":{"type":"object","properties":{
        "name":{"type":"string"},"label":{"type":"string"},"options":{"type":"array","items":{"anyOf":[
          {"type":"string"},{"type":"object","properties":{"label":{"type":"string"},"value":{}},"required":["label","value"]}
        ]}},"value":{}},"required":["name"]},
      "Table":{"type":"object","properties":{
        "columns":{"type":"array"},"rows":{"type":"array"},"title":{"type":"string"}},"required":["columns","rows"]},
      "List":{"type":"object","properties":{"children":{"type":"array"}},"required":["children"]},
      "ErrorBanner":{"type":"object","properties":{
        "message":{"type":"string"},"title":{"type":"string"}},"required":["message"]}
    },
    "actions":{
      "CopyToClipboard":{"params":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}}
    }
  },
  "components":{
    "Stack":{"signature":"Stack(children: any[], direction?: string, gap?: number, padding?: number)"},
    "Row":{"signature":"Row(children: any[], gap?: number)"},
    "Card":{"signature":"Card(children: any[], title?: string, subtitle?: string)"},
    "Form":{"signature":"Form(name: string, children: any[], title?: string)"},
    "Header":{"signature":"Header(title: string, subtitle?: string)"},
    "Text":{"signature":"Text(text: string, variant?: string)"},
    "TextContent":{"signature":"TextContent(text: string, variant?: string)"},
    "Badge":{"signature":"Badge(label: string, tone?: string)"},
    "Metric":{"signature":"Metric(label: string, value: number | string, delta?: number | string)"},
    "Button":{"signature":"Button(label: string, action?: ActionExpression, variant?: string, disabled?: boolean)"},
    "TextInput":{"signature":"TextInput(name: string, label?: string, placeholder?: string, value?: $binding<string>, rules?: {}, multiline?: boolean)"},
    "Input":{"signature":"Input(name: string, label?: string, placeholder?: string, value?: $binding<string>, rules?: {}, multiline?: boolean)"},
    "Slider":{"signature":"Slider(name: string, label?: string, value?: $binding<number>, min?: number, max?: number, step?: number, unit?: string)"},
    "Toggle":{"signature":"Toggle(name: string, label?: string, value?: $binding<boolean>)"},
    "Select":{"signature":"Select(name: string, label?: string, options?: any[], value?: $binding<string>)"},
    "Table":{"signature":"Table(columns: any[], rows: any[], title?: string)"},
    "List":{"signature":"List(children: any[])"},
    "ErrorBanner":{"signature":"ErrorBanner(message: string, title?: string)"}
  },
  "actions":{"CopyToClipboard":{"signature":"CopyToClipboard(text: string)"}}
})spec";
}

} // namespace openui
