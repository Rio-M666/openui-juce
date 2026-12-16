#include <openui_juce/component_registry.h>
#include <openui_juce/session.h>

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>

namespace openui {
namespace {

using juce::Colour;
using juce::Font;
using juce::Graphics;
using juce::String;
using juce::var;
using Rect = juce::Rectangle<int>;

Font font(float height, bool bold = false) {
    return Font(juce::FontOptions(height, bold ? Font::bold : Font::plain));
}

bool numeric(const var& value) {
    return value.isInt() || value.isInt64() || value.isDouble();
}

String display(const var& value) {
    if (value.isBool())
        return static_cast<bool>(value) ? "true" : "false";
    if (value.isString() || numeric(value))
        return value.toString();
    if (value.isArray() || value.getDynamicObject())
        return juce::JSON::toString(value, true);
    return {};
}

int pixels(double value) {
    return std::isfinite(value) ? juce::roundToInt(juce::jlimit(0.0, 1024.0, value)) : 0;
}

void panel(Graphics& g, Rect bounds, float radius, Colour fill, Colour border) {
    const auto box = bounds.toFloat().reduced(0.5f);
    if (box.isEmpty())
        return;
    g.setColour(fill);
    g.fillRoundedRectangle(box, radius);
    g.setColour(border);
    g.drawRoundedRectangle(box, radius, 1.0f);
}

void line(Graphics& g, Rect area, const String& text, Colour colour, float size, bool bold = false,
          juce::Justification align = juce::Justification::centredLeft) {
    if (area.isEmpty() || text.isEmpty())
        return;
    g.setColour(colour);
    g.setFont(font(size, bold));
    g.drawText(text, area, align);
}

class NativeAdapter : public ComponentAdapter, public juce::Component {
public:
    juce::Component& component() override { return *this; }

protected:
    Theme theme_;
};

class Container final : public NativeAdapter {
public:
    bool isContainer() const override { return true; }
    String formScopeName() const override { return form_; }

    void update(const UiNode& node, const RenderContext& ctx) override {
        theme_ = ctx.theme;
        card_ = node.type == "Card";
        horizontal_ = node.type == "Row" || (node.type == "Stack" && node.getStringProp("direction") == "horizontal");
        gap_ = pixels(node.getDoubleProp("gap", theme_.defaultGap));
        padding_ = card_ ? pixels(theme_.cardPadding) : pixels(node.getDoubleProp("padding"));
        form_ = node.type == "Form" ? node.getStringProp("name") : String{};
        title_ = node.getStringProp("title");
        subtitle_ = node.getStringProp("subtitle");
        items_.clear();
        if (node.type == "List" && node.children.empty()) {
            const auto data = node.getProp(node.hasProp("items") ? "items" : "children");
            if (const auto* array = data.getArray())
                for (const auto& item : *array)
                    items_.add(item["label"].isString() ? item["label"].toString() : display(item));
        }
        repaint();
    }

    void setChildren(const std::vector<ComponentAdapter*>& children) override {
        // Old adapter pointers may already be invalid. Only inspect attached JUCE children.
        std::vector<juce::Component*> components;
        for (auto* child : children)
            components.push_back(&child->component());
        for (int i = getNumChildComponents(); --i >= 0;)
            if (std::find(components.begin(), components.end(), getChildComponent(i)) == components.end())
                removeChildComponent(i);

        children_ = children;
        for (auto* child : components)
            if (child->getParentComponent() != this)
                addAndMakeVisible(child);
        // Match tab/paint order without breaking mouse capture.
        for (int i = 0; i < static_cast<int>(components.size()); ++i)
            if (getChildComponent(i) != components[i])
                components[i]->toBehind(getChildComponent(i));
    }

    int preferredHeight(int width) const override { return layout(width, false); }
    void resized() override { layout(getWidth(), true); }

