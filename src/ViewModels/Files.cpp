#include "ViewModels/Desktop.h"

// Only one container's current directory is retained, for the lifetime of its
// details pane. Never use rows from an old or failed request for a transfer.
bool Desktop::fileTargetReady() const
{
    return kind == 0 && tab == "files" && !reading && !folder.path.empty() &&
           folderLoaded != Clock::time_point{} && folder.id == containers.focus;
}

bool Desktop::needsFolderRefresh(Clock::time_point now) const
{
    return !reading && (folderLoaded == Clock::time_point{} ||
                        (!folder.snapshot && now - folderLoaded >= 2s));
}

void Desktop::resetFolder()
{
    ++navigation;
    directoryRead.request_stop();
    reading = false;
    folder = {};
    folderLoaded = {};
    folderRunning = false;
    back.clear();
    forward.clear();
    fileSource.clear();
    files.update({});
    std::erase_if(failed, [](auto &task) { return bool(task.snapshot); });
}

void Desktop::navigate(S path, bool reload, int step)
{
    auto row = resourceTable().current();
    if (kind != 0 || !row || tab != "files")
        return;
    path = normal(path);
    if (folder.id.empty())
    {
        folder.id = row->target;
        folderRunning = row->running;
    }
    else if (folder.id != row->target || folderRunning != row->running)
        return;
    auto serial = ++navigation;
    ++previewId;
    previewRead.request_stop();
    previewOpen = false;
    bool running = row->running;
    auto id = row->target;
    Snap snapshot = reload ? nullptr : folder.snapshot;
    reading = true;
    deferStatsUntil = Clock::now() + 2s;
    view.fileInfo = t("loading");
    layout();
    background(
        [=, this](Stop stop) {
            auto result = browse(cli, id, path, running, snapshot, stop);
            post([this, step, serial, result = std::move(result)]() mutable {
                if (serial != navigation)
                    return;
                reading = false;
                folderLoaded = Clock::now();
                deferStatsUntil = folderLoaded + 2s;
                if (result.path != folder.path && !folder.path.empty())
                {
                    if (step < 0)
                    {
                        forward.push_back(folder.path);
                        back.pop_back();
                    }
                    else
                    {
                        back.push_back(folder.path);
                        if (step > 0)
                            forward.pop_back();
                        else
                            forward.clear();
                    }
                }
                folder = std::move(result);
                view.filePath = folder.path;
                fileRows();
            });
        },
        [this, serial, path](S e) {
            if (serial == navigation)
            {
                reading = false;
                if (folder.path == path)
                    folderLoaded = {};
                view.filePath = folder.path.empty() ? "/" : folder.path;
                view.fileInfo = error(e);
                layout();
            }
        },
        &directoryRead);
}
void Desktop::fileRows()
{
    fileView.deferRefresh([&] {
        fileSource.reconcile(folder.files, &FileEntry::path);
        fileView.setFilter([hidden = config.value("hidden", true)](const FileEntry &entry) {
            return hidden || !entry.name().starts_with('.');
        });
    });
    Rows rows;
    rows.reserve(fileView.size());
    for (size_t i = 0; i < fileView.size(); ++i)
    {
        const auto &f = fileView[i];
        const auto name = f.name();
        rows.push_back({f.path, f.path, name, FileRow{name, f.type, t(f.type), f.mode, f.modified, f.link, f.size}});
    }
    files.update(std::move(rows));
    view.fileInfo = (folder.snapshot ? t("snapshot") + " " + folder.snapshot->created : t("live")) +
                    "   ·   " + std::to_string(files.rows.size()) + " " + t("items") + "   " + folder.warning;
    layout();
}
void Desktop::openFile()
{
    if (!fileTargetReady() || files.focus.empty())
        return;
    deferStatsUntil = Clock::now() + 2s;
    for (auto &file : folder.files)
        if (file.path == files.focus)
        {
            if (file.type == "dir")
            {
                navigate(file.path);
                return;
            }
            if (file.type == "link")
            {
                clipboard(hwnd, file.link);
                view.fileInfo = "→ " + file.link;
                return;
            }
            previewKey = file.path;
            node("previewScroll").scrollTo(0, 0);
            auto token = ++previewId;
            previewOpen = true;
            previewText = t("loading");
            view.filePreviewSearch = "";
            tickView();
            layout();
            Folder view{folder.id, folder.path, "", {}, folder.snapshot};
            auto finish = [this, token](S s) {
                if (token == previewId)
                {
                    previewText = std::move(s);
                    tickView();
                }
            };
            background(
                [this, view, file, finish](Stop s) {
                    S content = preview(cli, view, file, s);
                    post([finish, content] { finish(content); });
                },
                [this, finish](S s) { finish(error(s)); }, &previewRead);
            return;
        }
}
void Desktop::transfer(std::vector<fs::path> paths, bool upload)
{
    if (paths.empty() || !(upload ? commands.canUpload() : commands.canRead()))
        return;
    if (!sending)
    {
        clearTransferRecords();
    }
    if (upload)
    {
        config["uploadDir"] = str(paths.front().parent_path());
        for (auto &path : paths)
            pending.push_back({folder.id, folder.path, path, true});
    }
    else
    {
        config["downloadDir"] = str(paths.front());
        for (auto &file : folder.files)
            if (files.selection.containsKey(file.path))
                pending.push_back({folder.id, folder.path, paths.front(), false, folder.snapshot, file});
    }
    total = success + (int)(failed.size() + pending.size()) + sending;
    panel = true;
    layout();
    pump();
}
void Desktop::clearTransferRecords()
{
    success = total = 0;
    tasks.clear();
    failed.clear();
    transferDownloadDir.clear();
    for (auto &choice : policy)
        choice.reset();
}
void Desktop::taskText()
{
    view.transferSummary = t("completed") + " " + std::to_string(success) + " / " + std::to_string(total) +
                           "     " + t("failed") + " " + std::to_string(failed.size()) + "\n" + tasks;
    enable("retry", !sending && !failed.empty());
    enable("cancelAll", sending || !pending.empty());
    enable("openDir", !transferDownloadDir.empty());
    enable("clearTransfers", !sending && pending.empty() && !tasks.empty());
}
void Desktop::pump()
{
    if (sending || pending.empty())
        return;
    auto task = pending.front();
    pending.pop_front();
    sending = true;
    S label = (task.upload ? "↑  " : "↓  ") + str(task.local) + "   ↔   " + task.id.substr(0, 12) + ":" +
              (task.upload ? task.remote : task.entry.path);
    S previous = tasks.substr(0, tasks.find("\n", 3800));
    if (previous.size() > 8192)
        previous.clear();
    tasks = t("busy") + "  " + label + "\n" + previous;
    taskText();
    auto finish = [this, task, label, previous, begin = Clock::now()](S e) {
        sending = false;
        if (e.empty())
        {
            ++success;
            if (!task.upload)
                transferDownloadDir = task.local;
        }
        else
        {
            failed.push_back(task);
        }
        tasks = (e.empty() ? "✓" : error(e)) + "  " + label + "   " +
                std::to_string((Clock::now() - begin) / 1ms) + " ms\n" + previous;
        taskText();
        if (task.upload && folder.id == task.id && folder.path == task.remote)
        {
            folderLoaded = {};
            if (tab == "files" && !reading && std::ranges::none_of(pending, [&](const Transfer &next) {
                    return next.upload && next.id == task.id && next.remote == task.remote;
                }))
                navigate(folder.path, true);
        }
        if (pending.empty())
        {
            notice(t("completed") + " " + std::to_string(success) + " / " + std::to_string(total) + "   " +
                       error(e),
                   !failed.empty());
            cli.log.append((failed.empty() ? "[INFO]   " : "[ERROR]   ") + t("files") + "   ·   " +
                           t("completed") + " " + std::to_string(success) + " / " + std::to_string(total));
        }
        else
            pump();
    };
    background(
        [this, task, finish](Stop stop) {
            auto ask = [this, stop](S p, bool dir) {
                auto promise = std::make_shared<std::promise<Choice>>();
                auto future = promise->get_future();
                post([this, p, dir, promise, stop] {
                    if (stop.stop_requested())
                    {
                        promise->set_value(Choice::Cancel);
                        return;
                    }
                    if (policy[dir])
                    {
                        promise->set_value(*policy[dir]);
                        return;
                    }
                    prompt({t("conflict"), p, t(dir ? "merge" : "replace"),
                            [this, dir, promise](Choice choice, bool all) {
                                if (all && choice != Choice::Cancel)
                                    policy[dir] = choice;
                                if (choice == Choice::Cancel)
                                    pending.clear();
                                promise->set_value(choice);
                            },
                            true});
                });
                while (future.wait_for(50ms) != std::future_status::ready)
                    checkStop(stop);
                return future.get();
            };
            task.execute(cli, ask, stop);
            post([finish] { finish(""); });
        },
        finish, &transferRead);
}
