#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace openui {

enum class ChunkMode {
    Predefined,
    SingleChar,
    Random
};

struct StreamStep {
    juce::String chunk;
    bool isFinal = false;
    size_t chunkIndex = 0;
    size_t totalChunks = 0;
};

/**
 * Deterministic offline streaming controller supporting predefined chunks,
 * single-character streaming, random chunk sizes, pause/resume, and reset.
 */
class StreamController {
public:
    void loadProgram(const juce::String& fullSource,
                     std::vector<juce::String> predefinedChunks = {});

    void setMode(ChunkMode mode, uint32_t seed = 42, size_t minRandomBytes = 1, size_t maxRandomBytes = 24);
    ChunkMode mode() const noexcept { return mode_; }

    void reset();
    void pause() noexcept { paused_ = true; }
    void resume() noexcept { paused_ = false; }
    bool isPaused() const noexcept { return paused_; }
    bool isFinished() const noexcept { return finished_; }

    size_t currentIndex() const noexcept { return index_; }
    size_t totalChunks() const noexcept { return activeChunks_.size(); }
    double progress() const noexcept;

    /** Advance by one chunk if not paused and not finished. */
    std::optional<StreamStep> nextStep();

    /** Force-emit the final empty step if already at end, or advance one step ignoring pause. */
    std::optional<StreamStep> stepOnce();

private:
    void rebuildActiveChunks();

    juce::String fullSource_;
    std::vector<juce::String> predefinedChunks_;
    std::vector<juce::String> activeChunks_;
    ChunkMode mode_ = ChunkMode::Predefined;
    uint32_t seed_ = 42;
    size_t minRandom_ = 1;
    size_t maxRandom_ = 24;
    size_t index_ = 0;
    bool paused_ = false;
    bool finished_ = true;
};

} // namespace openui
