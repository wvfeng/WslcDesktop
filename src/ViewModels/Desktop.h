#pragma once
#include "Compose/Compose.h"
#include <sunfleck/commands.hpp>
#include <sunfleck/validation.hpp>
#include "Platform/Dialogs.h"
#include "ViewModels/ViewState.h"
#include "ViewModels/Table.h"
#include <array>
#include <future>
#include <map>
struct Job
{
    std::shared_ptr<std::atomic_bool> done;
    std::jthread worker;
};
struct Desktop
{
    App &app;
    ViewState view;
    // The application loads its static view tree once; repeated input/layout lookups can reuse these handles.
    std::map<S, sunfleck::Node, std::less<>> viewNodes;
    std::vector<sunfleck::PropertyChangedConnection> searchSubscriptions;
    HWND hwnd{};
    uint32_t hostDpi = 96;
    double pixelScale() const { return (hwnd ? GetDpiForWindow(hwnd) : hostDpi) / 96.; }
    bool test;
    bool chinese = true;
    void loadLanguage(bool zh);
    ProcessRunner cli;
    uint64_t runtimeLogVersion = 0;
    bool logErrors = false;
    bool followApp = true, followContainer = true, followProject = true;
    void followLogs();
    void renderStats();
    S sampledAt;
    void renderLog();
    Table containers, images, volumes, networks, files, projectTable;
    Table *const tables[6]{&containers, &images, &volumes, &networks, &files, &projectTable};
    static constexpr const char *gridIds[]{"containerGrid", "imageGrid", "volumeGrid", "networkGrid", "fileGrid", "projectGrid"};
    Table &resourceTable() { return *tables[kind < 4 ? kind : 0]; }
    std::vector<compose::Project> projects;
    S projectKey, projectOutput, projectJob;
    size_t resourceCount = 0;
    bool readingProjects = false;
    void projectLayout();
    void appendProjectOutput(const S &message);
    void projectRows();
    void projectSelect(S key);
    void projectAction(S op);
    void runProject(S op, compose::Project project);
    void loadProjects(Json entries, S select = {}, bool commit = false);
    void saveProjects();
    compose::Project *currentProject();
    Json lang, config = Json::object();
    fs::path settings;
    int kind = 0;
    S previewKey, tab, form, output, previewText;
    bool maximized = false, previewOpen = false, panel = false, logging = false,
         timeLog = false, reading = false, statsPending = false, actions = false;
    int detailHeight = 320, clientHeight = 800, clientWidth = 1280;
    struct DetailDrag
    {
        int startY, startHeight;
        UINT dpi;
    };
    std::optional<DetailDrag> dragging;
    std::optional<RECT> splitterBounds;
    int boundedHeight(int value) const;
    void arrangeWorkspace();
    bool onSplitter(POINT pt);
    void resizeDetail(int y);
    void endResize();
    void fitClient(int width, int height)
    {
        if (width > 0 && height > 0 && (width != clientWidth || height != clientHeight))
        {
            clientWidth = width;
            clientHeight = height;
            layout();
        }
        updateGridWidths();
    }
    double portColumnWidth = 0, imageTimeWidth = 0;
    void updateGridWidths();
    struct GridState
    {
        Desktop *owner;
        int page;
    };
    GridState gridStates[std::size(gridIds)]{};
    bool updatingWidth = false, imageWidthDirty = false;
    void syncColumnDividers();
    bool onColumnDivider(POINT point);
    std::array<Rows, 4> cache;
    std::array<RefreshCoordinator, 4> coordinators;
    std::vector<Job> jobs;
    std::stop_source directoryRead, previewRead, detailRead, transferRead, eventRead, actionRead;
    uint64_t navigation = 0, details = 0, previewId = 0;
    Folder folder;
    bool folderRunning = false;
    Clock::time_point folderLoaded{}, deferStatsUntil{};
    bool fileTargetReady() const;
    void resetFolder();
    bool needsFolderRefresh(Clock::time_point now) const;
    bool statsDue(Clock::time_point now) const;
    Args back, forward;
    std::deque<Transfer> pending, failed;
    bool sending = false;
    S tasks;
    fs::path transferDownloadDir;
    int success = 0, total = 0;
    std::optional<Choice> policy[2];
    std::map<S, Json> stats;
    std::map<S, std::deque<double>> history;
    Clock::time_point nextRefresh{}, nextStats{}, nextTick{}, nextEvents{};
    bool watching = false;
    std::shared_ptr<std::atomic_bool> eventsQueued = std::make_shared<std::atomic_bool>(false);
    struct LogBuffer
    {
        std::mutex mutex;
        S pending;
        void push(S line);
        bool drain(S &output);
    };
    std::shared_ptr<LogBuffer> logBuffer;

