#pragma once

#include "constants.hpp"
#include "textinput.hpp"
#include "workspace_key.hpp"
#include <SharedDefs.hpp>
#include <desktop/DesktopTypes.hpp>
#include <helpers/math/Math.hpp>

#include <string>
#include <vector>

namespace hyprdeck {

    enum class EDragRow {
        NONE,
        NORMAL,
        SPECIAL,
    };

    enum class EDragMode {
        NONE,
        PAN,
        WINDOW,
        SPECIAL_CARD,
    };

    enum class EWindowKeyboardMode {
        NONE,
        WINDOW,
        CARRY,
    };

    enum class ESelectedRow {
        NORMAL,
        SPECIAL,
    };

    enum class EPromptMode {
        NONE,
        CREATE_SPECIAL,
        RENAME_SPECIAL,
    };

    enum class EConfirmationAction {
        NONE,
        CLOSE_NORMAL_WORKSPACE,
        CLOSE_WINDOW,
    };

    enum class EInputMode {
        INACTIVE,
        OVERVIEW,
        NAMING,
        FILTER,
        CONFIRMATION,
        SHORTCUTS,
    };

    struct SWorkspaceCard {
        WORKSPACEID  id              = 0;
        CBox         box             = {};
        PHLWORKSPACE workspace       = nullptr;
        MONITORID    sourceMonitorID = MONITOR_INVALID;
        std::string  sourceOutputName;
        std::string  label;
        bool         special = false;
    };

    struct SLayoutSignature {
        MONITORID                hostMonitorID     = MONITOR_INVALID;
        MONITORID                selectedMonitorID = MONITOR_INVALID;
        double                   transformedW      = 0.0;
        double                   transformedH      = 0.0;
        double                   pixelW            = 0.0;
        double                   pixelH            = 0.0;
        double                   zoom              = DEFAULT_ZOOM;
        double                   cameraX           = 0.0;
        double                   specialCameraX    = 0.0;
        bool                     resetCamera       = false;
        ESelectedRow             selectedRow       = ESelectedRow::NORMAL;
        WORKSPACEID              selectedNormalID  = 1;
        WORKSPACEID              selectedSpecialID = WORKSPACE_INVALID;
        WORKSPACEID              activeNormalID    = WORKSPACE_INVALID;
        WORKSPACEID              activeSpecialID   = WORKSPACE_INVALID;
        WORKSPACEID              lastWorkspace     = 0;
        bool                     showNewSpecial    = false;
        std::vector<WORKSPACEID> normalWorkspaceIDs;
        std::vector<std::string> normalWorkspaceKeys;
        std::vector<std::string> specialWorkspaceKeys;
        std::string              workspaceFilter;
    };

    struct SSessionState {
        bool                                       active              = false;
        bool                                       rendering           = false;
        bool                                       closing             = false;
        bool                                       zoomInitialized     = false;
        MONITORID                                  hostMonitorID       = MONITOR_INVALID;
        MONITORID                                  selectedMonitorID   = MONITOR_INVALID;
        double                                     zoom                = DEFAULT_ZOOM;
        int                                        previewRefreshFramesRemaining = 0;
        int                                        previewRefreshSettledFrames    = 0;
        std::vector<PHLWORKSPACEREF>               previewRefreshWorkspaces;
    };

    struct SWindowDropPlacement {
        enum class EMode : uint8_t {
            DEFAULT,
            TILE,
        };

        EMode        mode = EMode::DEFAULT;
        PHLWINDOWREF swapWindow;
    };

    struct SWindowDragState {
        bool                 active            = false;
        PHLWINDOWREF         window;
        WORKSPACEID          sourceCardID      = WORKSPACE_INVALID;
        bool                 sourceCardSpecial = false;
        CBox                 sourceCardBox{};
        CBox                 sourceUnitBox{};
        Vector2D             pointerStart{};
        Vector2D             pointerCurrent{};
        bool                 pinned            = false;
        bool                 floating          = false;
        WORKSPACEID          targetCardID      = WORKSPACE_INVALID;
        bool                 targetCardSpecial = false;
        bool                 targetValid       = false;
        bool                 targetSameCard    = false;
        CBox                 dropGhostBox{};
        SWindowDropPlacement placement;
    };

    struct SSpecialCardDragState {
        bool        active   = false;
        WORKSPACEID draggedID = WORKSPACE_INVALID;
        WORKSPACEID targetID  = WORKSPACE_INVALID;
    };

    struct SInteractionState {
        bool                dragging                = false;
        EDragMode           dragMode                = EDragMode::NONE;
        double              dragStartCameraX        = 0.0;
        double              dragStartSpecialCameraX = 0.0;
        Vector2D            dragStart               = {};
        EDragRow            dragRow                 = EDragRow::NONE;
        MONITORID           pressedMonitorID        = MONITOR_INVALID;
        SWindowDragState    windowDrag;
        SSpecialCardDragState specialDrag;
    };

    struct SLayoutState {
        bool                        dirty          = true;
        bool                        signatureValid = false;
        SLayoutSignature            signature;
        bool                        resetCamera    = false;
        double                      cameraX        = 0.0;
        double                      specialCameraX = 0.0;
        double                      stepX          = 1.0;
        double                      specialStepX   = 1.0;
        std::vector<SWorkspaceCard> cards;
        std::vector<SWorkspaceCard> specialCards;
        std::vector<double>         cardCenters;
        std::vector<double>         specialCardCenters;
    };

    struct SSelectionState {
        ESelectedRow          selectedRow         = ESelectedRow::NORMAL;
        WORKSPACEID           selectedNormalID    = 1;
        WORKSPACEID           selectedSpecialID   = WORKSPACE_INVALID;
        WORKSPACEID           lastActiveNormalID  = WORKSPACE_INVALID;
        WORKSPACEID           lastActiveSpecialID = WORKSPACE_INVALID;
        EWindowKeyboardMode   windowMode          = EWindowKeyboardMode::NONE;
        PHLWINDOWREF          selectedWindow;
        PHLWINDOWREF          carriedWindow;
        WORKSPACEID           windowSourceCardID    = WORKSPACE_INVALID;
        bool                  windowSourceSpecial   = false;
        SWindowDropPlacement  windowCarryPlacement;
        CBox                  windowCarryGhostBox;
        bool                  windowCarryValid      = false;
        bool                  newSpecialTarget      = false;
    };

    struct SNamingState {
        EPromptMode     promptMode              = EPromptMode::NONE;
        bool            promptCustomSelected    = false;
        size_t          namedSpecialPromptIndex = 0;
        STextInputState promptInput;
    };

    struct SWorkspaceFilterState {
        bool            promptOpen = false;
        std::string     text;
        std::string     previousText;
        STextInputState promptInput;
    };

    struct SConfirmationState {
        EConfirmationAction action            = EConfirmationAction::NONE;
        bool                open              = false;
        WORKSPACEID         normalWorkspaceID = WORKSPACE_INVALID;
        PHLWINDOWREF        window;
    };

    struct SShortcutMenuState {
        bool            open       = false;
        double          width      = 0.0;
        double          height     = 0.0;
        double          keyWidth   = 0.0;
        double          labelWidth = 0.0;
        double          descWidth  = 0.0;
        STextInputState searchInput;
    };

} // namespace hyprdeck