    void paint(Graphics& g) override {
        if (card_)
            panel(g, getLocalBounds(), theme_.cornerRadius, theme_.surface, theme_.border);
        auto area = getLocalBounds().reduced(padding_);
        if (title_.isNotEmpty())
            line(g, area.removeFromTop(24), title_, theme_.textPrimary, 17, true);
        if (subtitle_.isNotEmpty())
            line(g, area.removeFromTop(20), subtitle_, theme_.textMuted, 14);
        for (const auto& item : items_) {
            auto row = area.removeFromTop(itemHeight);
            if (!g.clipRegionIntersects(row))
                continue;
            g.setColour(theme_.accent);
            g.fillEllipse(static_cast<float>(row.getX() + 4), static_cast<float>(row.getCentreY() - 2), 4, 4);
            row.removeFromLeft(18);
            line(g, row, item, theme_.textPrimary, 15);
        }
    }

private:
    int layout(int width, bool place) const {
        const int count = static_cast<int>(children_.size());
        const int inner = juce::jmax(0, width - 2 * padding_);
        int top = padding_ + (title_.isEmpty() ? 0 : 24) + (subtitle_.isEmpty() ? 0 : 20);
        if (count && top > padding_)
            top += gap_;
        int height = items_.size() * itemHeight;
        int left = padding_;
        for (int i = 0; i < count; ++i) {
            auto& child = *children_[i];
            const auto gap = horizontal_ ? juce::jmin(gap_, inner / count) : gap_;
            const int available = horizontal_ ? juce::jmax(0, inner - gap * (count - 1)) : inner;
            const int w = horizontal_ ? available / count + (i < available % count ? 1 : 0) : inner;
            const int h = juce::jmax(1, child.preferredHeight(w));
            if (place) {
                auto& c = child.component();
                const Rect bounds(left, horizontal_ ? top : top + height, w, h);
                if (c.getBounds() != bounds)
                    c.setBounds(bounds);
                else if (child.isContainer())
                    c.resized();
            }
            if (horizontal_) {
                left += w + gap;
                height = juce::jmax(height, h);
            } else {
                height += h + (i + 1 < count ? gap : 0);
            }
        }
        return juce::jmax(1, top + height + padding_);
    }

    static constexpr int itemHeight = 29;
    std::vector<ComponentAdapter*> children_;
    juce::StringArray items_;
    String form_, title_, subtitle_;
    bool card_ = false, horizontal_ = false;
    int gap_ = 0, padding_ = 0;
};

class TextBlock final : public NativeAdapter {
public:
    void update(const UiNode& node, const RenderContext& ctx) override {
        const auto variant = node.getStringProp("variant");
        const bool nextError = node.type == "ErrorBanner";
        const bool header = node.type == "Header";
        const auto title = node.getStringProp("title");
        const auto text = node.getStringProp(header ? "subtitle" : nextError ? "message" : "text");
        const bool unchanged = initialized_
            && error_ == nextError
            && header_ == header
            && lastVariant_ == variant
            && lastTitle_ == title
            && lastText_ == text
            && theme_.textPrimary == ctx.theme.textPrimary
            && theme_.textMuted == ctx.theme.textMuted
            && theme_.danger == ctx.theme.danger;
        theme_ = ctx.theme;
        if (unchanged)
            return;

        initialized_ = true;
        error_ = nextError;
        header_ = header;
        lastVariant_ = variant;
        lastTitle_ = title;
        lastText_ = text;
        setName(header ? title : text);
        content_.clear();
        content_.setLineSpacing(2.0f);
        if (title.isNotEmpty())
            content_.append(title + (text.isEmpty() ? "" : "\n"), font(header ? 24 : 16, true),
                            error_ ? theme_.danger : theme_.textPrimary);
        auto face = font(15);
        auto colour = theme_.textPrimary;
        if (variant == "title")
            face = font(24, true);
        else if (variant == "heading")
            face = font(18, true);
        else if (variant == "code")
            face = Font(juce::FontOptions(Font::getDefaultMonospacedFontName(), 14, Font::plain));
        else if (header || variant == "caption" || variant == "muted") {
            face = font(variant == "caption" ? 12.5f : 14.0f);
            colour = theme_.textMuted;
        }
        content_.append(text, face, colour);
        cachedWidth_ = -1;
        repaint();
    }