    bool darkUI = false;
    bool licensesOpen = false;
    void appearance(bool dark);
    void glyphColor(const S &id, bool enabled);
    const std::set<S> iconButtons = {
        "projects", "containers", "images", "volumes", "networks", "appLogs", "settings",
        "start", "stop", "restart", "terminal", "tag", "inspect", "more", "max", "close",
        "back", "forward", "up", "reload", "crumb", "expandPreview", "hidePreview",
        "open", "upload", "uploadDir", "download", "jobs", "cancel", "collapse", "primary", "refresh"};
    Desktop(App &, bool);
    ~Desktop();
    sunfleck::Node node(const S &id);
    static S iconCaption(S value)
    {
        return value.empty() ? value : "\u2003\u2002" + value;
    }
    void enable(S id, bool yes)
    {
        node(id).setEnabled(yes);
        if (iconButtons.contains(id))
            glyphColor(id, yes);
    }
    S t(S key) const
    {
        return lang.value(key, key);
    }
    S error(S e) const
    {
        return e.starts_with("@") ? t(e.substr(1)) : e;
    }
    bool noticeFailed = false;
    void notice(S v, bool failed = false);
    void statusColors();
    void updateStatusVersions()
    {
        view.statusVersionsVisibility = visibility(!noticeFailed && kind != 5 && clientWidth - navWidth() >= 940);
    }
    void problem(S v, S brief = {}, S context = {});
    struct Prompt
    {
        S title, message, accept;
        std::function<void(Choice, bool)> reply;
        bool conflict = false;
    };
    std::deque<Prompt> prompts;
    bool modal() const
    {
        return !prompts.empty();
    }
    void prompt(Prompt item);
    void presentPrompt();
    void confirm(S title, S message, S accept, std::function<void()> proceed);
    void answer(Choice choice);
    void init();
    void save();
    void layout();
    void layoutDetails();
    void resourceMenu(bool context);
    bool overviewJson = false;
    S overviewText(const Row &row) const;
    bool compactNav() const { return config.value("collapsed", clientWidth < 1100); }
    int navWidth() const { return compactNav() ? 56 : 164; }
    bool showColumn(uint32_t column) const;
    void toggleColumn(uint32_t column);
    void translate();
    void initGrids();
    void tick();
    void refresh(bool force = true, int page = -1);
    void display();
    void select(bool file, S key, bool ctrl, bool twice, bool menu);
    void action(S id);
    void invoke(S id)
    {
        if (modal())
            return;
        app.post([this, id] {
            if (modal())
                return;
            try
            {
                if (id != "primary" && id != "ok" && id != "upload" && id != "save" &&
                    id != "abort" && id != "licenses" && id != "cp_up" && id != "language" && id != "theme" &&
                    id != "auto")
                    node(id).setValue(0);
                action(id);
            }
            catch (std::exception &e)
            {
                problem(e.what());
            }
        });
    }
    void mutate(std::vector<Args>, int page);
    struct ActionDraft : ActionFields, sunfleck::ObservableValidator
    {
        S invalid;
        void setTarget(S value)
        {
            target = std::move(value);
            setError("target", validTarget() ? "" : invalid);
        }
    };
    sunfleck::ObservableProperty<std::shared_ptr<ActionDraft>> draft;
    sunfleck::ObservableCollection<FileEntry> fileSource;
    sunfleck::CollectionView<FileEntry> fileView{fileSource};
    void enterForm(S name);
    void detail(S name);
    void statsTick();
    void navigate(S path, bool reload = false, int step = 0);
    void fileRows();
    void openFile();
    void transfer(std::vector<fs::path> paths, bool upload);
    void pump();
    void taskText();
    void clearTransferRecords();
    static constexpr std::array resultIds = {"output", "preview", "tasks", "projectInfo", "runtimeLog", "cmd"};
    bool resultHasFocus();
    void tickView();
    void background(std::function<void(Stop)> work, Line fail = {}, std::stop_source *source = nullptr);
    void post(std::function<void()> cb)
    {
        app.post([this, cb = std::move(cb)] {
            try
            {
                cb();
            }
            catch (const std::exception &e)
            {
                problem(e.what());
            }
        });
    }
    S lastClickKey;
    int lastClickPage = -1;
    ULONGLONG lastClickTime = 0;
    bool click(int x, int y, bool menu);
    void activateRow(int page, const S &key, bool menu);

