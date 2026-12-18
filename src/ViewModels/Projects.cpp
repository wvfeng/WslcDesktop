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
    auto current = currentProject();
    bool busy = actions || readingProjects;
    view.primaryCaption.set(iconCaption(t("importProject")));
    view.primaryGlyph.set("\ue8e5");
    enable("primary", !busy);
    enable("profileInput", !busy);
    view.followProjectVisibility.set(projectJob == "logs");
    view.profileLabel.set("Profiles");
    view.projectHint.set(t("projectTip"));
    view.projectEmpty.set(t("projectEmpty"));
    view.emptyProjectsVisibility.set(projectTable.rows.empty());
    enable("projectSearch", !busy);
    const std::pair<std::string_view, ViewState::Text *> buttons[] = {
        {"up", &view.cp_upCaption},
        {"start", &view.cp_startCaption},
        {"stop", &view.cp_stopCaption},
        {"restart", &view.cp_restartCaption},
        {"pull", &view.cp_pullCaption},
        {"build", &view.cp_buildCaption},
        {"down", &view.cp_downCaption},
        {"logs", &view.cp_logsCaption},
        {"validate", &view.cp_validateCaption},
        {"override", &view.cp_overrideCaption},
        {"forget", &view.cp_forgetCaption},
        {"copy", &view.cp_copyCaption},
    };
    for (auto [operation, caption] : buttons)
    {
        const S op(operation);
        caption->set(t("cp_" + op));
        bool available = !busy && current;
        if (op == "logs" && projectJob == "logs")
        {
            available = true;
            view.cp_logsCaption.set(t("pause"));
        }
        if (op == "build" && current)
            available =
                available && std::ranges::any_of(current->services, [](auto &s) { return !s.build.empty(); });
        if (op == "copy")
            available = current != nullptr;
        if (current && !current->error.empty() && op != "validate" && op != "forget" && op != "override" &&
            op != "copy")
            available = false;
        enable("cp_" + op, available);
    }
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
    view.projectDetails.set(std::move(content));
}
void Desktop::projectRows()
{
    if (kind != 6)
        return;
    if (!currentProject() && !projects.empty())
    {
        projectKey = projects.front().paths.front();
        view.projectProfiles.set(joined(projects.front().profiles));
    }
    Rows rows;
    for (auto &p : projects)
    {
        if (!view.projectSearch.get().empty() &&
            !StrStrIW(wide(p.name + " " + p.summary()).c_str(), wide(view.projectSearch.get()).c_str()))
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
            if (folded.contains(key))
                return;
            S state = present ? field(row->raw, "Status") : t("notCreated");
            if (!active)
                state = t("profileDisabled") + (present ? " · " + state : "");
            else if (present && compose::label(*row, compose::hashKey) != s.hash)
                state = t("cpChanged");
            rows.push_back({key + "\n" + s.key,
                            key,
                            s.key,
                            {"       " + s.key, state, present ? row->key.substr(0, 12) : "—", s.image},
                            {{"profileDisabled", !active}}});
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
        rows[start].cells = {(folded.contains(key) ? "▸   " : "▾   ") + p.name, state,
                             std::to_string(running) + " / " + std::to_string(p.services.size()), key};
    }
    if (!actions && !projectKey.empty() &&
        std::ranges::none_of(rows, [&](auto &row) { return row.key == projectKey; }))
    {
        projectKey = rows.empty() ? "" : rows.front().key;
        projectOutput.clear();
        view.projectProfiles.set(currentProject() ? joined(currentProject()->profiles) : "");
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
    if (same && key == projectKey && !folded.erase(key))
        folded.insert(key);
    projectOutput.clear();
    if (!same)
        view.projectProfiles.set(joined(currentProject()->profiles));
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
                    view.projectSearch.set("");
                }
                projectOutput.clear();
                if (currentProject())
                    view.projectProfiles.set(joined(currentProject()->profiles));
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
    if (op == "logs" && projectJob == "logs")
    {
        actionRead.request_stop();
        return;
    }
    if (op == "copy")
    {
        clipboard(hwnd, view.projectDetails.get());
        return;
    }
    if (readingProjects || actions)
        return;
    auto p = currentProject();
    if (op == "import" || op == "override" || op == "validate")
    {
        Json entries = Json::array();
        S key = projectKey;
        for (auto &item : projects)
            entries.push_back(item.metadata());
        Args profiles = split(view.projectProfiles.get(), ',');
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
                    view.projectProfiles.set(joined(project.profiles));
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
    if (!p)
        return;
    if (op == "forget")
    {
        confirm(t("cp_forget") + "  ·  " + p->name, t("forgetProject"), t("cp_forget"),
                [this, key = projectKey, name = p->name] {
                    std::erase_if(projects, [&](auto &item) { return item.paths.front() == key; });
                    folded.erase(key);
                    projectKey.clear();
                    projectOutput.clear();
                    view.projectProfiles.set("");
                    saveProjects();
                    cli.log.append("[INFO]   Compose   ·   " + name + "   ·   " + t("cp_forget"));
                    projectRows();
                });
        return;
    }
    if (!p->error.empty())
        return;
    if (joined(split(view.projectProfiles.get(), ',')) != joined(p->profiles))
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
        confirm(title, message, t("cp_" + op), [this, op, project = *p] { runProject(op, project); });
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
        view.projectDetails.set(projectOutput);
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
