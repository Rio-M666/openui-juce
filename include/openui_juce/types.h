#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace openui {

struct BindingProp {
    juce::String target;
    juce::var value;
};

struct ActionProp {
    uint64_t planId = 0;
    int steps = 0;
    juce::var summary;
};

struct UiNode {
    juce::String id;
    juce::String type;
    juce::String statement;
    bool partial = false;
    bool dynamic = false;
    juce::var props;
    std::map<juce::String, BindingProp> bindings;
    std::map<juce::String, ActionProp> actions;
    std::vector<UiNode> children;

    juce::String getStringProp(const juce::String& name, const juce::String& fallback = {}) const;
    double getDoubleProp(const juce::String& name, double fallback = 0.0) const;
    bool getBoolProp(const juce::String& name, bool fallback = false) const;
    bool hasProp(const juce::String& name) const;
    juce::var getProp(const juce::String& name) const;

    const BindingProp* getBinding(const juce::String& propName) const;
    const ActionProp* getAction(const juce::String& propName) const;
    const UiNode* findById(const juce::String& targetId) const;
};

struct Problem {
    juce::String source;
    juce::String code;
    juce::String message;
    juce::String statementId;
    juce::String component;
    juce::String path;
    int line = 0;
};

struct HostEvent {
    juce::String kind;
    juce::String message;
    juce::String formName;
    juce::var params;
    juce::var formState;
};

struct ToolFetch {
    uint64_t id = 0;
    juce::String statement;
    juce::String tool;
    juce::var args;
    bool mutation = false;
};

struct Effect {
    enum class Type {
        Redraw,
        Event,
        Fetch,
        Wake
    };

    Type type = Type::Redraw;
    HostEvent event;
    ToolFetch fetch;
    uint64_t wakeAtMs = 0;
};

struct Snapshot {
    int schemaVersion = 1;
    bool ok = false;
    juce::String error;
    bool streaming = false;
    bool incomplete = false;
    double parseMs = 0.0;
    double decodeMs = 0.0;
    std::optional<UiNode> root;
    juce::var state;
    std::vector<juce::String> unresolved;
    std::vector<juce::String> orphans;
    std::vector<Problem> problems;
    std::vector<Effect> effects;
};

struct ValidationResult {
    bool valid = true;
    juce::String error;
};

/** Decode a bridge Snapshot JSON string into a typed Snapshot with stable node IDs. */
Snapshot decodeSnapshotJson(const juce::String& jsonText);

} // namespace openui
