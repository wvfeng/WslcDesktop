#pragma once
#include <sunfleck/notifications.hpp>

inline ui_visibility visibility(bool visible)
{
    return visible ? UI_VISIBLE : UI_COLLAPSED;
}

struct ViewState
{
    using Text = sunfleck::ObservableProperty<std::string>;
    using Visibility = sunfleck::ObservableProperty<ui_visibility>;

    // Window
    Visibility containersVisibility;
    Visibility imagesVisibility;
    Visibility volumeGridVisibility;
    Visibility networkGridVisibility;
    Visibility resourceWorkspaceVisibility;
    Visibility preferencesPageVisibility;
    Visibility projectsPageVisibility;
    Visibility actionFormVisibility;
    Visibility headerActionsVisibility;
    Text windowTitle;
    Text projectSearch;
    Text primaryCaption;
    Text primaryGlyph;

    // Navigation
    Visibility navTipVisibility;
    Text projectsCaption;
    Text containersCaption;
    Text imagesCaption;
    Text volumesCaption;
    Text networksCaption;
    Text appLogsCaption;
    Text settingsCaption;

    // Resources, details and file browser
    Visibility showStoppedVisibility;
    Visibility startVisibility;
    Visibility restartVisibility;
    Visibility terminalVisibility;
    Visibility inspectVisibility;
    Visibility tagVisibility;
    Visibility resourceDetailsVisibility;
    Visibility resourceListVisibility;
    Visibility detailsSplitterVisibility;
    Visibility detailViewerVisibility;
    Visibility statsPanelVisibility;
    Visibility fileBrowserVisibility;
    Visibility logControlsVisibility;
    Visibility transferListVisibility;
    Visibility filePreviewVisibility;
    Visibility statsContentVisibility;
    Visibility statsPlaceholderVisibility;
    Text resourceSearch;
    Text searchHint;
    Text startCaption;
    Text resourceCountText;
    Text maxGlyph;
    Text statsState;
    Text cpuValue;
    Text cpuPeak;
    Text memValue;
    Text memUsage;
    Text netValue;
    Text diskValue;
    Text pidValue;
    Text statsHint;
    Text detailSearch;
    Text pauseCaption;
    Text detailText;
    Text filePath;
    Text filePreviewSearch;
    Text filePreviewText;
    Text fileInfo;
    Text transferSummary;

    // Projects
    Visibility followProjectVisibility;
    Visibility emptyProjectsVisibility;
    Text cp_logsCaption;
    Text projectScope;
    Text projectProfiles;
    Text projectDetails;

    // Preferences
    Visibility preferencesVisibility;
    Visibility runtimeLogViewVisibility;
    Visibility licensesVisibility;
    Text refreshInterval;
    Text licenseChevron;
    Text applicationLogSearch;
    Text applicationLogText;
    Text licenseSummary;
    Text sunfleckLicense;
    Text jsonLicense;
    Text yamlLicense;
    Text archiveLicense;
    Text zlibLicense;

    // Action form
    Visibility runFieldsVisibility;
    Text hint;
    Text commandPreview;
    Text okCaption;
    Text targetLabel;

    // Status bar
    Visibility cancelOperationVisibility;
    Visibility statusVersionsVisibility;
    Text statusMessage;
    Text appVersion;
    Text engineVersion;

    // Prompt
    Visibility promptVisibility{UI_COLLAPSED};
    Text promptIcon;
    Text promptTitle;
    Text promptMessage;
    Text promptAcceptCaption;
};