    int preferredHeight(int width) const override {
        measure(width);
        return juce::jmax(18, static_cast<int>(std::ceil(layout_.getHeight()))) + 2 * inset();
    }

    void paint(Graphics& g) override {
        if (error_)
            panel(g, getLocalBounds(), theme_.cornerRadius, theme_.danger.withAlpha(0.10f), theme_.danger);
        measure(getWidth());
        layout_.draw(g, getLocalBounds().reduced(inset()).toFloat());
    }

private:
    int inset() const { return error_ ? 12 : 2; }
    void measure(int width) const {
        width = juce::jmax(1, width - 2 * inset());
        if (cachedWidth_ != width) {
            layout_.createLayout(content_, static_cast<float>(width));
            cachedWidth_ = width;
        }
    }

    juce::AttributedString content_;
    mutable juce::TextLayout layout_;
    mutable int cachedWidth_ = -1;
    bool initialized_ = false;
    bool error_ = false;
    bool header_ = false;
    String lastVariant_, lastTitle_, lastText_;
};

class Badge final : public NativeAdapter {
public:
    void update(const UiNode& node, const RenderContext& ctx) override {
        theme_ = ctx.theme;
        setName(node.getStringProp("label"));
        const auto tone = node.getStringProp("tone");
        colour_ = tone == "accent" ? theme_.accent : tone == "warn" ? theme_.warning
                : tone == "danger" ? theme_.danger : theme_.textMuted;
        repaint();
    }

    int preferredHeight(int) const override { return 24; }
    int preferredWidth() const override { return 22 + juce::GlyphArrangement::getStringWidthInt(font(13, true), getName()); }

    void paint(Graphics& g) override {
        const auto box = getLocalBounds().withWidth(juce::jmin(getWidth(), preferredWidth()));
        panel(g, box, 12.0f, colour_.withAlpha(0.12f), colour_.withAlpha(0.38f));
        line(g, box.reduced(6, 0), getName(), colour_, 13, true, juce::Justification::centred);
    }

private:
    Colour colour_;
};

class Metric final : public NativeAdapter {
public:
    void update(const UiNode& node, const RenderContext& ctx) override {
        theme_ = ctx.theme;
        setName(node.getStringProp("label"));
        value_ = display(node.getProp("value"));
        delta_ = display(node.getProp("delta"));
        repaint();
    }

    int preferredHeight(int) const override { return 82; }

    void paint(Graphics& g) override {
        panel(g, getLocalBounds(), theme_.cornerRadius, theme_.surfaceRaised, theme_.border);
        auto area = getLocalBounds().reduced(14, 10);
        line(g, area.removeFromTop(22), getName(), theme_.textMuted, 14);
        if (delta_.isNotEmpty()) {
            const int width = juce::jmin(area.getWidth() / 2, 8 + juce::GlyphArrangement::getStringWidthInt(font(14, true), delta_));
            line(g, area.removeFromRight(width), delta_, delta_.startsWithChar('-') ? theme_.danger : theme_.accent,
                 14, true, juce::Justification::centredRight);
        }
        line(g, area, value_, theme_.textPrimary, 27, true);
    }

private:
    String value_, delta_;
};

class Table final : public NativeAdapter {
public:
    void update(const UiNode& node, const RenderContext& ctx) override {
        theme_ = ctx.theme;
        setName(node.getStringProp("title"));
        columns_.clear();
        const auto columns = node.getProp("columns");
        if (const auto* list = columns.getArray()) {
            for (const auto& item : *list) {
                const auto key = item.isString() ? item.toString() : item["key"].toString();
                columns_.push_back({key, item["label"].isString() ? item["label"].toString() : key});
            }
        }
        rows_ = node.getProp("rows");
        repaint();
    }

