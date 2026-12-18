#pragma once
#include <array>
#include <sunfleck/property_model.hpp>

class ViewState
{
    sunfleck::PropertyChangedEvent changed;

  public:
    template<class T> class Property
    {
        ViewState &owner;
        const char *name;
        T value{};
        std::function<void()> edited;

      public:
        Property(ViewState &owner, const char *name, T initial = {})
            : owner(owner), name(name), value(std::move(initial)) {}

        // fleckc adapts callable properties to typed getters and setters.
        T operator()() const { return value; }
        void operator()(T next)
        {
            if (value != next)
            {
                value = std::move(next);
                if (edited)
                {
                    edited();
                }
            }
        }

        const T &get() const { return value; }

        void onEdit(std::function<void()> handler) { edited = std::move(handler); }

        void set(T next)
        {
            if (value != next)
            {
                value = std::move(next);
                owner.changed.notify(std::string("view.") + name);
            }
        }
    };

    using Text = Property<std::string>;

    class Visibility : public Property<ui_visibility>
    {
      public:
        using Property::Property;
        void set(bool visible) { Property::set(visible ? UI_VISIBLE : UI_COLLAPSED); }
    };

    ViewState() = default;
    ViewState(const ViewState &) = delete;
    ViewState &operator=(const ViewState &) = delete;

    auto subscribe(sunfleck::PropertyChangedHandler handler)
    {
        return changed.subscribe(std::move(handler));
    }

    // Window
    Visibility resourceWorkspaceVisibility{*this, "resourceWorkspaceVisibility"};
    Visibility preferencesPageVisibility{*this, "preferencesPageVisibility"};
    Visibility projectsPageVisibility{*this, "projectsPageVisibility"};
    Visibility actionFormVisibility{*this, "actionFormVisibility"};
    Visibility projectSearchBoxVisibility{*this, "projectSearchBoxVisibility"};
    Visibility primaryActionVisibility{*this, "primaryActionVisibility"};
    Visibility refreshActionVisibility{*this, "refreshActionVisibility"};
    Text refreshCaption{*this, "refreshCaption"};
    Text windowTitle{*this, "windowTitle"};
    Text projectSearchLabel{*this, "projectSearchLabel"};
    Text projectSearch{*this, "projectSearch"};
    Text primaryCaption{*this, "primaryCaption"};
    Text primaryGlyph{*this, "primaryGlyph"};

    // Navigation
    Text collapseCaption{*this, "collapseCaption"};
    Text projectsCaption{*this, "projectsCaption"};
    Text containersCaption{*this, "containersCaption"};
    Text imagesCaption{*this, "imagesCaption"};
    Text volumesCaption{*this, "volumesCaption"};
    Text networksCaption{*this, "networksCaption"};
    Text appLogsCaption{*this, "appLogsCaption"};
    Text settingsCaption{*this, "settingsCaption"};

