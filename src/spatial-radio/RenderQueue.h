#pragma once
#include <array>
#include <cstddef>

// The capture format is fixed at 44.1 kHz. XAudio2 retains the PCM until
// its FIFO releases that slot. Count frames as well as buffers, since a
// WASAPI packet can contain more than one period.
class RenderQueue {
public:
    static constexpr unsigned framesPer10ms = 441;
    static constexpr unsigned slotCount = 8;
    static constexpr unsigned slotFrames = 8192;
    static constexpr unsigned maximumFrames = 8 * framesPer10ms;
    static constexpr unsigned initialFrames = 3 * framesPer10ms;
    static constexpr unsigned maximumPreroll = 6 * framesPer10ms;

    void retire(unsigned stillQueued) {
        while (queuedSlots_ > stillQueued) {
            queuedFrames_ -= frames_[head_];
            head_ = (head_ + 1) % slotCount;
            --queuedSlots_;
        }
    }

    bool fits(unsigned frames) const {
        // Retain support for a single large capture packet when empty.
        return frames && frames <= slotFrames && queuedSlots_ < slotCount &&
            (empty() || (frames <= maximumFrames && queuedFrames_ <= maximumFrames - frames));
    }

    unsigned nextSlot() const { return (head_ + queuedSlots_) % slotCount; }
    bool empty() const { return queuedSlots_ == 0; }
    unsigned queuedFrames() const { return queuedFrames_; }
    unsigned prerollFrames() const { return preroll_; }
    bool ready() const { return queuedFrames_ >= preroll_ || queuedSlots_ == slotCount; }

    void submitted(unsigned frames) {
        frames_[nextSlot()] = frames;
        ++queuedSlots_;
        queuedFrames_ += frames;
    }

    void underrun() {
        if (preroll_ < maximumPreroll) preroll_ += framesPer10ms;
    }

private:
    std::array<unsigned, slotCount> frames_{};
    unsigned head_ = 0, queuedSlots_ = 0, queuedFrames_ = 0, preroll_ = initialFrames;
};