    int preferredHeight(int) const override {
        return (getName().isEmpty() ? 0 : rowHeight) + (rows_.size() + 1) * rowHeight + 2;
    }

    void paint(Graphics& g) override {
        auto area = getLocalBounds();
        if (getName().isNotEmpty())
            line(g, area.removeFromTop(rowHeight), getName(), theme_.textPrimary, 16, true);
        panel(g, area, theme_.cornerRadius, theme_.surface, theme_.border);
        area.reduce(1, 1);
        const int count = static_cast<int>(columns_.size());
        if (!count)
            return;

        const auto clip = g.getClipBounds();
        const int start = juce::jmax(0, (clip.getY() - area.getY()) / rowHeight);
        for (int i = start; i <= rows_.size(); ++i) {
            const auto y = area.getY() + i * rowHeight;
            if (y >= clip.getBottom())
                break;
            Rect row(area.getX(), y, area.getWidth(), rowHeight);
            if (i % 2 == 0) {
                g.setColour(i == 0 ? theme_.surfaceRaised : theme_.surfaceRaised.withAlpha(0.48f));
                g.fillRect(row.reduced(2, 0));
            }
            const var data = i == 0 ? var{} : rows_[i - 1];
            for (int j = 0; j < count; ++j) {
                const auto& column = columns_[j];
                auto cell = row.removeFromLeft(row.getWidth() / (count - j));
                String text;
                if (i == 0)
                    text = column.label;
                else if (data.isArray() && j < data.size())
                    text = display(data[j]);
                else if (data.getDynamicObject() && column.key.isNotEmpty())
                    text = display(data.getProperty(column.key, {}));
                line(g, cell.reduced(10, 0), text, i ? theme_.textPrimary : theme_.textMuted, 14, i == 0);
            }
        }
    }

private:
    static constexpr int rowHeight = 32;
    struct Column { String key, label; };
    std::vector<Column> columns_;
    var rows_;
};

class Control : public NativeAdapter {
public:
    explicit Control(uint64_t token) : token_(token) {}

    void update(const UiNode& node, const RenderContext& ctx) final {
        const juce::ScopedValueSetter<bool> updating(programmaticUpdate_, true);
        ctx_ = ctx;
        theme_ = ctx.theme;
        type_ = node.type;
        name_ = node.getStringProp("name");
        label_ = node.getStringProp("label");
        setName(label_.isNotEmpty() ? label_ : name_);
        const auto* binding = node.getBinding("value");
        if (!binding && type_ == "Toggle")
            binding = node.getBinding("checked");
        target_ = binding ? binding->target : String{};
        const auto value = binding ? binding->value : node.getProp(type_ == "Toggle" && node.hasProp("checked") ? "checked" : "value");
        sync(node, value);
        resized();
        repaint();
    }

protected:
    virtual void sync(const UiNode& node, const var& value) = 0;

    template <typename Fn>
    auto onUserChange(Fn fn) {
        return [safe = SafePointer<Control>(this), fn = std::move(fn)] {
            if (safe && !safe->programmaticUpdate_ && safe->ctx_.isLive && safe->ctx_.isLive(safe->token_))
                fn();
        };
    }

    void commit(var value) const {
        // Copy before calling out: the new snapshot may replace this very control.
        const auto ctx = ctx_;
        if (target_.isNotEmpty() && ctx.writeState)
            ctx.writeState(target_, value);
        else if (name_.isNotEmpty() && ctx.setField)
            ctx.setField(ctx.activeFormName, type_, name_, value);
    }

    int captionHeight() const { return label_.isEmpty() ? 0 : 23; }

    void paint(Graphics& g) override {
        line(g, getLocalBounds().removeFromTop(captionHeight()), label_, theme_.textPrimary, 14, true);
    }

