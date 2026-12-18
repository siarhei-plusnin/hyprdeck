#include "layout.hpp"

#include "constants.hpp"
#include "plugin.hpp"
#include "workspace_filter.hpp"
#include "workspace_filter_match.hpp"
#include "workspaces.hpp"

#include <output/Monitor.hpp>
#include <managers/input/InputManager.hpp>
#include <render/Renderer.hpp>
#include <workspace/HLWorkspace.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <string>

namespace hyprdeck {
    namespace {

        struct SLayoutMetrics {
            Vector2D viewSize;
            double   cardW       = 0.0;
            double   cardH       = 0.0;
            double   gap         = 0.0;
            double   y           = 0.0;
            double   specialW    = 0.0;
            double   specialH    = 0.0;
            double   specialY    = 0.0;
            double   specialGap  = 0.0;
            bool     hasSpecials = false;
        };

        struct SLayoutInputs {
            SLayoutSignature          signature;
            std::vector<WORKSPACEID>  normalWorkspaceIDs;
            std::vector<PHLWORKSPACE> specialWorkspaces;
            WORKSPACEID               lastWorkspace   = 0;
            WORKSPACEID               activeNormalID  = WORKSPACE_INVALID;
            WORKSPACEID               activeSpecialID = WORKSPACE_INVALID;
            bool                      showNewSpecial  = false;
        };

        struct SCardSpec {
            WORKSPACEID  id = WORKSPACE_INVALID;
            PHLWORKSPACE workspace;
            PHLMONITOR   sourceMonitor;
            std::string  label;
            double       x                 = 0.0;
            double       y                 = 0.0;
            double       w                 = 0.0;
            double       h                 = 0.0;
            bool         special           = false;
        };

        bool sameLayoutSignature(const SLayoutSignature& lhs, const SLayoutSignature& rhs) {
            return lhs.hostMonitorID == rhs.hostMonitorID && lhs.selectedMonitorID == rhs.selectedMonitorID && lhs.transformedW == rhs.transformedW &&
                lhs.transformedH == rhs.transformedH && lhs.pixelW == rhs.pixelW && lhs.pixelH == rhs.pixelH && lhs.zoom == rhs.zoom &&
                lhs.cameraX == rhs.cameraX && lhs.specialCameraX == rhs.specialCameraX && lhs.resetCamera == rhs.resetCamera &&
                lhs.selectedRow == rhs.selectedRow && lhs.selectedNormalID == rhs.selectedNormalID && lhs.selectedSpecialID == rhs.selectedSpecialID &&
                lhs.activeNormalID == rhs.activeNormalID && lhs.activeSpecialID == rhs.activeSpecialID && lhs.lastWorkspace == rhs.lastWorkspace &&
                lhs.showNewSpecial == rhs.showNewSpecial && lhs.normalWorkspaceIDs == rhs.normalWorkspaceIDs && lhs.normalWorkspaceKeys == rhs.normalWorkspaceKeys &&
                lhs.specialWorkspaceKeys == rhs.specialWorkspaceKeys && lhs.workspaceFilter == rhs.workspaceFilter;
        }

        std::vector<WORKSPACEID> defaultNormalWorkspaceIDs(const WORKSPACEID lastWorkspace) {
            std::vector<WORKSPACEID> ids;
            const auto               namedWorkspaces = activePlugin()->workspaces().namedNormalWorkspacesToShow();
            ids.reserve(namedWorkspaces.size() + static_cast<size_t>(std::max<WORKSPACEID>(0, lastWorkspace)));

            for (const auto& workspace : namedWorkspaces)
                ids.push_back(activePlugin()->workspaces().workspaceId(workspace));

            for (WORKSPACEID id = 1; id <= lastWorkspace; ++id)
                ids.push_back(id);

            return ids;
        }