    // fleckc resolves commands.* against this object, separately from the view state.
    struct Commands
    {
        Desktop &owner;
        std::map<S, sunfleck::RelayCommand> actions;

        sunfleck::RelayCommand &bind(S id, std::function<bool()> available)
        {
            return actions.try_emplace(id, [this, id] { owner.invoke(id); }, std::move(available)).first->second;
        }

        bool hasResource() const { return owner.resourceTable().current() != nullptr; }
        bool canRun(bool starting) const
        {
            const auto &table = owner.resourceTable();
            const auto *row = owner.resourceTable().current();
            if (!row || owner.actions)
                return false;
            if (owner.kind == 1 || row->running != starting)
                return true;
            return table.selection.size() > 1 && std::ranges::any_of(table.rows, [&](const Row &r) {
                return r.running != starting && table.selection.containsKey(r.key);
            });
        }
        bool canRead() const { return owner.fileTargetReady() && !owner.files.selection.empty(); }
        bool canUpload() const { return owner.fileTargetReady() && owner.folderRunning && !owner.folder.snapshot; }

        void refreshAvailability()
        {
            for (auto &[id, command] : actions)
            {
                command.notifyCanExecuteChanged();
                owner.glyphColor(id, command.canExecute());
            }
        }

        // Navigation and window
        void collapse() { owner.invoke("collapse"); }
        void projects() { owner.invoke("projects"); }
        void containers() { owner.invoke("containers"); }
        void images() { owner.invoke("images"); }
        void volumes() { owner.invoke("volumes"); }
        void networks() { owner.invoke("networks"); }
        void appLogs() { owner.invoke("appLogs"); }
        void settings() { owner.invoke("settings"); }
        sunfleck::RelayCommand &primary = bind("primary", [this] {
            return owner.kind == 4 || (!owner.actions && (owner.kind != 6 || !owner.readingProjects));
        });
        void abort() { owner.invoke("abort"); }
        void refresh() { owner.invoke("refresh"); }