    RenderContext ctx_;
    String label_;

private:
    const uint64_t token_;
    bool programmaticUpdate_ = false;
    String target_, name_, type_;
};

class Button final : public Control {
public:
    explicit Button(uint64_t token) : Control(token) {
        addAndMakeVisible(button_);
        button_.onClick = onUserChange([this] {
            const auto ctx = ctx_;
            if (button_.isEnabled() && ctx.triggerAction)
                ctx.triggerAction(plan_, label_, ctx.activeFormName);
        });
    }

    void resized() override { button_.setBounds(getLocalBounds()); }
    void paint(Graphics&) override {}

private:
    void sync(const UiNode& node, const var&) override {
        const auto* action = node.getAction("action");
        plan_ = action ? action->planId : 0;
        const auto variant = node.getStringProp("variant");
        const bool secondary = variant == "secondary";
        const auto fill = secondary ? theme_.surfaceRaised : variant == "danger" ? theme_.danger : theme_.accent;
        const auto text = secondary ? theme_.textPrimary : theme_.accentText;
        button_.setButtonText(label_);
        button_.setEnabled(!node.getBoolProp("disabled"));
        button_.setColour(juce::TextButton::buttonColourId, fill);
        button_.setColour(juce::TextButton::buttonOnColourId, fill.brighter(0.1f));
        button_.setColour(juce::TextButton::textColourOffId, text);
        button_.setColour(juce::TextButton::textColourOnId, text);
        button_.setColour(juce::ComboBox::outlineColourId, secondary ? theme_.border : fill);
    }

    juce::TextButton button_;
    uint64_t plan_ = 0;
};

class TextInput final : public Control {
public:
    explicit TextInput(uint64_t token) : Control(token) {
        addAndMakeVisible(editor_);
        editor_.setFont(font(15));
        editor_.setIndents(9, 5);
        addChildComponent(error_);
        error_.setComponentID("validation-error");
        error_.setFont(font(13));
        error_.setBorderSize(juce::BorderSize<int>(0));
        editor_.onTextChange = onUserChange([this] {
            const auto text = editor_.getText();
            if (text == lastText_)
                return;
            touched_ = true;
            lastText_ = text;
            validate(text);
            commit(text);
        });
    }

    int preferredHeight(int) const override {
        return captionHeight() + editorHeight() + (rules_.getDynamicObject() ? 20 : 0);
    }

    void resized() override {
        auto area = getLocalBounds();
        area.removeFromTop(captionHeight());
        editor_.setBounds(area.removeFromTop(editorHeight()));
        error_.setBounds(area);
    }

private:
    int editorHeight() const { return editor_.isMultiLine() ? 88 : 34; }

    void validate(const String& text) {
        // Don't flash required-field errors on untouched empty inputs before the user interacts.
        if (!touched_ && text.isEmpty()) {
            error_.setText({}, juce::dontSendNotification);
            error_.setVisible(false);
            editor_.setColour(juce::TextEditor::outlineColourId, theme_.border);
            editor_.setColour(juce::TextEditor::focusedOutlineColourId, theme_.accent);
            return;
        }
        const auto result = rules_.getDynamicObject() ? Session::validateRules(text, rules_) : ValidationResult{};
        error_.setText(result.error, juce::dontSendNotification);
        error_.setVisible(!result.valid);
        editor_.setColour(juce::TextEditor::outlineColourId, result.valid ? theme_.border : theme_.danger);
        editor_.setColour(juce::TextEditor::focusedOutlineColourId, result.valid ? theme_.accent : theme_.danger);
    }