        std::vector<std::string> normalWorkspaceKeys(const std::vector<WORKSPACEID>& ids) {
            std::vector<std::string> keys;
            keys.reserve(ids.size());

            for (const auto id : ids) {
                const auto workspace = activePlugin()->workspaces().workspaceById(id);
                const auto owner     = activePlugin()->workspaces().workspaceMonitor(workspace);
                keys.push_back(std::to_string(id) + ":" + (workspace ? workspace->displayName() : std::string{}) + ":" + std::to_string(owner ? owner->m_id : MONITOR_INVALID));
            }

            return keys;
        }

        std::vector<std::string> specialWorkspaceKeys(const std::vector<PHLWORKSPACE>& workspaces) {
            std::vector<std::string> keys;
            keys.reserve(workspaces.size());

            for (const auto& workspace : workspaces) {
                const auto owner = activePlugin()->workspaces().workspaceMonitor(workspace);
                keys.push_back(workspace->addressableName() + ":" + workspace->displayName() + ":" + std::to_string(owner ? owner->m_id : MONITOR_INVALID));
            }

            return keys;
        }

        SLayoutInputs layoutInputs(const PHLMONITOR& hostMonitor, const PHLMONITOR& selectedMonitor, const SLayoutState& layout) {
            const auto    selection     = activePlugin()->selection().snapshot();
            const auto&   overview      = activePlugin()->overview();
            const auto&   workspaces    = activePlugin()->workspaces();
            const auto    lastWorkspace = workspaces.lastWorkspaceToShow();
            auto          rows = activePlugin()->workspaceFilterMatcher().apply(selectedMonitor, defaultNormalWorkspaceIDs(lastWorkspace), workspaces.specialWorkspacesToShow());
            auto          normalIDs         = std::move(rows.normalWorkspaceIDs);
            auto          specialWorkspaces = std::move(rows.specialWorkspaces);
            const auto    activeNormalID    = workspaces.activeNormalWorkspaceID(selectedMonitor);
            const auto    activeSpecialID   = workspaces.activeSpecialWorkspaceID(selectedMonitor);
            const bool    showNewSpecial    =
                selection.newSpecialTarget && selection.windowMode != EWindowKeyboardMode::NONE && !activePlugin()->workspaceFilter().applied();

            SLayoutInputs inputs{
                .signature =
                    SLayoutSignature{
                        .hostMonitorID        = hostMonitor->m_id,
                        .selectedMonitorID    = selectedMonitor->m_id,
                        .transformedW         = hostMonitor->m_transformedSize.x,
                        .transformedH         = hostMonitor->m_transformedSize.y,
                        .pixelW               = selectedMonitor->m_transformedSize.x,
                        .pixelH               = selectedMonitor->m_transformedSize.y,
                        .zoom                 = overview.zoom(),
                        .cameraX              = layout.cameraX,
                        .specialCameraX       = layout.specialCameraX,
                        .resetCamera          = layout.resetCamera,
                        .selectedRow          = selection.selectedRow,
                        .selectedNormalID     = selection.selectedNormalID,
                        .selectedSpecialID    = selection.selectedSpecialID,
                        .activeNormalID       = activeNormalID,
                        .activeSpecialID      = activeSpecialID,
                        .lastWorkspace        = lastWorkspace,
                        .showNewSpecial       = showNewSpecial,
                        .normalWorkspaceIDs   = normalIDs,
                        .normalWorkspaceKeys  = normalWorkspaceKeys(normalIDs),
                        .specialWorkspaceKeys = specialWorkspaceKeys(specialWorkspaces),
                        .workspaceFilter      = std::string{activePlugin()->workspaceFilter().text()},
                    },
                .normalWorkspaceIDs = std::move(normalIDs),
                .specialWorkspaces  = std::move(specialWorkspaces),
                .lastWorkspace      = lastWorkspace,
                .activeNormalID     = activeNormalID,
                .activeSpecialID    = activeSpecialID,
                .showNewSpecial     = showNewSpecial,
            };

            return inputs;
        }