        // Resources and details
        void all() { owner.invoke("all"); }
        void more() { owner.invoke("more"); }
        void showJson() { owner.invoke("showJson"); }
        sunfleck::RelayCommand &start = bind("start", [this] { return canRun(true); });
        sunfleck::RelayCommand &stop = bind("stop", [this] { return canRun(false); });
        sunfleck::RelayCommand &restart = bind("restart", [this] { return canRun(false); });
        sunfleck::RelayCommand &terminal = bind("terminal", [this] {
            return owner.containers.selection.size() == 1 && canRun(false);
        });
        sunfleck::RelayCommand &tag = bind("tag", [this] { return hasResource(); });
        sunfleck::RelayCommand &inspect = bind("inspect", [this] { return hasResource(); });
        bool canRemove() const
        {
            return hasResource() && !owner.actions && (owner.kind != 0 || !canRun(false));
        }
        void overview() { owner.invoke("overview"); }
        void logs() { owner.invoke("logs"); }
        void files() { owner.invoke("files"); }
        void stats() { owner.invoke("stats"); }
        void raw() { owner.invoke("raw"); }
        void max() { owner.invoke("max"); }
        void close() { owner.invoke("close"); }
        void pause() { owner.invoke("pause"); }
        void timestamps() { owner.invoke("timestamps"); }
        void copy() { owner.invoke("copy"); }
        void followContainer() { owner.invoke("followContainer"); }
        void copyStats() { owner.invoke("copyStats"); }

        // Files and transfers
        sunfleck::RelayCommand &back = bind("back", [this] { return !owner.back.empty(); });
        sunfleck::RelayCommand &forward = bind("forward", [this] { return !owner.forward.empty(); });
        sunfleck::RelayCommand &up = bind("up", [this] { return !owner.folder.path.empty() && owner.folder.path != "/"; });
        void reload() { owner.invoke("reload"); }
        void go() { owner.invoke("go"); }
        void crumb() { owner.invoke("crumb"); }
        sunfleck::RelayCommand &open = bind("open", [this] { return canRead(); });
        sunfleck::RelayCommand &upload = bind("upload", [this] { return canUpload(); });
        sunfleck::RelayCommand &uploadDir = bind("uploadDir", [this] { return canUpload(); });
        sunfleck::RelayCommand &download = bind("download", [this] { return canRead(); });
        void hidden() { owner.invoke("hidden"); }
        void jobs() { owner.invoke("jobs"); }
        void cancel() { owner.invoke("cancel"); }
        void copyPreview() { owner.invoke("copyPreview"); }
        void expandPreview() { owner.invoke("expandPreview"); }
        void hidePreview() { owner.invoke("hidePreview"); }
        void retry() { owner.invoke("retry"); }
        void cancelAll() { owner.invoke("cancelAll"); }
        void openDir() { owner.invoke("openDir"); }
        void clearTransfers() { owner.invoke("clearTransfers"); }
        void closeTransfers() { owner.invoke("closeTransfers"); }

        // Compose projects
        void cp_up() { owner.invoke("cp_up"); }
        void cp_start() { owner.invoke("cp_start"); }
        void cp_stop() { owner.invoke("cp_stop"); }
        void cp_more() { owner.invoke("cp_more"); }
        void cp_logs() { owner.invoke("cp_logs"); }
        void cp_validate() { owner.invoke("cp_validate"); }
        void cp_copy() { owner.invoke("cp_copy"); }
        void followProject() { owner.invoke("followProject"); }

        // Preferences and logs
        void language() { owner.invoke("language"); }
        void theme() { owner.invoke("theme"); }
        void autoRefresh() { owner.invoke("auto"); }
        void licenses() { owner.invoke("licenses"); }
        void save() { owner.invoke("save"); }
        void followApp() { owner.invoke("followApp"); }
        void logClear() { owner.invoke("logClear"); }
        void logErrors() { owner.invoke("logErrors"); }

        // Action form
        void rm() { owner.invoke("rm"); }
        void dismiss() { owner.invoke("dismiss"); }
        void create() { owner.invoke("create"); }
        void ok() { owner.invoke("ok"); }

        void modalAccept() { reply(Choice::Replace); }
        void modalSkip() { reply(Choice::Skip); }
        void modalRename() { reply(Choice::Rename); }
        void modalCancel() { reply(Choice::Cancel); }

      private:
        void reply(Choice choice) { owner.post([this, choice] { owner.answer(choice); }); }
    } commands{*this};
};