    void sync(const UiNode& node, const var& value) override {
        using Editor = juce::TextEditor;
        rules_ = node.getProp("rules");
        editor_.setName(getName());
        editor_.setColour(Editor::backgroundColourId, theme_.background);
        editor_.setColour(Editor::textColourId, theme_.textPrimary);
        editor_.setColour(Editor::highlightColourId, theme_.accent.withAlpha(0.32f));
        editor_.setColour(Editor::highlightedTextColourId, theme_.textPrimary);
        editor_.setColour(juce::CaretComponent::caretColourId, theme_.accent);
        editor_.setTextToShowWhenEmpty(node.getStringProp("placeholder"), theme_.textMuted);
        error_.setColour(juce::Label::textColourId, theme_.danger);
        if (!editor_.hasKeyboardFocus(true)) {
            const auto multiline = node.getBoolProp("multiline");
            editor_.setMultiLine(multiline, true);
            editor_.setReturnKeyStartsNewLine(multiline);
            lastText_ = value.isString() ? value.toString() : String{};
            if (!multiline)
                lastText_ = lastText_.replaceCharacters("\r\n", "  ");
            if (editor_.getText() != lastText_)
                editor_.setText(lastText_, false);
        }
        validate(editor_.getText());
    }

    juce::TextEditor editor_;
    juce::Label error_;
    String lastText_;
    var rules_;
    bool touched_ = false;
};

class Slider final : public Control {
public:
    explicit Slider(uint64_t token) : Control(token) {
        addAndMakeVisible(slider_);
        slider_.setSliderStyle(juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        slider_.setNumDecimalPlacesToDisplay(4);
        slider_.setScrollWheelEnabled(false);
        slider_.onValueChange = onUserChange([this] {
            const auto value = slider_.getValue();
            if (value == lastValue_)
                return;
            lastValue_ = value;
            repaint();
            commit(value);
        });
    }

    int preferredHeight(int) const override { return 54; }

    void paint(Graphics& g) override {
        auto top = getLocalBounds().removeFromTop(23);
        auto value = juce::String(slider_.getValue(), 4).trimCharactersAtEnd("0").trimCharactersAtEnd(".");
        if (unit_.isNotEmpty())
            value += " " + unit_;
        const auto width = juce::GlyphArrangement::getStringWidthInt(font(14, true), value) + 6;
        line(g, top.removeFromRight(juce::jmin(top.getWidth(), width)), value, theme_.accent, 14, true,
             juce::Justification::centredRight);
        line(g, top, label_, theme_.textPrimary, 14, true);
    }

    void resized() override { slider_.setBounds(getLocalBounds().withTrimmedTop(23)); }

private:
    void sync(const UiNode& node, const var& value) override {
        slider_.setName(getName());
        slider_.setColour(juce::Slider::backgroundColourId, theme_.border);
        slider_.setColour(juce::Slider::trackColourId, theme_.accent.withAlpha(0.72f));
        slider_.setColour(juce::Slider::thumbColourId, theme_.accent);
        unit_ = node.getStringProp("unit");
        if (slider_.isMouseButtonDown())
            return;

        auto lo = node.getDoubleProp("min", 0);
        auto hi = node.getDoubleProp("max", 1);
        if (!(lo < hi) || !std::isfinite(hi - lo)) {
            lo = 0;
            hi = 1;
        }
        auto step = node.getDoubleProp("step");
        if (!(step > 0 && step <= hi - lo) || !std::isfinite((hi - lo) / step))
            step = 0;
        if (slider_.getMinimum() != lo || slider_.getMaximum() != hi || slider_.getInterval() != step)
            slider_.setRange(lo, hi, step);
        const double number = numeric(value) ? static_cast<double>(value) : lo;
        slider_.setValue(std::isfinite(number) ? juce::jlimit(lo, hi, number) : lo, juce::dontSendNotification);
        lastValue_ = slider_.getValue();
    }

    juce::Slider slider_;
    String unit_;
    double lastValue_ = 0;
};

class Toggle final : public Control {
public:
    explicit Toggle(uint64_t token) : Control(token) {
        addAndMakeVisible(toggle_);
        toggle_.onClick = onUserChange([this] { commit(toggle_.getToggleState()); });
    }