    // Resources, details and file browser
    Visibility startActionVisibility{*this, "startActionVisibility"};
    Visibility containerActionsVisibility{*this, "containerActionsVisibility"};
    Visibility containerDetailTabsVisibility{*this, "containerDetailTabsVisibility"};
    Visibility tagActionVisibility{*this, "tagActionVisibility"};
    Visibility showAllActionVisibility{*this, "showAllActionVisibility"};
    Visibility pruneActionVisibility{*this, "pruneActionVisibility"};
    Visibility resourceDetailsVisibility{*this, "resourceDetailsVisibility"};
    Visibility resourceListVisibility{*this, "resourceListVisibility"};
    Visibility detailsSplitterVisibility{*this, "detailsSplitterVisibility"};
    Visibility detailViewerVisibility{*this, "detailViewerVisibility"};
    Visibility statsPanelVisibility{*this, "statsPanelVisibility"};
    Visibility fileBrowserVisibility{*this, "fileBrowserVisibility"};
    Visibility pauseLogsVisibility{*this, "pauseLogsVisibility"};
    Visibility followContainerVisibility{*this, "followContainerVisibility"};
    Visibility timestampsVisibility{*this, "timestampsVisibility"};
    Visibility transferListVisibility{*this, "transferListVisibility"};
    Visibility filePreviewVisibility{*this, "filePreviewVisibility"};
    Visibility statsContentVisibility{*this, "statsContentVisibility"};
    Visibility statsPlaceholderVisibility{*this, "statsPlaceholderVisibility"};
    Text searchLabel{*this, "searchLabel"};
    Text resourceSearch{*this, "resourceSearch"};
    Text allCaption{*this, "allCaption"};
    Text pruneCaption{*this, "pruneCaption"};
    Text startCaption{*this, "startCaption"};
    Text stopCaption{*this, "stopCaption"};
    Text restartCaption{*this, "restartCaption"};
    Text terminalCaption{*this, "terminalCaption"};
    Text tagCaption{*this, "tagCaption"};
    Text inspectCaption{*this, "inspectCaption"};
    Text killCaption{*this, "killCaption"};
    Text removeCaption{*this, "removeCaption"};
    Text resourceCountText{*this, "resourceCountText"};
    Text overviewCaption{*this, "overviewCaption"};
    Text logsCaption{*this, "logsCaption"};
    Text filesCaption{*this, "filesCaption"};
    Text statsCaption{*this, "statsCaption"};
    Text rawCaption{*this, "rawCaption"};
    Text maxGlyph{*this, "maxGlyph"};
    Text statsState{*this, "statsState"};
    Text cpuValue{*this, "cpuValue"};
    Text cpuPeak{*this, "cpuPeak"};
    Text memLabel{*this, "memLabel"};
    Text memValue{*this, "memValue"};
    Text memUsage{*this, "memUsage"};
    Text netLabel{*this, "netLabel"};
    Text netValue{*this, "netValue"};
    Text diskLabel{*this, "diskLabel"};
    Text diskValue{*this, "diskValue"};
    Text pidLabel{*this, "pidLabel"};
    Text pidValue{*this, "pidValue"};
    Text statsHint{*this, "statsHint"};
    Text copyStatsCaption{*this, "copyStatsCaption"};
    Text detailSearch{*this, "detailSearch"};
    Text pauseCaption{*this, "pauseCaption"};
    Text timestampsCaption{*this, "timestampsCaption"};
    Text followContainerCaption{*this, "followContainerCaption"};
    Text copyCaption{*this, "copyCaption"};
    Text detailText{*this, "detailText"};
    Text filePath{*this, "filePath"};
    Text goCaption{*this, "goCaption"};
    Text openCaption{*this, "openCaption"};
    Text uploadCaption{*this, "uploadCaption"};
    Text uploadDirCaption{*this, "uploadDirCaption"};
    Text downloadCaption{*this, "downloadCaption"};
    Text hiddenCaption{*this, "hiddenCaption"};
    Text jobsCaption{*this, "jobsCaption"};
    Text cancelCaption{*this, "cancelCaption"};
    Text filePreviewSearch{*this, "filePreviewSearch"};
    Text copyPreviewCaption{*this, "copyPreviewCaption"};
    Text filePreviewText{*this, "filePreviewText"};
    Text fileInfo{*this, "fileInfo"};
    Text transferSummary{*this, "transferSummary"};
    Text retryCaption{*this, "retryCaption"};
    Text cancelAllCaption{*this, "cancelAllCaption"};
    Text openDirCaption{*this, "openDirCaption"};
    Text clearTransfersCaption{*this, "clearTransfersCaption"};
    Text closeTransfersCaption{*this, "closeTransfersCaption"};

    // Projects
    Visibility followProjectVisibility{*this, "followProjectVisibility"};
    Visibility emptyProjectsVisibility{*this, "emptyProjectsVisibility"};
    Text cp_upCaption{*this, "cp_upCaption"};
    Text cp_startCaption{*this, "cp_startCaption"};
    Text cp_stopCaption{*this, "cp_stopCaption"};
    Text cp_restartCaption{*this, "cp_restartCaption"};
    Text cp_pullCaption{*this, "cp_pullCaption"};
    Text cp_buildCaption{*this, "cp_buildCaption"};
    Text cp_downCaption{*this, "cp_downCaption"};
    Text cp_logsCaption{*this, "cp_logsCaption"};
    Text projectEmpty{*this, "projectEmpty"};
    Text profileLabel{*this, "profileLabel"};
    Text projectProfiles{*this, "projectProfiles"};
    Text cp_validateCaption{*this, "cp_validateCaption"};
    Text cp_overrideCaption{*this, "cp_overrideCaption"};
    Text cp_forgetCaption{*this, "cp_forgetCaption"};
    Text followProjectCaption{*this, "followProjectCaption"};
    Text cp_copyCaption{*this, "cp_copyCaption"};
    Text projectDetails{*this, "projectDetails"};
    Text projectHint{*this, "projectHint"};

