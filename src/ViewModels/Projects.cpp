#include "ViewModels/Desktop.h"
#include <shlwapi.h>
namespace
{
S joined(const Args &list)
{
    S s;
    for (auto &v : list)
        s += (s.empty() ? "" : ",") + v;
    return s;
}

bool projectCommandAvailable(const Desktop &desktop, const compose::Project *project, std::string_view op)
{
    if (op == "logs" && desktop.projectJob == "logs")
        return true;
    if (op == "copy")
        return project != nullptr;
    if (desktop.actions || desktop.readingProjects)
        return false;
    if (op == "import")
        return true;
    if (!project)
        return false;
    // Invalid configurations can still be corrected or removed from the local list.
    if (op == "validate" || op == "override" || op == "forget" || op == "more")
        return true;
    if (!project->error.empty())
        return false;
    return op != "build" ||
           std::ranges::any_of(project->services, [](const auto &service) { return !service.build.empty(); });
}
} // namespace
compose::Project *Desktop::currentProject()
{
    for (auto &p : projects)
        if (p.paths.front() == projectKey)
            return &p;
    return nullptr;
}
void Desktop::projectLayout()
{
    commands.refreshAvailability();
    auto current = currentProject();
    bool busy = actions || readingProjects;
    view.primaryCaption = iconCaption(t("importProject"));
    view.primaryGlyph = "\ue8e5";
    view.projectScope = current ? t("projectScope") + "  ·  " + current->name : "";
    enable("profileInput", !busy);
    const bool streaming = projectJob == "logs";
    view.followProjectVisibility = visibility(streaming);
    view.emptyProjectsVisibility = visibility(projectTable.rows.empty());
    enable("projectSearch", !busy);
    view.cp_logsCaption = t(streaming ? "pause" : "cp_logs");
    for (const S op : {"up", "start", "stop", "logs", "more", "validate", "copy"})
        enable("cp_" + op, projectCommandAvailable(*this, current, op));
    S content = projectOutput;
    if (content.empty())
    {
        if (!current)
            content = t("projectHelp");
        else if (current->error.empty() || current->error == "@profilesNeeded")
        {
            if (!current->error.empty())
                content = error(current->error) + "\n\n";
            content += current->summary(t("profileDisabled"));
        }
        else
            content = current->paths.front() + "\n" + error(current->error);
    }
    view.projectDetails = std::move(content);
}
void Desktop::projectRows()
{
    if (kind != 6)
        return;
    if (!currentProject() && !projects.empty())
    {
        projectKey = projects.front().paths.front();
        view.projectProfiles = joined(projects.front().profiles);
    }
    Rows rows;
    for (auto &p : projects)
    {
        if (!view.projectSearch.value().empty() &&
            !StrStrIW(wide(p.name + " " + p.summary()).c_str(), wide(view.projectSearch.value()).c_str()))
            continue;
        S key = p.paths.front();
        size_t start = rows.size();
        rows.push_back({key, key, p.name});
        int running = 0, created = 0;
        auto addService = [&](const compose::Service &s, bool active) {
            auto row = std::ranges::find_if(cache[0], [&](auto &c) {
                return compose::label(c, compose::ownerKey) == p.owner &&
                       compose::label(c, compose::serviceKey) == s.key;
            });
            bool present = row != cache[0].end();
            if (active)
            {
                created += present;
                running += present && row->running;
            }
            S state = present ? field(row->raw, "Status") : t("notCreated");
            if (!active)
                state = t("profileDisabled") + (present ? " · " + state : "");
            else if (present && compose::label(*row, compose::hashKey) != s.hash)
                state = t("cpChanged");
            rows.push_back({key + "\n" + s.key, key, s.key,
                            ProjectRow{s.key, state, present ? row->key.substr(0, 12) : "—", s.image, 1, !active}});
        };
        for (const auto &s : p.services)
            addService(s, true);
        for (const auto &s : p.inactiveServices)
            addService(s, false);
        S state = !p.error.empty()               ? t("error")
                  : !created                     ? t("notCreated")
                  : !running                     ? t("cpStopped")
                  : running == p.services.size() ? t("cpRunning")
                                                 : t("cpPartial");
        rows[start].data = ProjectRow{p.name, state,
                                      std::to_string(running) + " / " + std::to_string(p.services.size()), key};
    }
    if (!actions && !projectKey.empty() &&
        std::ranges::none_of(rows, [&](auto &row) { return row.key == projectKey; }))
    {
        projectKey = rows.empty() ? "" : rows.front().key;
        projectOutput.clear();
        view.projectProfiles = currentProject() ? joined(currentProject()->profiles) : "";
    }
    projectTable.update(std::move(rows));
    if (currentProject())
        projectTable.select(projectKey, false);
    projectLayout();
}
void Desktop::projectSelect(S key)
{
    if (actions || readingProjects)
        return;
    auto row = std::ranges::find(projectTable.rows, key, &Row::key);
    if (row == projectTable.rows.end())
        return;
    bool same = projectKey == row->target;
    projectKey = row->target;
    if (same && key == projectKey)
        projectTable.toggleBranch(node("projectGrid"), key);
    projectOutput.clear();
    if (!same)
        view.projectProfiles = joined(currentProject()->profiles);
    projectRows();
}
void Desktop::saveProjects()
{
    Json entries = Json::array();
    for (auto &p : projects)
        entries.push_back(p.metadata());
    config["compose"] = entries;
    save();
}
void Desktop::loadProjects(Json entries, S select, bool commit)
{
    if (readingProjects || test)
        return;
    readingProjects = true;
    projectLayout();
    background(
        [this, entries, select, commit](Stop stop) {
            std::vector<compose::Project> result;
            std::set<S> names;
            for (auto &entry : entries)
            {
                checkStop(stop);
                auto paths = entry.at("files").get<Args>();
                auto profiles = entry.value("profiles", Args{});
                if (paths.empty())
                    continue;
                compose::Project project;
                try
                {
                    project = compose::load(paths, profiles);
                    if (!field(entry, "name").empty() && field(entry, "name") != project.name)
                        throw std::runtime_error("@nameChange");
                    if (!names.insert(project.name).second)
                        throw std::runtime_error("@duplicateProject");
                }
                catch (const std::exception &e)
                {
                    if (commit && paths.front() == select)
                        throw;
                    project = {};
                    project.paths = paths;
                    project.name = field(entry, "name");
                    project.profiles = profiles;
                    project.error = e.what();
                }
                result.push_back(std::move(project));
            }
            post([this, result = std::move(result), select, commit]() mutable {
                readingProjects = false;
                projects = std::move(result);
                if (!select.empty())
                {
                    projectKey = select;
                    view.projectSearch = "";
                }
                projectOutput.clear();
                if (currentProject())
                    view.projectProfiles = joined(currentProject()->profiles);
                if (commit)
                {
                    saveProjects();
                    if (auto current = currentProject())
                        cli.log.append("[INFO]   Compose   ·   " + current->name + "   ·   " +
                                       t("cp_validate"));
                }
                projectRows();
                if (kind == 6)
                    notice(t("completed"));
            });
        },
        [this](S e) {
            readingProjects = false;
            projectRows();
            projectOutput = error(e);
            if (kind == 6)
                projectLayout();
            problem(e, t("projectConfigError"), "Compose   ·   " + t("cp_validate") + "   ·   ");
        });
}
void Desktop::projectAction(S op)
{
    auto p = currentProject();
    if (!projectCommandAvailable(*this, p, op))
        return;
    if (op == "more")
    {
        const Args options{"restart", "pull", "build", "", "override", "", "down", "forget"};
        Args labels;
        std::set<int> disabled;
        for (const auto &item : options)
        {
            if (!item.empty() && !projectCommandAvailable(*this, p, item))
                disabled.insert(static_cast<int>(labels.size()));
            labels.push_back(item.empty() ? "" : t("cp_" + item));
        }
        const auto target = projectKey;
        int index = popup(hwnd, labels, disabled);
        if (index >= 0 && !options[index].empty() && target == projectKey)
            projectAction(options[index]);
        return;
    }
    if (op == "logs" && projectJob == "logs")
    {
        actionRead.request_stop();
        return;
    }
    if (op == "copy")
    {
        clipboard(hwnd, view.projectDetails.value());
        return;
    }
    if (op == "import" || op == "override" || op == "validate")
    {
        Json entries = Json::array();
        S key = projectKey;
        for (auto &item : projects)
            entries.push_back(item.metadata());
        Args profiles = split(view.projectProfiles.value(), ',');
        if (op == "import")
        {
            auto chosen = pick(hwnd, false, false, config.value("projectDir", S{}));
            if (chosen.empty())
                return;
            key = str(chosen.front());
            config["projectDir"] = str(chosen.front().parent_path());
            for (auto &project : projects)
                if (project.paths.front() == key)
                {
                    projectKey = key;
                    projectRows();
                    view.projectProfiles = joined(project.profiles);
                    return;
                }
            entries.push_back(Json{{"files", Args{key}}, {"profiles", Args{}}});
        }
        else if (p)
        {
            auto paths = p->paths;
            if (op == "override")
            {
                if (paths.size() > 1)
                {
                    int index = popup(hwnd, {t("addOverride"), t("clearOverride")});
                    if (index < 0)
                        return;
                    if (index == 1)
                        paths.resize(1);
                }
                if (paths.size() == p->paths.size())
                {
                    auto chosen = pick(hwnd, false, false, str(fs::path(wide(key)).parent_path()));
                    if (chosen.empty())
                        return;
                    S path = str(chosen.front());
                    if (std::ranges::find(paths, path) != paths.end())
                        throw std::runtime_error("@duplicateProject");
                    paths.push_back(path);
                }
            }
            for (auto &entry : entries)
                if (entry["files"][0] == key)
                {
                    entry["files"] = paths;
                    entry["profiles"] = profiles;
                }
        }
        else
            return;
        loadProjects(entries, key, true);
        return;
    }
    if (op == "forget")
    {
        confirm(t("cp_forget") + "  ·  " + p->name, t("forgetProject"), t("cp_forget"),
                [this, key = projectKey, name = p->name] {
                    std::erase_if(projects, [&](auto &item) { return item.paths.front() == key; });
                    projectKey.clear();
                    projectOutput.clear();
                    view.projectProfiles = "";
                    saveProjects();
                    cli.log.append("[INFO]   Compose   ·   " + name + "   ·   " + t("cp_forget"));
                    projectRows();
                });
        return;
    }
    if (joined(split(view.projectProfiles.value(), ',')) != joined(p->profiles))
    {
        problem("@applyProfiles");
        return;
    }
    if (op == "up" || op == "build" || op == "down")
    {
        S title = t("cp_" + op) + "  ·  " + p->name;
        S message = t(op == "up" ? "deployConfirm" : op == "build" ? "buildConfirm" : "downConfirm");
        if (op == "up")
            message = t("activeServices") + "  " + std::to_string(p->services.size()) + "\n\n" + message;
        confirm(title, message, t(op == "down" ? "remove" : "cp_" + op),
                [this, op, project = *p] { runProject(op, project); });
        return;
    }
    runProject(op, *p);
}
void Desktop::appendProjectOutput(const S &message)
{
    projectOutput += message;
    if (projectOutput.size() > 32000)
    {
        auto i = projectOutput.find('\n', projectOutput.size() - 24000);
        projectOutput.erase(0, i + 1);
    }
    if (kind == 6)
    {
        view.projectDetails = projectOutput;
        if (projectJob == "logs")
            followLogs();
    }
}
void Desktop::runProject(S op, compose::Project project)
{
    actions = true;
    projectJob = op;
    node("projectScroll").scrollTo(0, 0);
    notice(t("busy"));
    projectOutput = t("cp_" + op) + "  ·  " + project.name + "\n";
    S context = "[Compose " + project.name + " / " + op + "]   ";
    cli.log.append("[INFO]   " + context + t("busy"));
    layout();
    auto finish = [this, context](S message) {
        actions = false;
        appendProjectOutput("\n" + (message.empty() ? t("completed") : error(message)));
        projectJob.clear();
        layout();
        refresh(true, 0);
        if (kind > 0 && kind < 4)
            refresh();
        if (message.empty() || message == "@cancelled")
        {
            notice(t(message.empty() ? "completed" : "cancel"));
            cli.log.append("[INFO]   " + context + t(message.empty() ? "completed" : "cancel"));
        }
        else
        {
            problem(message, t("projectFailed"), context);
        }
    };
    background(
        [this, op, project = std::move(project), finish](Stop stop) {
            auto now = compose::load(project.paths, project.profiles);
            if (now.owner != project.owner || now.summary() != project.summary() ||
                !std::ranges::equal(now.services, project.services, {}, &compose::Service::hash,
                                    &compose::Service::hash))
                throw std::runtime_error("@composeReload");
            compose::execute(cli, now, op, stop, [this](S msg) {
                post([this, msg = std::move(msg)] { appendProjectOutput(msg + "\n"); });
            });
            post([finish] { finish(""); });
        },
        finish, &actionRead);
}
