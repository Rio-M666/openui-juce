#include <openui_juce/bridge_c.h>
#include <openui_juce/types.h>

#include <limits>
#include <utility>

namespace openui {
namespace {

using juce::String;
using juce::var;

struct DecodeError {
    String message;
};

bool isNumber(const var& value) {
    return value.isInt() || value.isInt64() || value.isDouble();
}

String text(const var& object, const char* field, bool required = false) {
    const auto& value = object[field];
    if (value.isString() || (!required && value.isVoid()))
        return value.toString();
    throw DecodeError{String("Expected string for ") + field};
}

bool flag(const var& object, const char* field) {
    if (!object.hasProperty(field))
        return false;
    if (!object[field].isBool())
        throw DecodeError{String("Expected boolean for ") + field};
    return static_cast<bool>(object[field]);
}

uint64_t unsignedValue(const var& object, const char* field) {
    const auto& value = object[field];
    if ((!value.isInt() && !value.isInt64()) || static_cast<juce::int64>(value) < 0)
        throw DecodeError{String("Expected non-negative integer for ") + field};
    return static_cast<uint64_t>(static_cast<juce::int64>(value));
}

int count(const var& object, const char* field) {
    const auto value = unsignedValue(object, field);
    if (value > std::numeric_limits<int>::max())
        throw DecodeError{String("Integer out of range for ") + field};
    return static_cast<int>(value);
}

template <typename T, typename Decode>
void decodeList(const var& object, const char* field, std::vector<T>& result, Decode decode) {
    if (!object.hasProperty(field))
        return;
    const auto* items = object[field].getArray();
    if (items == nullptr)
        throw DecodeError{String("Expected array for ") + field};
    result.reserve(static_cast<size_t>(items->size()));
    for (const auto& item : *items)
        result.push_back(decode(item));
}

String nodeId(const UiNode& node, const String& parent, size_t index) {
    if (node.statement.isNotEmpty())
        return "stmt:" + node.statement;

    for (const auto* name : {"id", "key", "name"}) {
        const auto key = node.getStringProp(name);
        if (key.isNotEmpty())
            return (parent.isEmpty() ? String{} : parent + "/") + "key:" + key;
    }
    return parent + "/" + node.type + "[" + String(static_cast<juce::int64>(index)) + "]";
}

class TreeDecoder {
public:
    UiNode element(const var& value, const String& parent = {}, size_t index = 0) {
        UiNode node;
        node.type = text(value, "type", true);
        node.props = value["props"];
        const auto* props = node.props.getDynamicObject();
        if (text(value, "kind") != "element" || node.type.isEmpty() || props == nullptr)
            throw DecodeError{"Invalid element"};

        node.statement = text(value, "statement");
        node.partial = flag(value, "partial");
        node.dynamic = flag(value, "dynamic");
        node.id = uniqueId(nodeId(node, parent, index));

        for (const auto& prop : props->getProperties()) {
            const auto& name = prop.name.toString();
            const auto& data = prop.value;
            const auto kind = data["kind"].toString();
            if (kind == "binding") {
                if (!data.hasProperty("value"))
                    throw DecodeError{"Missing binding value"};
                node.bindings.emplace(name, BindingProp{text(data, "target", true), data["value"]});
            } else if (kind == "action") {
                ActionProp action{unsignedValue(data, "plan_id"), count(data, "steps"), data["summary"]};
                if (action.planId == 0 || !action.summary.isArray() || action.summary.size() != action.steps)
                    throw DecodeError{"Invalid action plan"};
                node.actions.emplace(name, std::move(action));
            } else {
                appendChildren(node, data);
            }
        }
        return node;
    }

private:
    // Reserve generated suffixes too, since a literal key may itself end in "#2".
    String uniqueId(const String& base) {
        auto [it, inserted] = used_.try_emplace(base, 1);
        if (inserted)
            return base;
        for (;;) {
            const auto candidate = base + "#" + String(++it->second);
            if (used_.try_emplace(candidate, 1).second)
                return candidate;
        }
    }

    void appendChildren(UiNode& parent, const var& data) {
        if (const auto* items = data.getArray()) {
            for (const auto& item : *items)
                appendChildren(parent, item);
        } else if (const auto* object = data.getDynamicObject()) {
            const auto kind = data["kind"].toString();
            if (kind == "element") {
                parent.children.push_back(element(data, parent.id, parent.children.size()));
            } else if (kind != "action" && kind != "binding") {
                for (const auto& field : object->getProperties())
                    appendChildren(parent, field.value);
            }
        }
    }