        void storeCleanLayoutSignature(const SLayoutInputs& inputs, SLayoutState& layout) {
            const auto  selection = activePlugin()->selection().snapshot();
            const auto& overview  = activePlugin()->overview();
            auto        signature = inputs.signature;

            signature.zoom              = overview.zoom();
            signature.cameraX           = layout.cameraX;
            signature.specialCameraX    = layout.specialCameraX;
            signature.resetCamera       = layout.resetCamera;
            signature.selectedRow       = selection.selectedRow;
            signature.selectedNormalID  = selection.selectedNormalID;
            signature.selectedSpecialID = selection.selectedSpecialID;

            layout.signature      = std::move(signature);
            layout.signatureValid = true;
            layout.dirty          = false;
        }

        double monitorAspect(const PHLMONITOR& monitor) {
            constexpr double MIN_CARD_ASPECT = 16.0 / 9.0;
            return std::max(MIN_CARD_ASPECT, monitor->m_transformedSize.x / std::max(1.0, monitor->m_transformedSize.y));
        }

        SLayoutMetrics layoutMetrics(const PHLMONITOR& hostMonitor, const PHLMONITOR& selectedMonitor, const bool hasNormals, const bool hasSpecials) {
            const double zoom = activePlugin()->overview().zoom();

            const auto   viewSize  = hostMonitor->m_transformedSize;
            const double aspect    = monitorAspect(selectedMonitor);
            const double maxCardH  = viewSize.y * NORMAL_CARD_MAX_HEIGHT_RATIO;
            double       baseCardW = viewSize.x * NORMAL_CARD_WIDTH_RATIO;
            double       baseCardH = baseCardW / aspect;

            if (baseCardH > maxCardH) {
                baseCardH = maxCardH;
                baseCardW = baseCardH * aspect;
            }

            double cardW = baseCardW * zoom;
            double cardH = cardW / aspect;

            if (cardH > maxCardH) {
                cardH = maxCardH;
                cardW = cardH * aspect;
            }

            const double gap          = std::max(MIN_CARD_GAP, viewSize.x * CARD_GAP_RATIO * zoom);
            const double specialScale = zoom < SPECIAL_CARD_SCALE_THRESHOLD ? zoom / SPECIAL_CARD_SCALE_THRESHOLD : 1.0;
            const double specialH     = hasSpecials ? baseCardH * SPECIAL_CARD_HEIGHT_RATIO * specialScale : 0.0;
            const double specialW     = specialH * aspect;
            const double rowGap       = hasNormals && hasSpecials ? std::max(MIN_ROW_GAP, viewSize.y * ROW_GAP_RATIO) : 0.0;
            const double totalH       = (hasNormals ? cardH : 0.0) + rowGap + specialH;
            const double y            = (viewSize.y - totalH) / 2.0;

            return SLayoutMetrics{
                .viewSize    = viewSize,
                .cardW       = cardW,
                .cardH       = cardH,
                .gap         = gap,
                .y           = y,
                .specialW    = specialW,
                .specialH    = specialH,
                .specialY    = hasNormals ? y + cardH + rowGap : y,
                .specialGap  = gap,
                .hasSpecials = hasSpecials,
            };
        }

        std::optional<size_t> cardSpecIndex(const std::vector<SCardSpec>& specs, const WORKSPACEID id) {
            for (size_t i = 0; i < specs.size(); ++i) {
                if (specs[i].id == id)
                    return i;
            }

            return std::nullopt;
        }

        std::optional<size_t> workspaceIDIndex(const std::vector<WORKSPACEID>& ids, const WORKSPACEID id) {
            for (size_t i = 0; i < ids.size(); ++i) {
                if (ids[i] == id)
                    return i;
            }

            return std::nullopt;
        }

        std::vector<double> computeCenters(const std::vector<SCardSpec>& specs, const double gap) {
            std::vector<double> centers(specs.size(), 0.0);
            if (specs.empty())
                return centers;

            centers.front() = specs.front().w / 2.0;
            for (size_t i = 1; i < specs.size(); ++i)
                centers[i] = centers[i - 1] + (specs[i - 1].w / 2.0) + gap + (specs[i].w / 2.0);

            return centers;
        }

