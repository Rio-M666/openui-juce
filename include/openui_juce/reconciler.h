#pragma once

#include <openui_juce/types.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace openui {

struct ReconcileMetrics {
    int created = 0;
    int reused = 0;
    int replaced = 0;
    int removed = 0;
    int reordered = 0;
    int totalNodes = 0;
    double reconcileMs = 0.0;
};

struct ReconcileCallbacks {
    std::function<void(const UiNode& node, uint64_t instanceToken)> onCreate;
    std::function<void(const UiNode& node, uint64_t instanceToken)> onUpdate;
    std::function<void(const juce::String& id, uint64_t instanceToken)> onRemove;
    std::function<void(const juce::String& parentId, const std::vector<juce::String>& orderedChildIds)> onReorder;
};

/**
 * UI-framework-independent tree reconciler matching nodes by stable (id, type).
 *
 * Guarantees:
 * - Matching (id, type) reuses the existing instance token without recreation.
 * - Type changes under the same id cleanly remove the old token before creating a new one.
 * - Removed nodes are torn down bottom-up (children before parent) and marked dead so
 *   delayed UI callbacks can safely check `isLive(token)`.
 * - Reordering children emits `onReorder` without recreating moved nodes.
 */
class Reconciler {
public:
    ReconcileMetrics reconcile(const std::optional<UiNode>& root,
                               const ReconcileCallbacks& callbacks);

    void clear(const ReconcileCallbacks& callbacks);

    bool isLive(uint64_t instanceToken) const noexcept;
    std::optional<uint64_t> tokenForId(const juce::String& id) const;
    juce::String rootId() const { return rootId_; }
    size_t liveCount() const noexcept { return nodesById_.size(); }

private:
    struct LiveRecord {
        juce::String id;
        juce::String type;
        juce::String parentId;
        uint64_t token = 0;
        std::vector<juce::String> childIds;
    };

    uint64_t nextToken_ = 1;
    juce::String rootId_;
    std::map<juce::String, LiveRecord> nodesById_;
    std::unordered_map<uint64_t, juce::String> idByToken_;
};

} // namespace openui
