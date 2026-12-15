#pragma once

#include <openui_juce/types.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace openui {

struct Theme {
    juce::Colour background    {0xff0f141a};
    juce::Colour surface       {0xff171f28};
    juce::Colour surfaceRaised {0xff1e2834};
    juce::Colour border        {0xff2c3b4d};
    juce::Colour accent        {0xff38d9a9};
    juce::Colour accentText    {0xff091318};
    juce::Colour textPrimary   {0xffe6edf3};
    juce::Colour textMuted     {0xff8b9eb0};
    juce::Colour warning       {0xfff59f00};
    juce::Colour danger        {0xfff06565};
    float cornerRadius = 8.0f;
    int defaultGap = 10;
    int cardPadding = 14;
};

struct RenderContext {
    Theme theme;
    juce::String activeFormName;
    std::function<void(const juce::String& name, const juce::var& value)> writeState;
    std::function<void(const juce::String& formName,
                       const juce::String& componentType,
                       const juce::String& fieldName,
                       const juce::var& value)> setField;
    std::function<void(uint64_t planId, const juce::String& label, const juce::String& formName)> triggerAction;
    std::function<bool(uint64_t instanceToken)> isLive;
};

/**
 * Base adapter bridging one reconciled UiNode to a live native juce::Component.
 *
 * Subclass this and register a factory with ComponentRegistry to add custom
 * native JUCE controls (e.g., rotary knobs, level meters, waveform scopes).
 */
class ComponentAdapter {
public:
    virtual ~ComponentAdapter() = default;

    virtual juce::Component& component() = 0;

    /** Apply updated props/bindings/actions without resetting active user interaction. */
    virtual void update(const UiNode& node, const RenderContext& ctx) = 0;

    /** Receive reconciled child adapters in display order (containers only). */
    virtual void setChildren(const std::vector<ComponentAdapter*>& children) {
        juce::ignoreUnused(children);
    }

    /** Compute preferred height given an available width in pixels. */
    virtual int preferredHeight(int availableWidth) const {
        juce::ignoreUnused(availableWidth);
        return 36;
    }

    /** Preferred minimum width when laid out horizontally in a Row. */
    virtual int preferredWidth() const { return 140; }

    /** Return true if this adapter lays out child adapters. */
    virtual bool isContainer() const { return false; }

    /** Optional Form scope name propagated to descendant controls. */
    virtual juce::String formScopeName() const { return {}; }
};

using AdapterFactory = std::function<std::unique_ptr<ComponentAdapter>(
    const UiNode& node, uint64_t instanceToken, const RenderContext& ctx)>;

/**
 * Extensible registry mapping OpenUI component type names to JUCE ComponentAdapter factories.
 */
class ComponentRegistry {
public:
    void registerComponent(const juce::String& typeName, AdapterFactory factory);
    void registerFallback(AdapterFactory factory);

    bool hasComponent(const juce::String& typeName) const;
    std::vector<juce::String> registeredTypes() const;

    std::unique_ptr<ComponentAdapter> create(const UiNode& node,
                                             uint64_t instanceToken,
                                             const RenderContext& ctx) const;

    /** Create a registry pre-populated with all built-in native JUCE widgets. */
    static ComponentRegistry createDefault();

private:
    std::map<juce::String, AdapterFactory> factories_;
    AdapterFactory fallback_;
};

/** Register all built-in OpenUI components into an existing registry. */
void registerBuiltinComponents(ComponentRegistry& registry);

/** Returns a built-in LibrarySpec JSON describing the standard openui-juce component catalog. */
juce::String defaultLibrarySpecJson();

} // namespace openui