        std::optional<double> oldCardWorldCenter(const std::vector<SWorkspaceCard>& cards, const std::vector<double>& centers, const WORKSPACEID id) {
            for (size_t i = 0; i < cards.size() && i < centers.size(); ++i) {
                if (cards[i].id == id)
                    return centers[i];
            }

            return std::nullopt;
        }

        double clampCameraToCenters(const double value, const std::vector<double>& centers) {
            if (centers.empty())
                return 0.0;
            if (centers.size() == 1)
                return centers.front();

            return std::clamp(value, centers.front(), centers.back());
        }

        double cameraFraction(const double value, const std::vector<double>& centers) {
            if (centers.size() < 2)
                return 0.0;

            const double range = centers.back() - centers.front();
            if (range <= 0.0)
                return 0.0;

            return std::clamp((value - centers.front()) / range, 0.0, 1.0);
        }

        double cameraAtFraction(const std::vector<double>& centers, const double fraction) {
            if (centers.empty())
                return 0.0;
            if (centers.size() == 1)
                return centers.front();

            return centers.front() + (centers.back() - centers.front()) * std::clamp(fraction, 0.0, 1.0);
        }

        SWorkspaceCard makeCard(const SCardSpec& spec, const double cameraX, const Vector2D& viewSize) {
            const double x = (viewSize.x / 2.0) + (spec.x - cameraX) - (spec.w / 2.0);
            return SWorkspaceCard{
                .id               = spec.id,
                .box              = CBox{x, spec.y, spec.w, spec.h},
                .workspace        = spec.workspace,
                .sourceMonitorID  = spec.sourceMonitor ? spec.sourceMonitor->m_id : MONITOR_INVALID,
                .sourceOutputName = spec.sourceMonitor ? spec.sourceMonitor->m_name : std::string{},
                .label            = spec.label,
                .special          = spec.special,
            };
        }

    } // namespace

    const std::vector<SWorkspaceCard>& CWorkspaceLayoutController::cards() const {
        return m_state.cards;
    }

    const std::vector<SWorkspaceCard>& CWorkspaceLayoutController::specialCards() const {
        return m_state.specialCards;
    }

    bool CWorkspaceLayoutController::cardsEmpty() const {
        return m_state.cards.empty();
    }

    bool CWorkspaceLayoutController::specialCardsEmpty() const {
        return m_state.specialCards.empty();
    }

    size_t CWorkspaceLayoutController::cardCount() const {
        return m_state.cards.size();
    }

    size_t CWorkspaceLayoutController::specialCardCount() const {
        return m_state.specialCards.size();
    }

    double CWorkspaceLayoutController::cameraX() const {
        return m_state.cameraX;
    }

    double CWorkspaceLayoutController::specialCameraX() const {
        return m_state.specialCameraX;
    }

    void CWorkspaceLayoutController::setCameraX(const double value) {
        m_state.cameraX = value;
    }

    void CWorkspaceLayoutController::setSpecialCameraX(const double value) {
        m_state.specialCameraX = value;
    }

    void CWorkspaceLayoutController::setResetCamera(const bool resetCamera) {
        m_state.resetCamera = resetCamera;
    }

    void CWorkspaceLayoutController::clearCards() {
        m_state.cards.clear();
        m_state.specialCards.clear();
        m_state.cardCenters.clear();
        m_state.specialCardCenters.clear();
    }

    double CWorkspaceLayoutController::clampCameraForCount(const double value, const size_t count) const {
        if (count == 0)
            return 0.0;
        if (m_state.cardCenters.size() == count)
            return clampCameraToCenters(value, m_state.cardCenters);

        const double maxCamera = static_cast<double>(count - 1) * m_state.stepX;
        return std::clamp(value, 0.0, maxCamera);
    }

    double CWorkspaceLayoutController::clampCamera(const double value) const {
        return clampCameraToCenters(value, m_state.cardCenters);
    }