    // Preferences
    Visibility preferencesVisibility{*this, "preferencesVisibility"};
    Visibility runtimeLogViewVisibility{*this, "runtimeLogViewVisibility"};
    Visibility licensesVisibility{*this, "licensesVisibility"};
    Text languageLabel{*this, "languageLabel"};
    Text languageCaption{*this, "languageCaption"};
    Text themeLabel{*this, "themeLabel"};
    Text themeCaption{*this, "themeCaption"};
    Text autoLabel{*this, "autoLabel"};
    Text autoCaption{*this, "autoCaption"};
    Text intervalLabel{*this, "intervalLabel"};
    Text refreshInterval{*this, "refreshInterval"};
    Text saveCaption{*this, "saveCaption"};
    Text licensesCaption{*this, "licensesCaption"};
    Text licenseChevron{*this, "licenseChevron"};
    Text logSearchLabel{*this, "logSearchLabel"};
    Text applicationLogSearch{*this, "applicationLogSearch"};
    Text logErrorsCaption{*this, "logErrorsCaption"};
    Text followAppCaption{*this, "followAppCaption"};
    Text logClearCaption{*this, "logClearCaption"};
    Text applicationLogText{*this, "applicationLogText"};
    Text applicationLogHint{*this, "applicationLogHint"};
    Text licenseSummary{*this, "licenseSummary"};
    Text sunfleckLicense{*this, "sunfleckLicense"};
    Text jsonLicense{*this, "jsonLicense"};
    Text yamlLicense{*this, "yamlLicense"};
    Text archiveLicense{*this, "archiveLicense"};
    Text zlibLicense{*this, "zlibLicense"};

    // Action form
    Visibility runFieldsVisibility{*this, "runFieldsVisibility"};
    Text rmCaption{*this, "rmCaption"};
    Text hint{*this, "hint"};
    Text commandPreview{*this, "commandPreview"};
    Text dismissCaption{*this, "dismissCaption"};
    Text createCaption{*this, "createCaption"};
    Text okCaption{*this, "okCaption"};
    Text label0{*this, "label0"};
    Text label1{*this, "label1"};
    Text label2{*this, "label2"};
    Text label3{*this, "label3"};
    Text label4{*this, "label4"};
    Text label5{*this, "label5"};
    Text label6{*this, "label6"};
    Text label7{*this, "label7"};
    Text label8{*this, "label8"};
    Text label9{*this, "label9"};
    Text input0{*this, "input0"};
    Text input1{*this, "input1"};
    Text input2{*this, "input2"};
    Text input3{*this, "input3"};
    Text input4{*this, "input4"};
    Text input5{*this, "input5"};
    Text input6{*this, "input6"};
    Text input7{*this, "input7"};
    Text input8{*this, "input8"};
    Text input9{*this, "input9"};
    std::array<Text *, 10> formLabels{&label0, &label1, &label2, &label3, &label4, &label5, &label6, &label7, &label8, &label9};
    std::array<Text *, 10> formInputs{&input0, &input1, &input2, &input3, &input4, &input5, &input6, &input7, &input8, &input9};

    // Status bar
    Visibility cancelOperationVisibility{*this, "cancelOperationVisibility"};
    Text statusMessage{*this, "statusMessage"};
    Text abortCaption{*this, "abortCaption"};
    Text appVersion{*this, "appVersion"};
    Text engineVersion{*this, "engineVersion"};

    // Prompt
    Visibility promptVisibility{*this, "promptVisibility", UI_COLLAPSED};
    Text promptIcon{*this, "promptIcon"};
    Text promptTitle{*this, "promptTitle"};
    Text promptMessage{*this, "promptMessage"};
    Text promptApplyAllCaption{*this, "promptApplyAllCaption"};
    Text promptAcceptCaption{*this, "promptAcceptCaption"};
    Text promptSkipCaption{*this, "promptSkipCaption"};
    Text promptRenameCaption{*this, "promptRenameCaption"};
    Text promptCancelCaption{*this, "promptCancelCaption"};
};
