#include "ViewModels/Desktop.h"
void Desktop::navigate(S path, bool reload, int step)
{
    auto row = list.current();
    if (!row || tab != "files")
        return;
    path = normal(path);
    auto serial = ++navigation;
    ++previewId;
    previewRead.request_stop();
    bool running = row->running;
    auto id = row->target;
    Snap snapshot = reload ? nullptr : folder.snapshot;
    reading = true;
    view.fileInfo.set(t("loading"));
    layout();
    background(
        [=, this](Stop stop) {
            auto result = browse(cli, id, path, running, snapshot, stop);
            post([this, step, serial, result = std::move(result)]() mutable {
                if (serial != navigation)
                    return;
                reading = false;
                if (result.path != folder.path)
                {
                    if (!folder.path.empty())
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
                    previewOpen = false;
                }
                folder = std::move(result);
                view.filePath.set(folder.path);
                fileRows();
            });
        },
        [this, serial](S e) {
            if (serial == navigation)
            {
                reading = false;
                view.fileInfo.set(error(e));
                layout();
            }
        },
        &directoryRead);
}
void Desktop::fileRows()
{
    Rows rows;
    for (auto &f : folder.files)
    {
        if (!config.value("hidden", true) && f.name().starts_with('.'))
            continue;
        rows.push_back({f.path,
                        f.path,
                        f.name(),
                        {f.name(), t(f.type), f.type == "file" ? std::to_string(f.size) : "", f.mode,
                         f.modified, f.link},
                        Json{{"dir", f.type == "dir"},
                             {"glyph", f.type == "dir"    ? "\ue8b7"
                                       : f.type == "link" ? "\ue71b"
                                       : f.type == "file" ? "\ue8a5"
                                                          : "\ue9ce"}}});
    }
    std::ranges::sort(rows, [](auto &a, auto &b) {
        return a.raw["dir"] == b.raw["dir"] ? a.name < b.name : a.raw["dir"] > b.raw["dir"];
    });
    files.update(std::move(rows));
    view.fileInfo.set((folder.snapshot ? t("snapshot") + " " + folder.snapshot->created : t("live")) +
                         "   ·   " + std::to_string(files.rows.size()) + " " + t("items") + "   " +
                         folder.warning);
    layout();
}
void Desktop::openFile()
{
    if (reading || files.focus.empty())
        return;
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
                view.fileInfo.set("→ " + file.link);
                return;
            }
            previewKey = file.path;
            auto token = ++previewId;
            previewOpen = true;
            previewText = t("loading");
            view.filePreviewSearch.set("");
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
    if (tab != "files" || reading || folder.id.empty() || paths.empty() || (upload && folder.snapshot))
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
            if (files.picked.contains(file.path))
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
    view.transferSummary.set(t("completed") + " " + std::to_string(success) + " / " + std::to_string(total) +
                           "     " + t("failed") + " " + std::to_string(failed.size()) + "\n" + tasks);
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
        if (pending.empty())
        {
            if (tab == "files" && folder.id == task.id && task.upload && folder.path == task.remote)
                navigate(folder.path, true);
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