    std::map<String, int> used_;
};

Problem decodeProblem(const var& data) {
    return {text(data, "source", true), text(data, "code", true), text(data, "message", true),
            text(data, "statement_id"), text(data, "component"), text(data, "path"),
            data["line"].isVoid() ? 0 : count(data, "line")};
}

Effect decodeEffect(const var& data) {
    Effect effect;
    const auto type = text(data, "type", true);
    if (type == "redraw") {
        effect.type = Effect::Type::Redraw;
    } else if (type == "event") {
        effect.type = Effect::Type::Event;
        effect.event = {text(data, "kind", true), text(data, "message"), text(data, "form_name"),
                        data["params"], data["form_state"]};
    } else if (type == "fetch") {
        effect.type = Effect::Type::Fetch;
        effect.fetch = {unsignedValue(data, "id"), text(data, "statement", true),
                        text(data, "tool", true), data["args"], flag(data, "mutation")};
    } else if (type == "wake") {
        effect.type = Effect::Type::Wake;
        effect.wakeAtMs = unsignedValue(data, "at_ms");
    } else {
        throw DecodeError{"Unknown effect type"};
    }
    return effect;
}

Snapshot decode(const var& data) {
    Snapshot result;
    result.schemaVersion = count(data, "schema_version");
    if (result.schemaVersion != OPENUI_BRIDGE_SCHEMA_VERSION)
        throw DecodeError{"Unsupported snapshot schema_version"};
    if (!data["ok"].isBool())
        throw DecodeError{"Missing or invalid snapshot status"};
    result.ok = flag(data, "ok");
    result.error = text(data, "error");
    if (!result.ok && result.error.isEmpty())
        result.error = "OpenUI bridge reported an error";
    if (result.ok && !data.hasProperty("root"))
        throw DecodeError{"Missing snapshot root"};

    result.streaming = flag(data, "streaming");
    result.incomplete = flag(data, "incomplete");
    if (data.hasProperty("parse_ms")) {
        if (!isNumber(data["parse_ms"]))
            throw DecodeError{"Invalid parse_ms"};
        result.parseMs = static_cast<double>(data["parse_ms"]);
    }
    result.state = data["state"];
    if (data.hasProperty("state") && result.state.getDynamicObject() == nullptr)
        throw DecodeError{"Invalid snapshot state"};
    if (!data["root"].isVoid())
        result.root = TreeDecoder{}.element(data["root"]);

    const auto name = [](const var& item) {
        if (!item.isString())
            throw DecodeError{"Invalid statement name"};
        return item.toString();
    };
    decodeList(data, "unresolved", result.unresolved, name);
    decodeList(data, "orphans", result.orphans, name);
    decodeList(data, "problems", result.problems, decodeProblem);
    decodeList(data, "effects", result.effects, decodeEffect);
    return result;
}

} // namespace

Snapshot decodeSnapshotJson(const juce::String& jsonText) {
    const auto start = juce::Time::getMillisecondCounterHiRes();
    Snapshot result;
    // JUCE stops at the first complete container. Require the parser to also
    // reach a sentinel after the input, so a trailing ']' cannot hide junk.
    juce::var values;
    const auto status = juce::JSON::parse("[" + jsonText + ",null]", values);
    if (status.failed()) {
        result.error = status.getErrorMessage();
    } else if (values.size() != 2 || !values[1].isVoid() || values[0].getDynamicObject() == nullptr) {
        result.error = "Expected one snapshot object";
    } else {
        try {
            result = decode(values[0]);
        } catch (const DecodeError& error) {
            result.error = error.message;
        }
    }
    result.decodeMs = juce::Time::getMillisecondCounterHiRes() - start;
    return result;
}

juce::String UiNode::getStringProp(const juce::String& name, const juce::String& fallback) const {
    const auto value = getProp(name);
    return value.isString() ? value.toString() : fallback;
}

double UiNode::getDoubleProp(const juce::String& name, double fallback) const {
    const auto value = getProp(name);
    return isNumber(value) ? static_cast<double>(value) : fallback;
}

bool UiNode::getBoolProp(const juce::String& name, bool fallback) const {
    const auto value = getProp(name);
    return value.isBool() ? static_cast<bool>(value) : fallback;
}

bool UiNode::hasProp(const juce::String& name) const {
    return name.isNotEmpty() && props.hasProperty(name);
}

juce::var UiNode::getProp(const juce::String& name) const {
    return name.isNotEmpty() ? props.getProperty(name, {}) : juce::var{};
}

const BindingProp* UiNode::getBinding(const juce::String& propName) const {
    const auto it = bindings.find(propName);
    return it == bindings.end() ? nullptr : &it->second;
}

const ActionProp* UiNode::getAction(const juce::String& propName) const {
    const auto it = actions.find(propName);
    return it == actions.end() ? nullptr : &it->second;
}

const UiNode* UiNode::findById(const juce::String& targetId) const {
    if (id == targetId)
        return this;
    for (const auto& child : children)
        if (const auto* match = child.findById(targetId))
            return match;
    return nullptr;
}

} // namespace openui
