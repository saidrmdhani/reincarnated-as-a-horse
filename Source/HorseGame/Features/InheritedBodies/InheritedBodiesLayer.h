#pragma once
#include "InheritedBodies.h"
#include "../WorldBrowser/WorldBrowser.h"
#include <cstdio>

namespace inheritedbodies {
// Equal inherited founding markers share a map colour. The marker is not a
// pedigree and does not establish a species or a fossil identity.
inline std::shared_ptr<const worldbrowser::LayerProvider> fieldGuideLayer() {
    return worldbrowser::layers::make("grazer_family", "GRAZER FAMILY", false,
        [](const planet::World& world, int i) {
            const auto body = sample(world.cells[size_t(i)]);
            if (!body.present)
                return worldbrowser::LayerSample{true, 0, 0, "NO LIVING GRAZERS", worldbrowser::Paint::Classes};
            char text[96];
            if (body.origin > 0)
                std::snprintf(text, sizeof text, "FOUNDER %d; ANCESTRY UNKNOWN", body.origin);
            else
                std::snprintf(text, sizeof text, "FOUNDER AND ANCESTRY UNKNOWN");
            return worldbrowser::LayerSample{true, 0, body.origin > 0 ? body.origin : -1, text,
                worldbrowser::Paint::Hashed};
        });
}
// A compact inspector row names only the aggregate traits that are present.
inline std::shared_ptr<const worldbrowser::LayerProvider> traitLayer() {
    return worldbrowser::layers::make("grazer_traits", "GRAZER TRAITS", false,
        [](const planet::World& world, int i) {
            const auto body = sample(world.cells[size_t(i)]);
            if (!body.present)
                return worldbrowser::LayerSample{true, 0, 0, "NO LIVING GRAZERS", worldbrowser::Paint::Classes};
            std::string text;
            if (body.support) text += "SUPPORT ";
            if (body.appendages) text += "APPENDAGES ";
            if (body.photosensors) text += "SENSORS ";
            if (body.digestion) text += "DIGESTION ";
            if (text.empty()) text = "NONE RECORDED";
            return worldbrowser::LayerSample{true, 0, body.genes, text, worldbrowser::Paint::Hashed};
        });
}
} // namespace inheritedbodies