    double CWorkspaceLayoutController::clampSpecialCamera(const double value, const size_t count) const {
        if (count == 0)
            return 0.0;
        if (m_state.specialCardCenters.size() == count)
            return clampCameraToCenters(value, m_state.specialCardCenters);

        const double maxCamera = static_cast<double>(count - 1) * m_state.specialStepX;
        return std::clamp(value, 0.0, maxCamera);
    }

    void CWorkspaceLayoutController::invalidate() {
        m_state.dirty = true;
    }

    void CWorkspaceLayoutController::adjustZoom(const double factor, const PHLMONITOR& monitor) {
        auto& overview = activePlugin()->overview();
        recalculateCards(monitor);

        const double normalRatio  = cameraFraction(m_state.cameraX, m_state.cardCenters);
        const double specialRatio = cameraFraction(m_state.specialCameraX, m_state.specialCardCenters);
        const double targetZoom   = std::clamp(overview.zoom() * factor, MIN_ZOOM, MAX_ZOOM);

        activePlugin()->animations().cancelZoomAnimation();
        const auto hostMonitor = overview.hostMonitor();
        if (activePlugin()->animations().animateZoom(overview.zoom(), targetZoom, normalRatio, specialRatio, hostMonitor)) {
            overview.damageHost();
            return;
        }

        applyZoom(targetZoom, normalRatio, specialRatio, monitor);
        overview.damageHost();
    }

    void CWorkspaceLayoutController::applyZoom(const double zoom, const double normalCameraRatio, const double specialCameraRatio, const PHLMONITOR& monitor) {
        auto& overview = activePlugin()->overview();

        overview.setZoom(zoom);
        invalidate();

        recalculateCards(monitor);
        m_state.cameraX        = cameraAtFraction(m_state.cardCenters, normalCameraRatio);
        m_state.specialCameraX = cameraAtFraction(m_state.specialCardCenters, specialCameraRatio);
        invalidate();
        recalculateCards(monitor);
    }

