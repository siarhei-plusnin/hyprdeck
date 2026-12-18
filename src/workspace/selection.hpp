#pragma once

#include "runtime_types.hpp"

#include <helpers/math/Math.hpp>

#include <string>

namespace hyprdeck {

    struct SWorkspaceNavigationResult;

    class CSelectionController {
      public:
        SSelectionState       snapshot() const;
        ESelectedRow          selectedRow() const;
        WORKSPACEID           selectedNormalID() const;
        WORKSPACEID           selectedSpecialID() const;
        WORKSPACEID           lastActiveNormalID() const;
        WORKSPACEID           lastActiveSpecialID() const;
        void                  resetState();
        void                  setSelectedRow(ESelectedRow row);
        void                  setSelectedNormalID(WORKSPACEID id);
        void                  setSelectedSpecialID(WORKSPACEID id);
        void                  setLastActiveNormalID(WORKSPACEID id);
        void                  setLastActiveSpecialID(WORKSPACEID id);
        void                  setActiveSelection(WORKSPACEID activeNormalID, WORKSPACEID activeSpecialID);
        void                  ensureSelection(const PHLMONITOR& monitor);
        bool                  applyNavigationResult(const SWorkspaceNavigationResult& result);
        bool                  applySpecialNavigationResult(const SWorkspaceNavigationResult& result, const PHLMONITOR& monitor, bool centerSpecial);
        void                  syncToActiveWorkspace(const PHLMONITOR& monitor);
        void                  centerSelectedCard();
        void                  revealSpecialSelection(WORKSPACEID id);

        const SWorkspaceCard* selectedSpecialCard() const;
        const SWorkspaceCard* selectedNormalCard() const;
        std::string           selectedSpecialWorkspaceLabel() const;

        bool                  canDropWindowOnCard(const SWorkspaceCard& card, const PHLWINDOW& window, WORKSPACEID sourceCardID, bool sourceSpecial) const;
        bool                  dropWindowOnCard(const SWorkspaceCard& card, const PHLWINDOW& window, WORKSPACEID sourceCardID, bool sourceSpecial, const PHLMONITOR& monitor,
                                               const Vector2D* dropPos = nullptr, const Vector2D* dragDeltaRender = nullptr, const CBox* sourceUnitBox = nullptr,
                                               const SWindowDropPlacement* placement = nullptr);
        PHLWORKSPACE          dropWindowOnNewSpecial(const PHLWINDOW& window, const PHLMONITOR& monitor, const Vector2D* dropPos = nullptr);
        bool                  dropWindowAtPosition(const SWindowDragState& drag, const PHLMONITOR& monitor, const Vector2D& position);
        void                  selectWorkspaceAt(const Vector2D& position, const PHLMONITOR& monitor);
        void                  selectRow(ESelectedRow row, const PHLMONITOR& monitor);
        void                  toggleSelection(const PHLMONITOR& monitor);
        void                  openSelection(const PHLMONITOR& monitor);
        void                  switchNormalWorkspaceByID(WORKSPACEID id, const PHLMONITOR& monitor);
        void                  closeSelectedNormalWorkspaceWindows(const PHLMONITOR& monitor);
        void                  closeSelectedSpecialWorkspaceWindows(const PHLMONITOR& monitor);
        void                  moveSelection(int direction, const PHLMONITOR& monitor);
        void                  moveSelectedSpecialWorkspace(int direction, bool toEdge, const PHLMONITOR& monitor);
        void                  jumpSelection(int direction, const PHLMONITOR& monitor);

      private:
        PHLWORKSPACE    moveWindowToNewSpecial(const PHLWINDOW& window, const PHLMONITOR& monitor);
        void            commitWorkspaceSelection(const PHLMONITOR& monitor) const;

        SSelectionState m_state;
    };

} // namespace hyprdeck
