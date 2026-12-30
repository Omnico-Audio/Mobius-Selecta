#pragma once
// LiveState: hand a new pattern, kit or snapshot to the audio thread without a lock.
//
// Pullup's README lists the problem this solves: the audio thread only *tries* the model lock, so an edit made
// while a block is being processed skips that block and can drop a hit. Here the audio thread always has a
// complete state to read: the old one until the new one is ready, never neither.
//
//   message thread:  live.publish (std::make_unique<Model> (edited));   live.collect();  // from a timer too
//   audio thread:    const Model* m = live.acquire();                   // once per block, before reading
//
// One message-side thread and one audio thread. The audio thread never allocates, frees or waits.
#include <atomic>
#include <memory>

namespace selecta
{
template <typename T> class LiveState
{
public:
    LiveState() = default;
    explicit LiveState (std::unique_ptr<T> initial) : current (new Node { std::move (initial), nullptr }) {}
    /** Destroy only when audio has stopped. */
    ~LiveState()
    {
        collect();
        delete pending.exchange (nullptr);
        delete current;
    }
    LiveState (const LiveState&) = delete;
    LiveState& operator= (const LiveState&) = delete;

    /** Message thread. Publishing twice before the audio thread looks keeps only the newer state. */
    void publish (std::unique_ptr<T> next)
    {
        auto* n = new Node { std::move (next), nullptr };
        delete pending.exchange (n, std::memory_order_acq_rel); // never seen by the audio thread, so safe to free here
        collect();
    }

    /** Audio thread, once at the start of a block. The pointer stays valid until the next acquire(). */
    const T* acquire() noexcept
    {
        if (auto* n = pending.exchange (nullptr, std::memory_order_acq_rel))
        {
            if (current != nullptr) retire (current);
            current = n;
        }
        return current != nullptr ? current->value.get() : nullptr;
    }

    /** Message thread: frees states the audio thread has finished with. */
    void collect()
    {
        auto* n = retired.exchange (nullptr, std::memory_order_acquire);
        while (n != nullptr) { auto* next = n->next; delete n; n = next; }
    }

private:
    struct Node { std::unique_ptr<T> value; Node* next; };
    void retire (Node* n) noexcept
    {
        n->next = retired.load (std::memory_order_relaxed);
        while (! retired.compare_exchange_weak (n->next, n, std::memory_order_release, std::memory_order_relaxed)) {}
    }
    std::atomic<Node*> pending { nullptr }, retired { nullptr };
    Node* current = nullptr; // audio thread only
};
} // namespace selecta
