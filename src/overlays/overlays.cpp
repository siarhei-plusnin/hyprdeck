#include "overlays.hpp"

#include "plugin.hpp"

#include <desktop/state/FocusState.hpp>
#include <desktop/state/ViewState.hpp>
#include <desktop/view/LayerSurface.hpp>
#include <desktop/view/Popup.hpp>
#include <desktop/view/WLSurface.hpp>
#include <output/Monitor.hpp>
#include <protocols/LayerShell.hpp>

namespace hyprdeck {
    namespace {

        bool layerIsTopOrAbove(const PHLLS& layer) {
            return layer && layer->m_layer >= ZWLR_LAYER_SHELL_V1_LAYER_TOP;
        }

        // Overlay-layer surfaces are transient UI (launchers, notifications, OSDs).
        // Top-layer surfaces are desktop chrome (bars, docks) unless they grab the
        // keyboard, which is what launchers preferring the top layer do.
        bool layerShownAsOverlay(const PHLLS& layer) {
            if (!layerIsTopOrAbove(layer))
                return false;

            return layer->m_layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY || layer->m_keyboardInteractivity == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
        }

        bool layerHasKeyboardFocus(const PHLLS& layer) {
            if (!layer)
                return false;

            const auto focusedSurface = Desktop::focusState() ? Desktop::focusState()->surface() : nullptr;
            if (!focusedSurface)
                return false;

            const auto focused = Desktop::View::CWLSurface::fromResource(focusedSurface);
            const auto view    = focused ? focused->view() : nullptr;
            if (!view)
                return false;

            if (const auto focusedLayer = Desktop::View::CLayerSurface::fromView(view); focusedLayer)
                return focusedLayer == layer;

            if (const auto focusedPopup = Desktop::View::CPopup::fromView(view); focusedPopup)
                return focusedPopup->layerOwner() == layer;

            return false;
        }

        bool layerBlocksOverviewInput(const PHLLS& layer) {
            if (!layerShownAsOverlay(layer))
                return false;

            switch (layer->m_keyboardInteractivity) {
                case ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE: return true;
                case ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND: return layerHasKeyboardFocus(layer);
                default: return false;
            }
        }

        bool anyOverlayBlocksInput(const PHLMONITOR& monitor) {
            for (const auto& layerRefs : monitor->m_layerSurfaceLayers) {
                for (const auto& layerRef : layerRefs) {
                    const auto layer = layerRef.lock();
                    if (!layer || !layer->mapped())
                        continue;

                    if (layerBlocksOverviewInput(layer))
                        return true;
                }
            }

            return false;
        }

    } // namespace

    bool COverlayPolicy::layerShouldRenderAsOverlay(const PHLLS& layer) const {
        return layerShownAsOverlay(layer);
    }

    bool COverlayPolicy::overlayBlocksOverviewInput(const PHLMONITOR& monitor) const {
        return anyOverlayBlocksInput(monitor);
    }

    bool COverlayPolicy::pointerOverOverlay(const PHLMONITOR& monitor) const {
        if (!monitor || !Desktop::viewState())
            return false;

        const auto coords = activePlugin()->hyprland().mouseCoords();
        Vector2D   surfaceCoords;
        PHLLS      layerFound;

        const auto hitTest = Desktop::viewState()->hitTest();

        if (const auto surface = hitTest.layerPopupSurfaceAt(coords, monitor, &surfaceCoords, &layerFound); surface && layerShownAsOverlay(layerFound))
            return true;

        if (const auto surface = hitTest.layerSurfaceAt(coords, &monitor->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY], &surfaceCoords, &layerFound);
            surface && layerShownAsOverlay(layerFound))
            return true;

        if (const auto surface = hitTest.layerSurfaceAt(coords, &monitor->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_TOP], &surfaceCoords, &layerFound);
            surface && layerShownAsOverlay(layerFound))
            return true;

        return false;
    }

} // namespace hyprdeck