    void CWorkspaceLayoutController::recalculateCards(const PHLMONITOR& monitor) {
        if (!monitor)
            return;

        auto&      overview    = activePlugin()->overview();
        const auto hostMonitor = overview.hostMonitor();
        if (!hostMonitor)
            return;

        const auto viewSize = hostMonitor->m_transformedSize;
        if (viewSize.x <= 1 || viewSize.y <= 1) {
            m_state.cards.clear();
            m_state.specialCards.clear();
            m_state.cardCenters.clear();
            m_state.specialCardCenters.clear();
            m_state.signatureValid = false;
            m_state.dirty             = false;
            return;
        }

        overview.setZoom(overview.zoom());

        const auto inputs = layoutInputs(hostMonitor, monitor, m_state);
        if (!m_state.dirty && m_state.signatureValid && sameLayoutSignature(inputs.signature, m_state.signature))
            return;

        const auto selection        = activePlugin()->selection().snapshot();
        const auto oldNormalCenter  = oldCardWorldCenter(m_state.cards, m_state.cardCenters, selection.selectedNormalID);
        const auto oldSpecialCenter = oldCardWorldCenter(m_state.specialCards, m_state.specialCardCenters, selection.selectedSpecialID);

        m_state.cards.clear();
        m_state.specialCards.clear();
        m_state.cardCenters.clear();
        m_state.specialCardCenters.clear();

        const bool  resetCamera         = m_state.resetCamera;
        const auto& normalWorkspaceIDs  = inputs.normalWorkspaceIDs;
        const auto& specialWorkspaces   = inputs.specialWorkspaces;
        const bool  showNormalRow       = !normalWorkspaceIDs.empty();
        const bool  showSpecialRow      = !specialWorkspaces.empty() || inputs.showNewSpecial;
        const auto  metrics             = layoutMetrics(hostMonitor, monitor, showNormalRow, showSpecialRow);
        const auto  activeNormalID      = inputs.activeNormalID;
        const auto  activeSpecialID     = inputs.activeSpecialID;
        const bool  normalChanged       = selection.lastActiveNormalID != WORKSPACE_INVALID && activeNormalID != selection.lastActiveNormalID;
        const bool  specialChanged      = activeSpecialID != WORKSPACE_INVALID && activeSpecialID != selection.lastActiveSpecialID;
        const bool  centerActiveNormal  = selection.selectedNormalID != activeNormalID;
        const bool  centerActiveSpecial = selection.selectedSpecialID != activeSpecialID;

        // Build normal cards.
        std::vector<SCardSpec> normalSpecs;
        normalSpecs.reserve(normalWorkspaceIDs.size());
        for (const auto id : normalWorkspaceIDs) {
            auto workspace = activePlugin()->workspaces().workspaceById(id);
            if (!activePlugin()->workspaces().isNormalWorkspace(workspace))
                workspace = nullptr;
            const auto sourceMonitor = workspace ? activePlugin()->workspaces().workspaceMonitor(workspace) : monitor;

            SCardSpec spec{
                .id            = id,
                .workspace     = workspace,
                .sourceMonitor = sourceMonitor,
                .label         = workspace ? activePlugin()->workspaces().normalWorkspaceLabel(workspace) : std::to_string(id),
                .x             = 0.0,
                .y             = metrics.y,
                .w             = metrics.cardW,
                .h             = metrics.cardH,
                .special       = false,
            };

            normalSpecs.push_back(std::move(spec));
        }

        // Build special specs.
        std::vector<SCardSpec> specialSpecs;
        specialSpecs.reserve(specialWorkspaces.size());

        for (size_t i = 0; i < specialWorkspaces.size(); ++i) {
            const auto& workspace = specialWorkspaces[i];
            const auto  id        = activePlugin()->workspaces().specialWorkspaceId(workspace);
            const auto  sourceMonitor = activePlugin()->workspaces().workspaceMonitor(workspace);

            SCardSpec spec{
                .id            = id,
                .workspace     = workspace,
                .sourceMonitor = sourceMonitor,
                .label         = activePlugin()->workspaces().specialWorkspaceLabel(workspace),
                .x             = 0.0,
                .y             = metrics.specialY,
                .w             = metrics.specialW,
                .h             = metrics.specialH,
                .special       = true,
            };

            specialSpecs.push_back(std::move(spec));
        }

        if (inputs.showNewSpecial) {
            specialSpecs.push_back(SCardSpec{
                .id            = WORKSPACE_NEW_SPECIAL,
                .workspace     = nullptr,
                .sourceMonitor = monitor,
                .label         = "new special",
                .x             = 0.0,
                .y             = metrics.specialY,
                .w             = metrics.specialW,
                .h             = metrics.specialH,
                .special       = true,
            });
        }

        // Normal row camera.
        double newCameraX = m_state.cameraX;
        if (!normalSpecs.empty()) {
            m_state.cardCenters = computeCenters(normalSpecs, metrics.gap);
            const auto activeIndex = workspaceIDIndex(normalWorkspaceIDs, activeNormalID);
            const size_t targetIndex = activeIndex.value_or(0);
            const auto targetID      = normalWorkspaceIDs[targetIndex];

            if (resetCamera || (normalChanged && centerActiveNormal)) {
                newCameraX = m_state.cardCenters[targetIndex];
                if (normalChanged)
                    activePlugin()->selection().setSelectedNormalID(targetID);
            } else if (normalChanged) {
                activePlugin()->selection().setSelectedNormalID(targetID);
            } else if (const auto selectedIndex = workspaceIDIndex(normalWorkspaceIDs, selection.selectedNormalID); selectedIndex && oldNormalCenter) {
                newCameraX += m_state.cardCenters[*selectedIndex] - *oldNormalCenter;
            }

            newCameraX = clampCameraToCenters(newCameraX, m_state.cardCenters);
        } else {
            newCameraX = 0.0;
            activePlugin()->selection().setSelectedNormalID(WORKSPACE_INVALID);
        }
        m_state.cameraX = newCameraX;
        activePlugin()->selection().setLastActiveNormalID(activeNormalID);

        // Special row camera.
        double newSpecialCameraX = m_state.specialCameraX;
        if (!specialSpecs.empty()) {
            m_state.specialCardCenters = computeCenters(specialSpecs, metrics.specialGap);
            const auto   activeIndex    = cardSpecIndex(specialSpecs, activeSpecialID);
            const size_t targetIndex    = activeIndex.value_or(0);

            if (resetCamera || (specialChanged && centerActiveSpecial)) {
                if (activeSpecialID != WORKSPACE_INVALID || resetCamera)
                    newSpecialCameraX = m_state.specialCardCenters[targetIndex];
                if (specialChanged)
                    activePlugin()->selection().setSelectedSpecialID(activeSpecialID);
            } else if (specialChanged) {
                activePlugin()->selection().setSelectedSpecialID(activeSpecialID);
            } else if (const auto selectedIndex = cardSpecIndex(specialSpecs, selection.selectedSpecialID); selectedIndex && oldSpecialCenter) {
                newSpecialCameraX += m_state.specialCardCenters[*selectedIndex] - *oldSpecialCenter;
            }

            newSpecialCameraX = clampCameraToCenters(newSpecialCameraX, m_state.specialCardCenters);
        } else {
            newSpecialCameraX = 0.0;
        }
        m_state.specialCameraX = newSpecialCameraX;
        activePlugin()->selection().setLastActiveSpecialID(activeSpecialID);
        m_state.resetCamera = false;

        m_state.stepX        = metrics.cardW + metrics.gap;
        m_state.specialStepX = metrics.specialW + metrics.specialGap;

        // Materialize cards.
        m_state.cards.reserve(normalSpecs.size());
        for (size_t i = 0; i < normalSpecs.size(); ++i) {
            auto& spec = normalSpecs[i];
            spec.x     = i < m_state.cardCenters.size() ? m_state.cardCenters[i] : 0.0;
            m_state.cards.push_back(makeCard(spec, m_state.cameraX, viewSize));
        }

        m_state.specialCards.reserve(specialSpecs.size());
        for (size_t i = 0; i < specialSpecs.size(); ++i) {
            auto& spec = specialSpecs[i];
            spec.x     = i < m_state.specialCardCenters.size() ? m_state.specialCardCenters[i] : 0.0;
            m_state.specialCards.push_back(makeCard(spec, m_state.specialCameraX, viewSize));
        }

        const auto beforeSelection = activePlugin()->selection().snapshot();
        activePlugin()->selection().ensureSelection(monitor);
        storeCleanLayoutSignature(inputs, m_state);
        const auto afterSelection = activePlugin()->selection().snapshot();
        if (beforeSelection.selectedRow != afterSelection.selectedRow || beforeSelection.selectedNormalID != afterSelection.selectedNormalID ||
            beforeSelection.selectedSpecialID != afterSelection.selectedSpecialID)
            invalidate();
    }

