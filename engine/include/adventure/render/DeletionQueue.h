#pragma once

#include <functional>
#include <vector>

namespace ae {

// Destroys GPU objects later, once the GPU can no longer be using them.
//
// Vulkan objects must not be destroyed while a submitted command buffer still
// references them. Rather than stalling with vkDeviceWaitIdle, push the
// destruction here: each frame-in-flight slot owns a queue, and the
// Application flushes it right after that slot's fence signals, which is after
// every frame that could have used the object has finished.
class DeletionQueue {
public:
    void push(std::function<void()> fn) { m_deletors.push_back(std::move(fn)); }

    void flush() {
        // Newest first, so dependent objects go before the things they depend on.
        for (auto it = m_deletors.rbegin(); it != m_deletors.rend(); ++it) {
            (*it)();
        }
        m_deletors.clear();
    }

    bool empty() const { return m_deletors.empty(); }

private:
    std::vector<std::function<void()>> m_deletors;
};

}  // namespace ae
