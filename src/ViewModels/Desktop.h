#pragma once
#include "Compose/Compose.h"
#include "Platform/Dialogs.h"
#include "ViewModels/ViewState.h"
#include <sunfleck/property_model.hpp>
#include <future>
#include <map>
using App = sunfleck::App;
using PM = sunfleck::PropertyModel;
struct Table
{
    struct RowModel
    {
        Args cells;
        PM model;
        RowModel(App &, const Row &);
        void update(const Row &);
    };
    App &app;
    std::vector<std::unique_ptr<RowModel>> models, retired;
    PM source;
    Rows rows;
    std::set<S> picked;
    S focus;
    Table(App &a) : app(a), source(a)
    {
        source.enableTextCollection();
    }
    void update(Rows);
    void reconcile(const Rows &);
    void select(S key, bool add);
    Row *current();
};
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
    auto subscribePropertyChanged(sunfleck::PropertyChangedHandler handler)
    {
        return view.subscribe(std::move(handler));
    }
    HWND hwnd{};
    uint32_t hostDpi = 96;
    double pixelScale() const { return (hwnd ? GetDpiForWindow(hwnd) : hostDpi) / 96.; }
    bool test;
    ProcessRunner cli;
    uint64_t runtimeLogVersion = 0;
    bool logErrors = false;
    bool followApp = true, followContainer = true, followProject = true;
    void act_followApp()
    {
        invoke("followApp");
    }
    void act_followContainer()
    {
        invoke("followContainer");
    }
    void act_followProject()
    {
        invoke("followProject");
    }
    void followLogs();
    void renderStats();
    void act_copyStats()
    {
        invoke("copyStats");
    }
    S sampledAt;
    void renderLog();
    void act_logClear()
    {
        invoke("logClear");
    }
    void act_logErrors()
    {
        invoke("logErrors");
    }
    Table list, files, projectTable;
    ui_model *resourceItems() const { return list.source.nativeHandle(); }
    ui_model *fileItems() const { return files.source.nativeHandle(); }
    ui_model *projectItems() const { return projectTable.source.nativeHandle(); }
    void afterPoll()
    {
        for (auto *table : {&list, &files, &projectTable})
            table->retired.clear();
    }
    std::vector<compose::Project> projects;
    std::set<S> folded;
    S projectKey, projectOutput, projectJob;
    std::set<S> foldedContainers;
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
    void act_projects()
    {
        invoke("projects");
    }
    void act_cp_up()
    {
        invoke("cp_up");
    }
    void act_cp_start()
    {
        invoke("cp_start");
    }
    void act_cp_stop()
    {
        invoke("cp_stop");
    }
    void act_cp_restart()
    {
        invoke("cp_restart");
    }
    void act_cp_pull()
    {
        invoke("cp_pull");
    }
    void act_cp_build()
    {
        invoke("cp_build");
    }
    void act_cp_down()
    {
        invoke("cp_down");
    }
    void act_cp_logs()
    {
        invoke("cp_logs");
    }
    void act_cp_validate()
    {
        invoke("cp_validate");
    }
    void act_cp_override()
    {
        invoke("cp_override");
    }
    void act_cp_forget()
    {
        invoke("cp_forget");
    }
    void act_cp_copy()
    {
        invoke("cp_copy");
    }
    Json lang, config = Json::object();
    fs::path settings;
    int kind = 0;
    S previewKey, tab, form, output, previewText;
    bool maximized = false, previewOpen = false, panel = false, removeAfter = false, logging = false,
         timeLog = false, reading = false, statsPending = false, actions = false;
    int detailHeight = 320, resizeX = 0, clientHeight = 800, clientWidth = 1280;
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
    void fitHeight(int logicalHeight)
    {
        if (logicalHeight > 0 && logicalHeight != clientHeight)
        {
            clientHeight = logicalHeight;
            layout();
        }
    }
    double widthStart = 0;
    double portColumnWidth = 0;
    double desiredPortWidth() const;
    void updatePortWidth();
    S resizing;
    std::array<Rows, 4> cache;
    std::array<RefreshCoordinator, 4> coordinators;
    std::vector<Job> jobs;
    std::stop_source directoryRead, previewRead, detailRead, transferRead, eventRead, actionRead;
    uint64_t navigation = 0, details = 0, previewId = 0;
    Folder folder;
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
    uint64_t hoverRow = 0;
    bool licensesOpen = false;
    void appearance(bool dark);
    void glyphColor(const S &id, bool enabled);
    void decorateRows();
    const std::set<S> iconButtons = {
        "projects",    "containers", "images",  "volumes",   "networks", "appLogs", "settings",
        "overview",    "logs",       "files",   "stats",     "raw",      "start",   "stop",
        "restart",     "terminal",   "tag",     "inspect",   "kill",     "remove",  "max",
        "close",       "back",       "forward", "up",        "reload",   "crumb",   "expandPreview",
        "hidePreview", "open",       "upload",  "uploadDir", "download", "hidden",  "jobs",
        "cancel",      "collapse",   "primary", "refresh"};
    Desktop(App &, bool);
    ~Desktop();
    sunfleck::Node node(const S &id);
    static S iconCaption(S value)
    {
        return value.empty() ? value : "\u2003\u2003" + value;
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
    void act_modalAccept()
    {
        post([this] { answer(Choice::Replace); });
    }
    void act_modalSkip()
    {
        post([this] { answer(Choice::Skip); });
    }
    void act_modalRename()
    {
        post([this] { answer(Choice::Rename); });
    }
    void act_modalCancel()
    {
        post([this] { answer(Choice::Cancel); });
    }
    void init();
    void save();
    void layout();
    void translate();
    void columns();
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
                if (id != "collapse" && id != "primary" && id != "ok" && id != "refresh" && id != "upload" &&
                    id != "go" && id != "save" && id != "close" && id != "abort" && id != "licenses" &&
                    id != "cp_up")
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
    Args inputs();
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
    bool click(int x, int y, bool menu);
    void act_collapse()
    {
        invoke("collapse");
    }
    void act_containers()
    {
        invoke("containers");
    }
    void act_images()
    {
        invoke("images");
    }
    void act_volumes()
    {
        invoke("volumes");
    }
    void act_networks()
    {
        invoke("networks");
    }
    void act_appLogs()
    {
        invoke("appLogs");
    }
    void act_settings()
    {
        invoke("settings");
    }
    void act_primary()
    {
        invoke("primary");
    }
    void act_abort()
    {
        invoke("abort");
    }
    void act_refresh()
    {
        invoke("refresh");
    }
    void act_all()
    {
        invoke("all");
    }
    void act_prune()
    {
        invoke("prune");
    }
    void act_start()
    {
        invoke("start");
    }
    void act_stop()
    {
        invoke("stop");
    }
    void act_restart()
    {
        invoke("restart");
    }
    void act_terminal()
    {
        invoke("terminal");
    }
    void act_tag()
    {
        invoke("tag");
    }
    void act_inspect()
    {
        invoke("inspect");
    }
    void act_kill()
    {
        invoke("kill");
    }
    void act_remove()
    {
        invoke("remove");
    }
    void act_overview()
    {
        invoke("overview");
    }
    void act_logs()
    {
        invoke("logs");
    }
    void act_files()
    {
        invoke("files");
    }
    void act_stats()
    {
        invoke("stats");
    }
    void act_raw()
    {
        invoke("raw");
    }
    void act_max()
    {
        invoke("max");
    }
    void act_close()
    {
        invoke("close");
    }
    void act_pause()
    {
        invoke("pause");
    }
    void act_timestamps()
    {
        invoke("timestamps");
    }
    void act_copy()
    {
        invoke("copy");
    }
    void act_back()
    {
        invoke("back");
    }
    void act_forward()
    {
        invoke("forward");
    }
    void act_up()
    {
        invoke("up");
    }
    void act_reload()
    {
        invoke("reload");
    }
    void act_go()
    {
        invoke("go");
    }
    void act_crumb()
    {
        invoke("crumb");
    }
    void act_open()
    {
        invoke("open");
    }
    void act_upload()
    {
        invoke("upload");
    }
    void act_uploadDir()
    {
        invoke("uploadDir");
    }
    void act_download()
    {
        invoke("download");
    }
    void act_hidden()
    {
        invoke("hidden");
    }
    void act_jobs()
    {
        invoke("jobs");
    }
    void act_cancel()
    {
        invoke("cancel");
    }
    void act_copyPreview()
    {
        invoke("copyPreview");
    }
    void act_expandPreview()
    {
        invoke("expandPreview");
    }
    void act_hidePreview()
    {
        invoke("hidePreview");
    }
    void act_retry()
    {
        invoke("retry");
    }
    void act_cancelAll()
    {
        invoke("cancelAll");
    }
    void act_openDir()
    {
        invoke("openDir");
    }
    void act_clearTransfers()
    {
        invoke("clearTransfers");
    }
    void act_closeTransfers()
    {
        invoke("closeTransfers");
    }
    void act_language()
    {
        invoke("language");
    }
    void act_theme()
    {
        invoke("theme");
    }
    void act_auto()
    {
        invoke("auto");
    }
    void act_licenses()
    {
        invoke("licenses");
    }
    void act_save()
    {
        invoke("save");
    }
    void act_rm()
    {
        invoke("rm");
    }
    void act_dismiss()
    {
        invoke("dismiss");
    }
    void act_create()
    {
        invoke("create");
    }
    void act_ok()
    {
        invoke("ok");
    }
};
