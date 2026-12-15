#include <openui_juce/reconciler.h>

#include <utility>

namespace openui {

ReconcileMetrics Reconciler::reconcile(const std::optional<UiNode>& root,
                                        const ReconcileCallbacks& callbacks) {
    const auto start = juce::Time::getMillisecondCounterHiRes();
    ReconcileMetrics metrics;

    struct Pending {
        const UiNode& node;
        juce::String parentId;
        std::vector<juce::String> childIds;
    };
    std::vector<Pending> preorder;
    std::map<juce::String, const UiNode*> incoming;
    const auto collect = [&](auto& self, const UiNode& node, const juce::String& parentId) -> void {
        incoming.emplace(node.id, &node);
        std::vector<juce::String> children;
        children.reserve(node.children.size());
        for (const auto& child : node.children)
            children.push_back(child.id);
        preorder.push_back({node, parentId, std::move(children)});
        for (const auto& child : node.children)
            self(self, child, node.id);
    };
    if (root)
        collect(collect, *root, {});

    // A caller can also construct UiNodes without the snapshot decoder. Repair
    // aliases before storing edges, which could otherwise form a cycle by ID.
    std::optional<UiNode> repaired;
    if (incoming.size() != preorder.size()) {
        repaired = root;
        std::map<juce::String, int> occurrences;
        const auto uniquify = [&](auto& self, UiNode& node) -> void {
            const auto base = node.id;
            auto& occurrence = occurrences[base];
            while (++occurrence > 1) {
                node.id = base + "#" + juce::String(occurrence);
                if (occurrences.try_emplace(node.id, 1).second)
                    break;
            }
            for (auto& child : node.children)
                self(self, child);
        };
        uniquify(uniquify, *repaired);
        preorder.clear();
        incoming.clear();
        collect(collect, *repaired, {});
    }

    // Follow the old edges even when a surviving child is moving to another parent.
    const auto removeOld = [&](auto& self, const juce::String& id) -> void {
        const auto old = nodesById_.find(id);
        if (old == nodesById_.end())
            return;
        for (const auto& child : old->second.childIds)
            self(self, child);

        const auto next = incoming.find(id);
        if (next != incoming.end() && next->second->type == old->second.type)
            return;

        // Replacements count once, separately from both creations and removals.
        if (next == incoming.end())
            ++metrics.removed;
        else
            ++metrics.replaced;

        const auto token = old->second.token;
        idByToken_.erase(token);
        nodesById_.erase(old);
        if (callbacks.onRemove)
            callbacks.onRemove(id, token);
    };
    removeOld(removeOld, rootId_);

    rootId_ = root ? root->id : juce::String{};
    std::vector<const LiveRecord*> reordered;
    for (auto& item : preorder) {
        const auto& node = item.node;
        const auto [it, inserted] = nodesById_.try_emplace(node.id);
        auto& live = it->second;
        if (inserted) {
            live.id = node.id;
            live.type = node.type;
            live.token = nextToken_++;
            idByToken_.emplace(live.token, live.id);
            ++metrics.created;
        } else {
            ++metrics.reused;
        }
        live.parentId = item.parentId;
        if (live.childIds != item.childIds) {
            live.childIds = std::move(item.childIds);
            reordered.push_back(&live);
        }

        if (inserted && callbacks.onCreate)
            callbacks.onCreate(node, live.token);
        if (!inserted && callbacks.onUpdate)
            callbacks.onUpdate(node, live.token);
    }
    metrics.created -= metrics.replaced;

    // A parent may now refer to children created later in the same pass.
    for (const auto* parent : reordered)
        if (callbacks.onReorder)
            callbacks.onReorder(parent->id, parent->childIds);

    metrics.reordered = static_cast<int>(reordered.size());
    metrics.totalNodes = static_cast<int>(nodesById_.size());
    metrics.reconcileMs = juce::Time::getMillisecondCounterHiRes() - start;
    return metrics;
}

void Reconciler::clear(const ReconcileCallbacks& callbacks) {
    reconcile(std::nullopt, callbacks);
}

bool Reconciler::isLive(uint64_t instanceToken) const noexcept {
    return idByToken_.find(instanceToken) != idByToken_.end();
}

std::optional<uint64_t> Reconciler::tokenForId(const juce::String& id) const {
    const auto it = nodesById_.find(id);
    if (it == nodesById_.end())
        return std::nullopt;
    return it->second.token;
}

} // namespace openui
