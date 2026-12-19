#include "adventure/core/Layer.h"

namespace ae {

Layer& LayerStack::pushLayer(std::unique_ptr<Layer> layer) {
    layer->m_app = m_app;
    auto it = m_layers.insert(m_layers.begin() + static_cast<std::ptrdiff_t>(m_overlayStart), std::move(layer));
    ++m_overlayStart;
    return **it;
}

Layer& LayerStack::pushOverlay(std::unique_ptr<Layer> layer) {
    layer->m_app = m_app;
    m_layers.push_back(std::move(layer));
    return *m_layers.back();
}

void LayerStack::clear() {
    while (!m_layers.empty()) {
        m_layers.pop_back();
    }
    m_overlayStart = 0;
}

bool LayerStack::dispatchEvent(const SDL_Event& event) {
    for (auto it = m_layers.rbegin(); it != m_layers.rend(); ++it) {
        if ((*it)->onEvent(event)) {
            return true;
        }
    }
    return false;
}

}  // namespace ae