    Vector2D CWorkspaceLayoutController::cursorRenderPos(const PHLMONITOR& monitor) const {
        return (activePlugin()->hyprland().mouseCoords() - monitor->m_position) * monitor->m_scale;
    }

    const SWorkspaceCard* CWorkspaceLayoutController::cardAt(const Vector2D& position) const {
        for (const auto& card : m_state.cards) {
            if (card.box.containsPoint(position))
                return &card;
        }

        for (const auto& card : m_state.specialCards) {
            if (card.box.containsPoint(position))
                return &card;
        }

        return nullptr;
    }

    EDragRow CWorkspaceLayoutController::rowAt(const Vector2D& position) const {
        for (const auto& card : m_state.cards) {
            if (card.box.containsPoint(position))
                return EDragRow::NORMAL;
        }

        for (const auto& card : m_state.specialCards) {
            if (card.box.containsPoint(position))
                return EDragRow::SPECIAL;
        }

        if (m_state.cards.empty())
            return !m_state.specialCards.empty() ? EDragRow::SPECIAL : EDragRow::NONE;

        double normalBottom = 0.0;
        for (const auto& card : m_state.cards)
            normalBottom = std::max(normalBottom, card.box.y + card.box.h);

        if (m_state.specialCards.empty())
            return EDragRow::NORMAL;

        double specialTop = std::numeric_limits<double>::max();
        for (const auto& card : m_state.specialCards)
            specialTop = std::min(specialTop, card.box.y);

        return position.y > (normalBottom + specialTop) / 2.0 ? EDragRow::SPECIAL : EDragRow::NORMAL;
    }