    void resized() override { toggle_.setBounds(getLocalBounds()); }
    void paint(Graphics&) override {}

private:
    void sync(const UiNode&, const var& value) override {
        toggle_.setButtonText(getName());
        toggle_.setColour(juce::ToggleButton::textColourId, theme_.textPrimary);
        toggle_.setColour(juce::ToggleButton::tickColourId, theme_.accent);
        toggle_.setColour(juce::ToggleButton::tickDisabledColourId, theme_.border);
        toggle_.setToggleState(value.isBool() && static_cast<bool>(value), juce::dontSendNotification);
    }

    juce::ToggleButton toggle_;
};

class Select final : public Control {
public:
    explicit Select(uint64_t token) : Control(token) {
        addAndMakeVisible(combo_);
        combo_.onChange = onUserChange([this] {
            const int id = combo_.getSelectedId();
            if (id != lastId_ && id > 0 && id <= values_.size()) {
                lastId_ = id;
                commit(values_[id - 1]);
            }
        });
    }

    int preferredHeight(int) const override { return captionHeight() + 34; }

    void resized() override { combo_.setBounds(getLocalBounds().withTrimmedTop(captionHeight())); }

private:
    void sync(const UiNode& node, const var& value) override {
        using Box = juce::ComboBox;
        combo_.setName(getName());
        combo_.setColour(Box::backgroundColourId, theme_.surfaceRaised);
        combo_.setColour(Box::textColourId, theme_.textPrimary);
        combo_.setColour(Box::outlineColourId, theme_.border);
        combo_.setColour(Box::focusedOutlineColourId, theme_.accent);
        combo_.setColour(Box::arrowColourId, theme_.accent);
        juce::StringArray labels;
        values_.clear();
        const auto options = node.getProp("options");
        if (const auto* array = options.getArray()) {
            for (const auto& option : *array) {
                const auto v = option.isString() ? option : option["value"];
                if (!v.isString() && !v.isBool() && !numeric(v))
                    continue;
                const auto label = option["label"].isString() ? option["label"].toString() : display(v);
                if (label.isEmpty())
                    continue;
                labels.add(label);
                values_.add(v);
            }
        }
        if (labels_ != labels) {
            labels_ = std::move(labels);
            combo_.clear(juce::dontSendNotification);
            combo_.addItemList(labels_, 1);
        }
        lastId_ = 0;
        for (int i = 0; i < values_.size(); ++i) {
            const auto& v = values_.getReference(i);
            if (v.equalsWithSameType(value) || (numeric(v) && numeric(value) && v == value)) {
                lastId_ = i + 1;
                break;
            }
        }
        combo_.setSelectedId(lastId_, juce::dontSendNotification);
    }

    juce::ComboBox combo_;
    juce::StringArray labels_;
    juce::Array<var> values_;
    int lastId_ = 0;
};

template <typename Adapter>
void install(ComponentRegistry& registry, std::initializer_list<const char*> types) {
    for (const auto* type : types) {
        registry.registerComponent(type, [](const UiNode& node, uint64_t token, const RenderContext& ctx) {
            std::unique_ptr<Adapter> adapter;
            if constexpr (std::is_base_of_v<Control, Adapter>)
                adapter = std::make_unique<Adapter>(token);
            else
                adapter = std::make_unique<Adapter>();
            adapter->update(node, ctx);
            return adapter;
        });
    }
}

} // namespace

void registerBuiltinComponents(ComponentRegistry& registry) {
    install<Container>(registry, {"Stack", "Row", "Card", "Form", "List"});
    install<TextBlock>(registry, {"Header", "Text", "TextContent", "ErrorBanner"});
    install<Badge>(registry, {"Badge"});
    install<Metric>(registry, {"Metric"});
    install<Table>(registry, {"Table"});
    install<Button>(registry, {"Button"});
    install<TextInput>(registry, {"TextInput", "Input"});
    install<Slider>(registry, {"Slider"});
    install<Toggle>(registry, {"Toggle"});
    install<Select>(registry, {"Select"});
}

} // namespace openui
