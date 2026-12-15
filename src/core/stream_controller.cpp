#include <openui_juce/stream_controller.h>

#include <algorithm>
#include <random>
#include <utility>

namespace openui {

void StreamController::loadProgram(const juce::String& fullSource, std::vector<juce::String> predefinedChunks) {
    fullSource_ = fullSource;
    predefinedChunks_ = std::move(predefinedChunks);
    rebuildActiveChunks();
}

void StreamController::setMode(ChunkMode mode, uint32_t seed, size_t minRandomBytes, size_t maxRandomBytes) {
    mode_ = mode;
    seed_ = seed;
    minRandom_ = std::max<size_t>(1, minRandomBytes);
    maxRandom_ = std::max(minRandom_, maxRandomBytes);
    rebuildActiveChunks();
}

void StreamController::rebuildActiveChunks() {
    activeChunks_.clear();
    if (mode_ == ChunkMode::Predefined && !predefinedChunks_.empty()) {
        activeChunks_ = predefinedChunks_;
    } else {
        std::mt19937 random(seed_);
        std::uniform_int_distribution<size_t> bytes(minRandom_, maxRandom_);
        auto cursor = fullSource_.toUTF8();
        while (!cursor.isEmpty()) {
            const auto start = cursor;
            if (mode_ == ChunkMode::Predefined) {
                while (!cursor.isEmpty()) {
                    const auto ch = cursor.getAndAdvance();
                    if (ch == '\r' && *cursor == '\n')
                        ++cursor;
                    if (ch == '\r' || ch == '\n')
                        break;
                }
            } else {
                // Always take one complete code point, even when it exceeds the byte budget.
                ++cursor;
                if (mode_ == ChunkMode::Random) {
                    const auto budget = bytes(random);
                    while (!cursor.isEmpty()) {
                        auto next = cursor;
                        ++next;
                        if (static_cast<size_t>(next.getAddress() - start.getAddress()) > budget)
                            break;
                        cursor = next;
                    }
                }
            }
            activeChunks_.emplace_back(start, cursor);
        }
    }
    reset();
}

void StreamController::reset() {
    index_ = 0;
    paused_ = false;
    finished_ = activeChunks_.empty();
}

double StreamController::progress() const noexcept {
    return finished_ ? 1.0 : static_cast<double>(index_) / activeChunks_.size();
}

std::optional<StreamStep> StreamController::nextStep() {
    if (paused_ || finished_)
        return std::nullopt;
    return stepOnce();
}

std::optional<StreamStep> StreamController::stepOnce() {
    if (finished_)
        return StreamStep{{}, true, index_, activeChunks_.size()};

    const auto current = index_++;
    finished_ = index_ == activeChunks_.size();
    return StreamStep{activeChunks_[current], finished_, current, activeChunks_.size()};
}

} // namespace openui
