// Lock-free hand-over of immutable objects from the message thread to the audio thread.
//
// The message thread publishes a new heap object; the audio thread picks it up at the start
// of a block and keeps using it until the next one arrives. Objects the audio thread stops
// using are passed back through a small FIFO and deleted on the message thread, so the audio
// thread never allocates, frees or waits.
#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <memory>

namespace humscribe::engine
{

template <typename T>
class RtHandoff
{
public:
    RtHandoff() = default;

    ~RtHandoff()
    {
        delete pending.exchange (nullptr);
        delete current;
        collectGarbage();
    }

    /** Message thread. Replaces whatever is waiting to be picked up. */
    void publish (std::unique_ptr<T> object)
    {
        collectGarbage();
        delete pending.exchange (object.release(), std::memory_order_acq_rel);
    }

    /** Message thread. Deletes objects the audio thread has finished with. */
    void collectGarbage()
    {
        const auto scope = retired.read (retired.getNumReady());
        scope.forEach ([this] (int index) { delete retiredSlots[(size_t) index]; retiredSlots[(size_t) index] = nullptr; });
    }

    /** Audio thread. Returns the newest object (may be nullptr before the first publish).
        `changed` is set when a new object was taken in this call. */
    T* acquire (bool* changed = nullptr) noexcept
    {
        if (changed != nullptr)
            *changed = false;

        // Only swap if the old object can be handed back; otherwise keep it for another block.
        if (pending.load (std::memory_order_acquire) != nullptr && (current == nullptr || retired.getFreeSpace() > 0))
        {
            if (T* fresh = pending.exchange (nullptr, std::memory_order_acq_rel))
            {
                if (current != nullptr)
                {
                    const auto scope = retired.write (1);
                    scope.forEach ([this] (int index) { retiredSlots[(size_t) index] = current; });
                }

                current = fresh;
                if (changed != nullptr)
                    *changed = true;
            }
        }

        return current;
    }

    /** Audio thread (or when the audio thread is stopped): the object last acquired. */
    T* get() const noexcept { return current; }

private:
    static constexpr int kRetireCapacity = 64;

    std::atomic<T*> pending { nullptr };
    T* current = nullptr;
    juce::AbstractFifo retired { kRetireCapacity };
    std::array<T*, kRetireCapacity> retiredSlots {};

    JUCE_DECLARE_NON_COPYABLE (RtHandoff)
};

} // namespace humscribe::engine
