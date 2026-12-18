#include "workspace_preview_renderer.hpp"

#include "colors.hpp"
#include "config.hpp"
#include "overlays.hpp"
#include "plugin.hpp"
#include "render_services.hpp"
#include "ui_helpers.hpp"
#include "workspaces.hpp"

#include <desktop/state/FocusState.hpp>
#include <desktop/view/LayerSurface.hpp>
#include <desktop/view/window/Window.hpp>
#include <desktop/view/window/WindowPresentation.hpp>
#include <layout/algorithm/Algorithm.hpp>
#include <layout/algorithm/tiled/scrolling/ScrollingAlgorithm.hpp>
#include <layout/space/Space.hpp>
#include <layout/target/Target.hpp>
#include <output/Monitor.hpp>
#include <protocols/core/Compositor.hpp>
#include <render/Texture.hpp>
#include <workspace/HLWorkspace.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace hyprdeck {
    namespace {

        CBox previewContentBox(const CBox& card, const PHLMONITOR& monitor) {
            const auto   viewSize = monitor->m_transformedSize;
            const double scale    = std::min(card.w / std::max(1.0, viewSize.x), card.h / std::max(1.0, viewSize.y));
            const double width    = viewSize.x * scale;
            const double height   = viewSize.y * scale;

            return CBox{card.x + ((card.w - width) / 2.0), card.y + ((card.h - height) / 2.0), width, height};
        }

        CBox mapLogicalBoxToBox(const CBox& box, const CBox& targetBox, const PHLMONITOR& monitor) {
            const auto   viewSize = monitor->m_transformedSize;
            const double scaleX   = targetBox.w / std::max(1.0, viewSize.x);
            const double scaleY   = targetBox.h / std::max(1.0, viewSize.y);

            return CBox{
                targetBox.x + ((box.x - monitor->m_position.x) * monitor->m_scale * scaleX),
                targetBox.y + ((box.y - monitor->m_position.y) * monitor->m_scale * scaleY),
                box.w * monitor->m_scale * scaleX,
                box.h * monitor->m_scale * scaleY,
            };
        }

        CBox deflateBox(const CBox& box, const double amount) {
            const double dx = std::min(amount, std::max(0.0, box.w / 2.0 - 0.5));
            const double dy = std::min(amount, std::max(0.0, box.h / 2.0 - 0.5));
            return CBox{box.x + dx, box.y + dy, box.w - dx * 2.0, box.h - dy * 2.0};
        }

        CBox expandedBox(const CBox& box, const double amount) {
            return CBox{box.x - amount, box.y - amount, box.w + amount * 2.0, box.h + amount * 2.0};
        }

        Vector2D surfaceLogicalSize(const SP<CWLSurfaceResource>& surface) {
            if (!surface)
                return {};

            if (surface->m_current.size.x > 0 && surface->m_current.size.y > 0)
                return surface->m_current.size;

            auto size = surface->m_current.bufferSize;
            if (surface->m_current.transform % 2 == 1)
                std::swap(size.x, size.y);
            return size / std::max(1, surface->m_current.scale);
        }

        void drawSurfaceTexture(const SP<CWLSurfaceResource>& surface, const CBox& targetBox, const CBox& clipBox, const float alpha, const int rounding) {
            if (!surface || !surface->m_current.texture || targetBox.w <= 0.5 || targetBox.h <= 0.5)
                return;

            const auto& current = surface->m_current;
            const auto& texture = current.texture;

            // Surface logical/viewporter coordinates are in the transformed (output) orientation.
            // The texture renderer applies current.transform itself, so this box is in output space too.
            Vector2D textureSize =
                texture->m_size.x > 0 && texture->m_size.y > 0 ? Vector2D{texture->m_size.x, texture->m_size.y} : current.bufferSize;
            if (current.transform % 2 == 1)
                std::swap(textureSize.x, textureSize.y);
            if (textureSize.x <= 0.5 || textureSize.y <= 0.5)
                return;

            CBox source{0.0, 0.0, textureSize.x, textureSize.y};
            if (current.viewport.hasSource && current.viewport.source.w > 0.0 && current.viewport.source.h > 0.0) {
                const auto scale = std::max(1, current.scale);
                CBox       visibleSource{
                    current.viewport.source.x * scale,
                    current.viewport.source.y * scale,
                    current.viewport.source.w * scale,
                    current.viewport.source.h * scale,
                };
                visibleSource = visibleSource.intersection(CBox{0.0, 0.0, textureSize.x, textureSize.y});
                if (visibleSource.w > 0.5 && visibleSource.h > 0.5)
                    source = visibleSource;
            }

            const double scaleX  = targetBox.w / source.w;
            const double scaleY  = targetBox.h / source.h;
            const CBox   drawBox{
                targetBox.x - (source.x * scaleX),
                targetBox.y - (source.y * scaleY),
                textureSize.x * scaleX,
                textureSize.y * scaleY,
            };
            const CBox finalClip = targetBox.intersection(clipBox);
            if (finalClip.w <= 0.5 || finalClip.h <= 0.5)
                return;

            activePlugin()->renderServices().addTexture(texture, drawBox, alpha, rounding, finalClip);
        }

        struct SSurfacePreviewTransform {
            CBox     box;
            Vector2D scale = {1.0, 1.0};
        };

        SSurfacePreviewTransform surfacePreviewTransform(const CBox& targetBox, const SP<CWLSurfaceResource>& root) {
            const Vector2D logicalSize = surfaceLogicalSize(root);
            if (!root || logicalSize.x <= 0.5 || logicalSize.y <= 0.5 || targetBox.w <= 0.5 || targetBox.h <= 0.5)
                return {.box = targetBox};

            const double sourceAspect = logicalSize.x / logicalSize.y;
            const double targetAspect = targetBox.w / targetBox.h;
            double       width        = targetBox.w;
            double       height       = targetBox.h;

            if (sourceAspect > targetAspect)
                height = width / sourceAspect;
            else if (sourceAspect < targetAspect)
                width = height * sourceAspect;

            const CBox box{
                targetBox.x + ((targetBox.w - width) * 0.5),
                targetBox.y + ((targetBox.h - height) * 0.5),
                width,
                height,
            };

            return {
                .box   = box,
                .scale = {box.w / logicalSize.x, box.h / logicalSize.y},
            };
        }

        void drawSurfaceTreeToBox(const SP<CWLSurfaceResource>& root, const CBox& baseBox, const CBox& targetBox, const CBox& clipBox, const float alpha,
                                  const int rounding) {
            if (!root || baseBox.w <= 0.0 || baseBox.h <= 0.0 || targetBox.w <= 0.0 || targetBox.h <= 0.0)
                return;

            const double              scaleX    = targetBox.w / baseBox.w;
            const double              scaleY    = targetBox.h / baseBox.h;
            const SSurfacePreviewTransform transform = surfacePreviewTransform(baseBox, root);

            root->breadthfirst(
                [&](SP<CWLSurfaceResource> surface, const Vector2D& offset, void*) {
                    if (!surface || !surface->m_current.texture || surface->m_current.size.x < 1 || surface->m_current.size.y < 1)
                        return;

                    const bool mainSurface = surface == root;
                    CBox       logicalBox;
                    if (mainSurface)
                        logicalBox = transform.box;
                    else
                        logicalBox = CBox{
                            transform.box.pos() + (offset * transform.scale),
                            surfaceLogicalSize(surface) * transform.scale,
                        };

                    const CBox previewBox{
                        targetBox.x + ((logicalBox.x - baseBox.x) * scaleX),
                        targetBox.y + ((logicalBox.y - baseBox.y) * scaleY),
                        logicalBox.w * scaleX,
                        logicalBox.h * scaleY,
                    };

                    if (previewBox.intersection(clipBox).empty())
                        return;

                    drawSurfaceTexture(surface, previewBox, clipBox, alpha, mainSurface ? rounding : 0);
                },
                nullptr);
        }

        void drawSurfaceTree(const SP<CWLSurfaceResource>& root, const CBox& baseBox, const CBox& card, const PHLMONITOR& monitor, const float alpha, const int rounding) {
            if (!root)
                return;

            const SSurfacePreviewTransform transform = surfacePreviewTransform(baseBox, root);
            const CBox                      contentBox = previewContentBox(card, monitor);

            root->breadthfirst(
                [&](SP<CWLSurfaceResource> surface, const Vector2D& offset, void*) {
                    if (!surface || !surface->m_current.texture || surface->m_current.size.x < 1 || surface->m_current.size.y < 1)
                        return;

                    const bool mainSurface = surface == root;
                    CBox       logicalBox;
                    if (mainSurface)
                        logicalBox = transform.box;
                    else
                        logicalBox = CBox{
                            transform.box.pos() + (offset * transform.scale),
                            surfaceLogicalSize(surface) * transform.scale,
                        };

                    const CBox previewBox = mapLogicalBoxToBox(logicalBox, contentBox, monitor);

                    if (previewBox.intersection(card).empty())
                        return;

                    drawSurfaceTexture(surface, previewBox, card, alpha, mainSurface ? rounding : 0);
                },
                nullptr);
        }

        bool layerVisibleOnMonitor(const PHLLS& layer, const PHLMONITOR& monitor) {
            if (!layer || !layer->mapped())
                return false;

            const auto layerMonitor = layer->m_monitor.lock();
            return layerMonitor && layerMonitor->m_id == monitor->m_id;
        }

        void renderLayerSurfacePreview(const PHLLS& layer, const SWorkspaceCard& card, const PHLMONITOR& monitor) {
            if (!layerVisibleOnMonitor(layer, monitor))
                return;

            const auto box = layer->geometricBox(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
            drawSurfaceTree(layer->wlSurface()->resource(), box, card.box, monitor, layer->alpha().value(), 0);
        }

        void renderLayerGroupPreview(const std::vector<PHLLS>& layers, const SWorkspaceCard& card, const PHLMONITOR& monitor) {
            for (const auto& layer : layers)
                renderLayerSurfacePreview(layer, card, monitor);
        }

        SWorkspaceCard monitorCard(const PHLMONITOR& monitor) {
            const auto viewSize = monitor->m_transformedSize;
            return SWorkspaceCard{.box = CBox{0, 0, viewSize.x, viewSize.y}};
        }

        void renderOverlayLayerGroup(const std::vector<PHLLS>& layers, const PHLMONITOR& monitor) {
            const auto card = monitorCard(monitor);
            for (const auto& layer : layers)
                renderLayerSurfacePreview(layer, card, monitor);
        }

        bool shouldPreviewWindow(const PHLWINDOW& window, const bool floatingPass) {
            if (!window || !window->mapped() || window->isHidden())
                return false;

            return window->isFloating() == floatingPass;
        }

        CBox previewWindowBox(const PHLWINDOW& window) {
            if (!window)
                return {};
            const auto targetBox = window->layoutBox();
            if (targetBox.w > 0.5 && targetBox.h > 0.5)
                return targetBox;
            return window->getWindowMainSurfaceBox();
        }

        float previewWindowAlpha(const PHLWINDOW& window) {
            if (!window)
                return 1.0F;

            float       alpha     = 1.0F;
            const auto& container = window->presentation().alpha();
            for (size_t i = 0; i < container.size(); ++i) {
                if (i == Desktop::View::WINDOW_ALPHA_MOVE_TO_WORKSPACE || i == Desktop::View::WINDOW_ALPHA_MOVE_FROM_WORKSPACE)
                    continue;
                if (const auto& channel = container.raw(i); channel)
                    alpha *= channel->value();
            }

            return std::clamp(alpha, 0.0F, 1.0F);
        }

        void renderWindowPreview(const PHLWINDOW& window, const SWorkspaceCard& card, const PHLMONITOR& monitor) {
            const auto root = window->wlSurface()->resource();
            if (!root)
                return;

            const CBox box      = previewWindowBox(window);
            const int  rounding = window->presentation().rounding() * monitor->m_scale * (card.box.w / monitor->m_transformedSize.x);
            drawSurfaceTree(root, box, card.box, monitor, previewWindowAlpha(window), rounding);
        }

        void renderWindowPass(const SWorkspaceCard& card, const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot, const bool floatingPass) {
            PHLWINDOW  deferredFocusedWindow;
            const auto workspaceFocusedWindow = card.workspace ? card.workspace->getLastFocusedWindow() : PHLWINDOW{};
            const auto focusedWindow          = workspaceFocusedWindow ? workspaceFocusedWindow : snapshot.focusedWindow;

            const auto renderWindowList = [&](const std::vector<PHLWINDOW>& windows) {
                for (const auto& window : windows) {
                    if (!shouldPreviewWindow(window, floatingPass))
                        continue;

                    if (window == focusedWindow) {
                        deferredFocusedWindow = window;
                        continue;
                    }

                    renderWindowPreview(window, card, monitor);
                }
            };

            if (card.workspace) {
                if (const auto it = snapshot.workspaceWindows.find(activePlugin()->workspaces().workspaceId(card.workspace)); it != snapshot.workspaceWindows.end())
                    renderWindowList(it->second);
            }

            renderWindowList(snapshot.pinnedWindows);

            if (deferredFocusedWindow)
                renderWindowPreview(deferredFocusedWindow, card, monitor);
        }

        void renderWorkspacePreview(const SWorkspaceCard& card, const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) {
            activePlugin()->renderServices().addRect(card.box, colors::workspacePreviewBackground());

            if (card.special && !card.workspace)
                return;

            renderLayerGroupPreview(snapshot.layers[0], card, monitor);
            renderLayerGroupPreview(snapshot.layers[1], card, monitor);

            if (card.workspace) {
                renderWindowPass(card, monitor, snapshot, false);
                renderWindowPass(card, monitor, snapshot, true);
            }

            renderLayerGroupPreview(snapshot.layers[2], card, monitor);
        }

        PHLWINDOW representativeWindow(const PHLWINDOW& window, SP<Layout::ITarget>& outTarget) {
            outTarget = window ? window->layoutTarget() : SP<Layout::ITarget>{};
            if (outTarget) {
                if (const auto representative = outTarget->window())
                    return representative;
            }
            return window;
        }

        SPreviewUnit makeViewportUnit(const PHLWINDOW& window, const PHLMONITOR& monitor, const CBox& contentBox) {
            SP<Layout::ITarget> target;
            const auto          representative = representativeWindow(window, target);
            if (!representative)
                return {};

            const bool pinned = activePlugin()->hyprland().windowIsPinned(window) || activePlugin()->hyprland().windowIsPinned(representative);

            return SPreviewUnit{
                .window   = representative,
                .box      = mapLogicalBoxToBox(previewWindowBox(representative), contentBox, monitor),
                .pinned   = pinned,
                .floating = representative->isFloating(),
                .tiled    = !pinned && !representative->isFloating(),
            };
        }

        void appendViewportUnits(SPreviewModel& model, const SWorkspaceCard& card, const PHLMONITOR& monitor) {
            std::vector<SPreviewUnit> tiledUnits;
            std::vector<SPreviewUnit> floatingUnits;
            std::vector<SPreviewUnit> pinnedUnits;
            std::unordered_set<const void*> seenTargets;

            for (const auto& window : activePlugin()->hyprland().windows()) {
                if (!window || !window->mapped() || window->isHidden())
                    continue;

                const bool pinned = activePlugin()->hyprland().windowIsPinned(window);
                if (!pinned) {
                    if (!card.workspace || window->m_workspace != card.workspace)
                        continue;
                }

                if (!activePlugin()->workspaces().windowBelongsToMonitor(window, monitor))
                    continue;

                const auto target = window->layoutTarget();
                const void* key   = target ? static_cast<const void*>(target.get()) : static_cast<const void*>(window.get());
                if (!seenTargets.insert(key).second)
                    continue;

                auto unit = makeViewportUnit(window, monitor, model.contentBox);
                if (!unit.window)
                    continue;

                if (unit.pinned)
                    pinnedUnits.push_back(std::move(unit));
                else if (unit.floating)
                    floatingUnits.push_back(std::move(unit));
                else
                    tiledUnits.push_back(std::move(unit));
            }

            for (auto& unit : tiledUnits)
                model.units.push_back(std::move(unit));
            for (auto& unit : floatingUnits)
                model.units.push_back(std::move(unit));
            for (auto& unit : pinnedUnits)
                model.units.push_back(std::move(unit));
        }

        bool sameTarget(const PHLWINDOW& a, const PHLWINDOW& b) {
            if (!a || !b)
                return false;
            const auto targetA = a->layoutTarget();
            const auto targetB = b->layoutTarget();
            if (targetA && targetB)
                return targetA == targetB;
            return a == b;
        }

        void renderWindowSelectionOutline(const CBox& box, const CBox& clipBox) {
            constexpr double OUTER_BORDER = 2.0;
            constexpr double INNER_BORDER = 2.0;

            auto& services = activePlugin()->renderServices();
            services.addOutline(box, OUTER_BORDER, colors::windowSelectionOuterBorder(), clipBox);

            const CBox innerBox = deflateBox(box, OUTER_BORDER);
            if (innerBox.w > 0.0 && innerBox.h > 0.0)
                services.addOutline(innerBox, INNER_BORDER, activePlugin()->config().windowModeBorderColor(), clipBox);
        }

    } // namespace

    SWorkspacePreviewSnapshot CWorkspacePreviewRenderer::buildSnapshot(const PHLMONITOR& monitor) const {
        SWorkspacePreviewSnapshot snapshot;
        const auto                focusState = Desktop::focusState();
        snapshot.focusedWindow               = focusState ? focusState->window() : PHLWINDOW{};

        for (size_t i = 0; i < monitor->m_layerSurfaceLayers.size(); ++i) {
            for (const auto& weakLayer : monitor->m_layerSurfaceLayers[i]) {
                const auto layer = weakLayer.lock();
                if (!layerVisibleOnMonitor(layer, monitor))
                    continue;

                if (activePlugin()->overlays().layerShouldRenderAsOverlay(layer)) {
                    snapshot.overlayLayers.push_back(layer);
                    continue;
                }

                if (i < snapshot.layers.size())
                    snapshot.layers[i].push_back(layer);
            }
        }

        for (const auto& window : activePlugin()->hyprland().windows()) {
            if (!window || !window->mapped() || window->isHidden())
                continue;

            if (!activePlugin()->workspaces().windowBelongsToMonitor(window, monitor))
                continue;

            if (activePlugin()->hyprland().windowIsPinned(window))
                snapshot.pinnedWindows.push_back(window);
            else if (window->m_workspace)
                snapshot.workspaceWindows[activePlugin()->workspaces().workspaceId(window->m_workspace)].push_back(window);
        }

        return snapshot;
    }

    bool CWorkspacePreviewRenderer::sameWindowUnit(const PHLWINDOW& a, const PHLWINDOW& b) const {
        return sameTarget(a, b);
    }

    PHLMONITOR CWorkspacePreviewRenderer::sourceMonitorForCard(const SWorkspaceCard& card, const PHLMONITOR& fallback) const {
        if (const auto monitor = activePlugin()->hyprland().monitorFromID(card.sourceMonitorID); monitor)
            return monitor;

        return fallback;
    }

    SPreviewModel CWorkspacePreviewRenderer::buildCardModelFor(const SWorkspaceCard& card, const PHLMONITOR& fallbackMonitor, const bool expanded) const {
        return buildCardModel(card, sourceMonitorForCard(card, fallbackMonitor), expanded);
    }

    const SPreviewUnit* CWorkspacePreviewRenderer::unitForWindow(const SPreviewModel& model, const PHLWINDOW& window) const {
        if (!window)
            return nullptr;

        for (const auto& unit : model.units) {
            if (unit.window && sameWindowUnit(unit.window, window))
                return &unit;
        }

        return nullptr;
    }

    namespace {

        bool workspaceUsesWholeDropTarget(const PHLWORKSPACE& workspace) {
            if (!workspace)
                return false;

            const auto space = workspace->space();
            if (!space)
                return false;

            const auto algorithm = space->algorithm();
            if (!algorithm)
                return false;

            const auto& tiled = algorithm->tiledAlgo();
            return tiled && dynamic_cast<Layout::Tiled::CScrollingAlgorithm*>(tiled.get()) != nullptr;
        }

    } // namespace

    SPreviewModel CWorkspacePreviewRenderer::buildCardModel(const SWorkspaceCard& card, const PHLMONITOR& sourceMonitor, const bool) const {
        SPreviewModel model;
        if (!sourceMonitor)
            return model;

        model.contentBox               = previewContentBox(card.box, sourceMonitor);
        model.viewportBox              = model.contentBox;
        model.wholeWorkspaceDropTarget = workspaceUsesWholeDropTarget(card.workspace);
        appendViewportUnits(model, card, sourceMonitor);
        return model;
    }

    SCardDropLayout CWorkspacePreviewRenderer::buildDropLayout(const SPreviewModel& model, const CBox& cardBox) const {
        SCardDropLayout layout;

        CBox defaultBox = model.contentBox;
        if (defaultBox.w <= 0.5 || defaultBox.h <= 0.5)
            defaultBox = cardBox;
        layout.defaultSlot = SWindowDropSlot{
            .placement = {.mode = SWindowDropPlacement::EMode::DEFAULT},
            .ghostBox  = defaultBox,
        };
        if (model.wholeWorkspaceDropTarget)
            return layout;

        for (const auto& unit : model.units) {
            if (!unit.tiled || !unit.window || unit.box.w <= 0.5 || unit.box.h <= 0.5)
                continue;

            layout.unitSlots.push_back(SWindowDropSlot{
                .placement = {.mode = SWindowDropPlacement::EMode::TILE, .swapWindow = unit.window},
                .ghostBox  = unit.box,
            });
        }

        return layout;
    }

    const SWindowDropSlot* CWorkspacePreviewRenderer::nearestUnitDropSlot(const SCardDropLayout& layout, const Vector2D& position) const {
        const SWindowDropSlot* best     = nullptr;
        double                 bestDist = std::numeric_limits<double>::max();

        for (const auto& slot : layout.unitSlots) {
            if (slot.placement.mode != SWindowDropPlacement::EMode::TILE || !slot.placement.swapWindow.lock())
                continue;

            if (slot.ghostBox.containsPoint(position))
                return &slot;

            const double clampedX = std::clamp(position.x, slot.ghostBox.x, slot.ghostBox.x + slot.ghostBox.w);
            const double clampedY = std::clamp(position.y, slot.ghostBox.y, slot.ghostBox.y + slot.ghostBox.h);
            const double dx       = clampedX - position.x;
            const double dy       = clampedY - position.y;
            const double dist     = dx * dx + dy * dy;
            if (dist < bestDist) {
                bestDist = dist;
                best     = &slot;
            }
        }

        return best;
    }

    const SPreviewUnit* CWorkspacePreviewRenderer::hitTestUnit(const SPreviewModel& model, const Vector2D& position) const {
        for (auto it = model.units.rbegin(); it != model.units.rend(); ++it) {
            if (it->box.containsPoint(position))
                return &(*it);
        }

        return nullptr;
    }

    void CWorkspacePreviewRenderer::renderWindowGhost(const PHLWINDOW& window, const CBox& box) const {
        if (!window || box.w <= 0.0 || box.h <= 0.0)
            return;

        auto& services = activePlugin()->renderServices();
        services.addRect(expandedBox(box, 4.0), colors::accent());
        services.addRect(box, colors::workspacePreviewBackground());
        if (window->mapped() && !window->isHidden()) {
            if (const auto root = window->wlSurface()->resource())
                drawSurfaceTreeToBox(root, previewWindowBox(window), box, box, 0.92F, 0);
        }
        services.addOutline(box, 2.0, colors::accentOpaque());
    }

    void CWorkspacePreviewRenderer::renderDropGhost(const PHLWINDOW& window, const CBox& box) const {
        if (!window || box.w <= 0.0 || box.h <= 0.0)
            return;

        auto& services = activePlugin()->renderServices();
        services.addRect(box, colors::componentSelected());
        services.addOutline(box, 2.0, activePlugin()->config().windowModeBorderColor());
    }

    void CWorkspacePreviewRenderer::renderCard(const SWorkspaceCard& card, const PHLMONITOR& sourceMonitor, const PHLMONITOR& selectedMonitor,
                                               const SWorkspacePreviewSnapshot& snapshot) const {
        const bool current  = activePlugin()->workspaces().cardIsActive(card, sourceMonitor);
        const bool selected = activePlugin()->workspaces().cardIsSelected(card);

        if (selected)
            activePlugin()->renderServices().addRect(activePlugin()->renderServices().expandedBox(card.box, current ? 11.0 : 7.0),
                                                     current ? colors::activeCardSelectionGlow() : colors::inactiveCardSelectionGlow());

        const auto activeColor = card.sourceOutputName.empty() ? colors::accent() : activePlugin()->config().outputColor(card.sourceOutputName);
        activePlugin()->renderServices().addRect(activePlugin()->renderServices().expandedBox(card.box, current ? 7.0 : 3.0), current ? activeColor : colors::inactiveCardBorder());

        const bool selectionMode = activePlugin()->selection().windowMode() != EWindowKeyboardMode::NONE;
        const auto& windowDrag   = activePlugin()->overviewPointer().windowDrag();
        const bool dropTarget = windowDrag.active && windowDrag.targetValid && windowDrag.targetCardID == card.id && windowDrag.targetCardSpecial == card.special;
        SPreviewModel model;
        const bool hasModel = selected || dropTarget;
        if (hasModel)
            model = buildCardModel(card, sourceMonitor, selected || dropTarget);

        renderWorkspacePreview(card, sourceMonitor, snapshot);

        if (dropTarget) {
            auto&                  services   = activePlugin()->renderServices();
            const SCardDropLayout  dropLayout = buildDropLayout(model, card.box);
            if (windowDrag.placement.mode == SWindowDropPlacement::EMode::TILE) {
                const auto borderColor = activePlugin()->config().windowModeBorderColor();
                for (const auto& slot : dropLayout.unitSlots)
                    services.addOutline(slot.ghostBox, 1.5, borderColor, card.box);
            } else if (windowDrag.placement.mode == SWindowDropPlacement::EMode::DEFAULT) {
                services.addOutline(dropLayout.defaultSlot.ghostBox, 1.5, activePlugin()->config().windowModeBorderColor(), card.box);
            }
        }

        if (hasModel && selectionMode) {
            const auto selectedWindow = activePlugin()->selection().selectedWindow();
            if (selectedWindow) {
                for (const auto& unit : model.units) {
                    if (unit.tiled || unit.pinned || unit.floating) {
                        if (sameTarget(unit.window, selectedWindow)) {
                            renderWindowSelectionOutline(unit.box, card.box);
                            break;
                        }
                    }
                }
            }
        }

        if (card.label.empty())
            return;

        const auto texture      = ui::labelTexture("overview", card.label, colors::textPrimary(), 26, 700);
        const bool showOwner    = !card.special && card.workspace && selectedMonitor && card.sourceMonitorID != selectedMonitor->m_id && !card.sourceOutputName.empty();
        const auto ownerTexture = showOwner ? ui::labelTexture("overview", card.sourceOutputName, colors::textPrimary(), 16, 600) : SP<Render::ITexture>{};
        if (!texture || !texture->ok() || (showOwner && (!ownerTexture || !ownerTexture->ok())))
            return;

        const double ownerGap = showOwner ? 4.0 : 0.0;
        const double contentW = showOwner ? std::max(texture->m_size.x, ownerTexture->m_size.x) : texture->m_size.x;
        const double labelW   = std::min(contentW, std::max(1.0, card.box.w - 44.0));
        const double labelH   = texture->m_size.y + ownerGap + (showOwner ? ownerTexture->m_size.y : 0.0);
        const CBox   labelBox{card.box.x + 22.0, card.box.y + 18.0, labelW, labelH};
        activePlugin()->renderServices().addRect(activePlugin()->renderServices().expandedBox(labelBox, 8.0), colors::labelBackdrop(), 10);
        activePlugin()->renderServices().addTexture(texture, CBox{labelBox.x, labelBox.y, texture->m_size.x, texture->m_size.y}, 1.0F, 0, labelBox);
        if (showOwner)
            activePlugin()->renderServices().addTexture(ownerTexture, CBox{labelBox.x, labelBox.y + texture->m_size.y + ownerGap, ownerTexture->m_size.x, ownerTexture->m_size.y},
                                                        1.0F, 0, labelBox);
    }

    void CWorkspacePreviewRenderer::renderEmptyWorkspaceBackground(const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) const {
        const auto viewSize = monitor->m_transformedSize;
        activePlugin()->renderServices().addRect(CBox{0, 0, viewSize.x, viewSize.y}, colors::opaqueBlack());

        const SWorkspaceCard backgroundCard{.box = CBox{0, 0, viewSize.x, viewSize.y}};
        renderLayerGroupPreview(snapshot.layers[0], backgroundCard, monitor);
    }

    void CWorkspacePreviewRenderer::renderOverlayLayers(const PHLMONITOR& monitor, const SWorkspacePreviewSnapshot& snapshot) const {
        renderOverlayLayerGroup(snapshot.overlayLayers, monitor);
    }

} // namespace hyprdeck
