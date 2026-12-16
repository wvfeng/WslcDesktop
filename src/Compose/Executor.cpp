#include "Compose/Compose.h"
#include <future>
namespace compose
{
S label(const Row &row, const S &key)
{
    if (!row.raw.contains("Labels"))
        return {};
    auto &value = row.raw["Labels"];
    if (value.is_object())
        return field(value, key);
    for (auto &pair : split(field(row.raw, "Labels"), ','))
        if (pair.starts_with(key + "="))
            return pair.substr(key.size() + 1);
    return {};
}
namespace
{
struct ProjectRunner final : IProcessRunner
{
    ProcessRunner &runner;
    const S context;
    ProjectRunner(ProcessRunner &cli, const S &name, const S &op)
        : runner(cli), context("[Compose " + name + " / " + op + "]   ")
    {
    }
    Result run(const Args &args, Stop stop, int timeout, Line output) override
    {
        return runner.runLogged(args, stop, timeout, std::move(output), context);
    }
};
Json inspect(IProcessRunner &cli, const S &type, const S &id, Stop stop)
{
    auto value = Json::parse(cli.run({type, "inspect", id}, stop).checked());
    if (value.is_array())
        value = Json(value.at(0));
    if (!value.is_object())
        throw std::runtime_error("inspect · " + id);
    return value;
}
void owned(const Json &labels, const Project &p, const S &name)
{
    if (field(labels, ownerKey) != p.owner || field(labels, projectKey) != p.name)
        throw std::runtime_error("Compose · " + name + " · ownership conflict");
}
void waitFor(IProcessRunner &cli, const S &key, const S &id, const S &condition, Stop stop)
{
    if (condition == "service_started")
        return;
    auto until = Clock::now() + 120s;
    while (Clock::now() < until)
    {
        checkStop(stop);
        auto j = inspect(cli, "container", id, stop).at("State");
        S health = field(j["Health"], "Status");
        if (condition == "service_healthy" && health == "healthy")
            return;
        if (field(j, "Status") == "exited")
        {
            if (condition == "service_completed_successfully" && field(j, "ExitCode") == "0")
                return;
            break;
        }
        if (condition == "service_healthy" && health == "unhealthy")
            break;
        std::this_thread::sleep_for(500ms);
    }
    throw std::runtime_error(key + " · " + condition);
}
} // namespace
void execute(ProcessRunner &cli, const Project &p, const S &op, Stop stop, Line progress)
{
    ProjectRunner scoped(cli, p.name, op);
    execute(scoped, p, op, stop, std::move(progress));
}
void execute(IProcessRunner &cli, const Project &p, const S &op, Stop stop, Line progress)
{
    if (p.owner.empty() || p.name.empty() || !p.error.empty())
        throw std::runtime_error("@invalid");
    auto report = [&](S msg) {
        if (progress)
            progress(std::move(msg));
    };
    auto run = [&](Args args, S target, int timeout = 60) {
        checkStop(stop);
        report(args.front() + " " + (args.front() == "container" ? args[1] + " " : "") + target);
        auto result = cli.run(args, stop, timeout);
        if (result.code && (args[0] == "build" || (args[0] == "container" && args[1] == "create")))
        {
            S reason = trim(result.err);
            for (size_t i = 1; i < args.size(); ++i)
                if (args[i - 1] == "--env" || args[i - 1] == "--build-arg")
                {
                    auto val = args[i].substr(args[i].find('=') + 1);
                    if (!val.empty() && reason.find(val) != S::npos)
                        reason.clear();
                }
            throw std::runtime_error(target + " · WSLC " + std::to_string(result.code) + " " +
                                     reason.substr(0, 1024));
        }
        return trim(result.checked());
    };
    if (op == "pull" || op == "build")
    {
        std::set<S> seen;
        for (auto &s : p.services)
        {
            if (op == "pull" && s.build.empty() && seen.insert(s.image).second)
                run({"image", "pull", s.image}, s.image, 0);
            if (op == "build" && !s.build.empty())
                run(s.build, s.key, 0);
        }
        return;
    }
    auto containers = query(cli, 0, stop);
    std::map<S, Row> live;
    Dict hashes, ids, images;
    for (auto &row : containers)
    {
        if (label(row, ownerKey) != p.owner)
        {
            if (op == "up" && std::ranges::any_of(p.services, [&](auto &s) { return s.name == row.name; }))
                throw std::runtime_error("Compose · " + row.name + " · ownership conflict");
            continue;
        }
        auto data = inspect(cli, "container", row.key, stop);
        auto &labels = data["Config"]["Labels"];
        owned(labels, p, row.name);
        S key = field(labels, serviceKey);
        if (key.empty() || live.contains(key))
            throw std::runtime_error("Compose · " + row.name);
        live[key] = row;
        ids[key] = row.key;
        hashes[key] = field(labels, hashKey);
        images[key] = field(data, "Image");
    }
    if (op == "logs")
    {
        std::mutex out;
        std::vector<std::future<void>> jobs;
        for (auto &[key, item] : live)
        {
            jobs.push_back(std::async(std::launch::async, [&, key, id = item.key] {
                cli.run({"container", "logs", "--tail", "120", "--timestamps", "--follow", id}, stop, 0,
                        [&](S msg) {
                            std::lock_guard lock(out);
                            report("[" + key + "] " + msg);
                        })
                    .checked();
            }));
        }
        for (auto &job : jobs)
            job.get();
        return;
    }
    auto halt = [&](const S &key, bool remove) {
        if (!live.contains(key))
            return;
        auto &old = live.at(key);
        if (old.running)
        {
            run({"container", "stop", old.key}, key);
            old.running = false;
        }
        if (remove)
        {
            run({"container", "remove", old.key}, key);
            live.erase(key);
        }
    };
    if (op == "restart")
        for (const auto &s : p.services)
            if (!live.contains(s.key))
                throw std::runtime_error("Compose · " + s.key + " · up");
    if (op == "down" || op == "stop" || op == "restart")
    {
        for (auto &s : p.services | std::views::reverse)
            halt(s.key, op == "down");
        if (op == "down")
        {
            while (!live.empty())
                halt(live.begin()->first, true);
            for (auto &row : query(cli, 3, stop))
                if (label(row, ownerKey) == p.owner)
                {
                    auto network = inspect(cli, "network", row.key, stop);
                    owned(network["Labels"], p, row.name);
                    run({"network", "remove", row.key}, row.name);
                }
        }
        if (op != "restart")
            return;
    }
    if (op != "up" && op != "start" && op != "restart")
        throw std::runtime_error("@invalid");
    Args tags{"--label", S(projectKey) + "=" + p.name, "--label", S(ownerKey) + "=" + p.owner};
    std::set<S> recreate;
    if (op == "up")
    {
        std::vector<std::pair<Args, S>> prepare;
        for (bool network : {true, false})
        {
            auto &specs = network ? p.networks : p.volumes;
            if (specs.empty())
                continue;
            S type = network ? "network" : "volume";
            auto existing =
                network ? query(cli, 3, stop)
                        : parseRows(2, cli.run({"volume", "list", "--format", "json"}, stop).checked());
            for (auto &[key, r] : specs)
            {
                auto found = std::ranges::find(existing, r.name, &Row::name);
                if (found != existing.end())
                {
                    if (!r.external)
                        owned(inspect(cli, type, r.name, stop)["Labels"], p, r.name);
                }
                else
                {
                    if (r.external)
                        throw std::runtime_error("external · " + r.name);
                    Args a{type, "create"};
                    a.insert(a.end(), tags.begin(), tags.end());
                    a.insert(a.end(), r.options.begin(), r.options.end());
                    a.push_back(r.name);
                    prepare.emplace_back(a, r.name);
                }
            }
        }
        for (auto &s : p.services)
        {
            if (!s.build.empty())
                run(s.build, s.key, 0);
            if (live.contains(s.key))
            {
                if (s.pullPolicy == "always" && s.build.empty())
                    run({"image", "pull", s.image}, s.image, 0);
                auto local = cli.run({"image", "inspect", s.image}, stop);
                if (local.code && s.build.empty())
                {
                    if (s.pullPolicy == "never")
                        throw std::runtime_error("image · " + s.image);
                    run({"image", "pull", s.image}, s.image, 0);
                    local = cli.run({"image", "inspect", s.image}, stop);
                }
                auto image = Json::parse(local.checked());
                if (image.is_array())
                    image = Json(image.at(0));
                S id = field(image, "Id");
                if (id.empty())
                    id = field(image, "ID");
                if (hashes[s.key] != s.hash || (!images[s.key].empty() && !id.empty() && images[s.key] != id))
                    recreate.insert(s.key);
            }
        }
        for (auto &[args, key] : prepare)
            run(args, key);
        for (auto &s : p.services | std::views::reverse)
            if (recreate.contains(s.key))
                halt(s.key, true);
    }
    else
        for (auto &s : p.services)
            if (!live.contains(s.key))
                throw std::runtime_error("Compose · " + s.key + " · up");
    for (auto &s : p.services)
    {
        checkStop(stop);
        if (live.contains(s.key) && live.at(s.key).running)
            continue;
        for (auto &[key, cond] : s.dependencies)
            waitFor(cli, key, ids.at(key), cond, stop);
        if (!live.contains(s.key))
        {
            Args create = s.create;
            Args labels = tags;
            labels.insert(labels.end(),
                          {"--label", S(serviceKey) + "=" + s.key, "--label",
                           "com.docker.compose.container-number=1", "--label", S(hashKey) + "=" + s.hash});
            create.insert(create.begin() + 2, labels.begin(), labels.end());
            auto output = split(run(create, s.key, 0));
            S id = output.empty() ? "" : output.back();
            if (id.empty() || id.find_first_not_of("0123456789abcdef") != S::npos)
                throw std::runtime_error("WSLC ID · " + s.key);
            ids[s.key] = id;
            try
            {
                for (auto extra : s.connections)
                {
                    extra.insert(extra.begin(), {"network", "connect"});
                    extra.push_back(id);
                    run(extra, s.key);
                }
            }
            catch (...)
            {
                cli.run({"container", "remove", id});
                throw;
            }
        }
        run({"container", "start", ids.at(s.key)}, s.key);
    }
}
} // namespace compose