    double CWorkspaceLayoutController::clampRowCamera(const EDragRow row, const double value) const {
        switch (row) {
            case EDragRow::NORMAL: return clampCamera(value);
            case EDragRow::SPECIAL: return clampSpecialCamera(value, specialCardCount());
            case EDragRow::NONE: return value;
        }

        return value;
    }

    bool CWorkspaceLayoutController::setRowCamera(const EDragRow row, const double value) {
        const double next = clampRowCamera(row, value);
        if (row == EDragRow::NORMAL) {
            if (m_state.cameraX == next)
                return false;
            m_state.cameraX = next;
            activePlugin()->animations().cancelNormalCameraAnimation();
            invalidate();
            return true;
        }

        if (row == EDragRow::SPECIAL) {
            if (m_state.specialCameraX == next)
                return false;
            m_state.specialCameraX = next;
            activePlugin()->animations().cancelSpecialCameraAnimation();
            invalidate();
            return true;
        }

        return false;
    }

    bool CWorkspaceLayoutController::scrollRow(const EDragRow row, const double delta) {
        if (row == EDragRow::NORMAL)
            return setRowCamera(row, m_state.cameraX + delta);

        if (row == EDragRow::SPECIAL)
            return setRowCamera(row, m_state.specialCameraX + delta);

        return false;
    }

    bool CWorkspaceLayoutController::canScrollRow(const EDragRow row, const double direction) const {
        if (direction == 0.0)
            return false;

        const double probe = direction < 0.0 ? -1.0 : 1.0;
        if (row == EDragRow::NORMAL)
            return clampCamera(m_state.cameraX + probe) != m_state.cameraX;

        if (row == EDragRow::SPECIAL)
            return clampSpecialCamera(m_state.specialCameraX + probe, specialCardCount()) != m_state.specialCameraX;

        return false;
    }

    void CWorkspaceLayoutController::centerCard(const bool special, const WORKSPACEID id) {
        if (const auto monitor = activePlugin()->overview().selectedMonitor(); monitor)
            recalculateCards(monitor);

        if (special)
            centerSpecialCard(activePlugin()->workspaces().cardIndexByID(m_state.specialCards, id));
        else
            centerNormalCard(activePlugin()->workspaces().cardIndexByID(m_state.cards, id));
    }

    void CWorkspaceLayoutController::centerNormalCard(const int index) {
        if (index < 0)
            return;

        const auto monitor = activePlugin()->overview().selectedMonitor();
        if (!monitor)
            return;
        recalculateCards(monitor);

        if (index >= static_cast<int>(m_state.cardCenters.size()))
            return;

        const double next = m_state.cardCenters[static_cast<size_t>(index)];
        if (m_state.cameraX == next)
            return;

        if (const auto hostMonitor = activePlugin()->overview().hostMonitor(); activePlugin()->animations().animateNormalCamera(m_state.cameraX, next, hostMonitor))
            return;

        m_state.cameraX = next;
        invalidate();
    }

    void CWorkspaceLayoutController::centerSpecialCard(const int index) {
        if (index < 0)
            return;

        const auto monitor = activePlugin()->overview().selectedMonitor();
        if (!monitor)
            return;
        recalculateCards(monitor);

        if (index >= static_cast<int>(m_state.specialCardCenters.size()))
            return;

        const double next = m_state.specialCardCenters[static_cast<size_t>(index)];
        if (m_state.specialCameraX == next)
            return;

        if (const auto hostMonitor = activePlugin()->overview().hostMonitor(); activePlugin()->animations().animateSpecialCamera(m_state.specialCameraX, next, hostMonitor))
            return;

        m_state.specialCameraX = next;
        invalidate();
    }

} // namespace hyprdeck
