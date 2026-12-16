#include "Models/Core.h"
#include <windows.h>
#include <shellapi.h>
S pretty(S s)
{
    auto j = Json::parse(s, nullptr, false);
    return j.is_discarded() ? s : j.dump(2);
}
Rows parseRows(int kind, const S &data)
{
    Rows rows;
    for (auto &line : split(data))
    {
        Json j = Json::parse(line);
        auto f = [&](S k) { return field(j, k); };
        S id = f("ID"), name = f("Name"), repo = f("Repository"), tag = f("Tag");
        Row r{id, id, name, {}, j};
        if (kind == 0)
        {
            r.name = f("Names");
            r.running = f("State") == "running";
            r.cells = {r.name, f("Image"), f("Status"),    "—",
                       "—",    f("Ports"), f("CreatedAt"), id.substr(0, 12)};
        }
        if (kind == 1)
        {
            r.target = repo.empty() || repo == "<none>"
                           ? id
                           : repo + (tag.empty() || tag == "<none>" ? "" : ":" + tag);
            r.name = r.target;
            r.key = id + "|" + r.target;
            r.cells = {repo,
                       tag,
                       id.substr(id.starts_with("sha256:") ? 7 : 0, 12),
                       f("Size"),
                       f("Containers"),
                       f("CreatedAt")};
        }
        if (kind == 2)
        {
            r.key = r.target = name;
            r.cells = {name, f("Driver"), f("Scope"), f("Mountpoint"), f("UsedBy")};
        }
        if (kind == 3)
            r.target = name;
        if (kind == 3)
            r.cells = {name, f("Driver"), f("Scope"), id.substr(0, 12), f("IPv4"), f("IPv6"), f("CreatedAt")};
        if ((kind != 2 && id.empty()) || r.key.empty())
            throw std::runtime_error("@badList");
        rows.push_back(std::move(r));
    }
    return rows;
}
Rows query(IProcessRunner &cli, int kind, Stop stop)
{
    Args a{resources[kind], "list", "--format", "json"};
    if (kind != 2)
        a.push_back("--no-trunc");
    if (!kind)
        a.push_back("--all");
    auto rows = parseRows(kind, cli.run(a, stop).checked());
    if (kind == 2 && !rows.empty())
    {
        auto ctrs = query(cli, 0, stop);
        for (auto &row : rows)
            for (auto &ctr : ctrs)
                for (auto &mount : split(field(ctr.raw, "Mounts"), ','))
                    if (mount == row.name)
                        row.cells[4] += (row.cells[4].empty() ? "" : ", ") + ctr.name;
    }
    return rows;
}
static void checkArg(const S &s)
{
    if (s.empty() || s.front() == '-' || s.find_first_of("\r\n") != S::npos)
        throw std::invalid_argument("@invalid");
}
Args runArgs(const Args &v, bool create, bool redact)
{
    checkArg(v.at(0));
    Args a{"container", create ? "create" : "run"};
    if (!create)
        a.push_back("--detach");
    auto append = [&](S key, S val) {
        if (!val.empty())
        {
            a.push_back("--" + key);
            a.push_back(val);
        }
    };
    append("name", v.at(1));
    for (auto p : split(v.at(3), ';'))
    {
        auto k = p.find('/');
        if (k != S::npos && p.substr(k) != "/tcp" && p.substr(k) != "/udp")
            throw std::invalid_argument("@ports");
        auto parts = split(p.substr(0, k), ':');
        if (parts.empty() || p.find("::") != S::npos || k == 0 || parts.size() > 2 || p.front() == ':' ||
            p.substr(0, k).back() == ':')
            throw std::invalid_argument("@ports");
        for (auto &n : parts)
            if (n.size() > 5 || n.find_first_not_of("0123456789") != S::npos || std::stoi(n) < 1 ||
                std::stoi(n) > 65535)
                throw std::invalid_argument("@ports");
        append("publish", p);
    }
    for (auto &e : split(v.at(4), ';'))
    {
        auto pos = e.find('=');
        if (!pos || pos == S::npos)
            throw std::invalid_argument("@invalid");
        append("env", redact ? e.substr(0, pos + 1) + "***" : e);
    }
    for (auto &m : split(v.at(5), ';'))
    {
        if (m.find(":/", 1) == S::npos)
            throw std::invalid_argument("@invalid");
        append("volume", m);
    }
    append("network", v.at(6));
    append("workdir", v.at(7));
    append("user", v.at(8));
    append("restart", v.at(9));
    if (v.at(10) == "1")
    {
        if (!v[9].empty() && v[9] != "no")
            throw std::invalid_argument("@invalid");
        a.push_back("--rm");
    }
    a.push_back(v[0]);
    if (!v[2].empty())
    {
        int count = 0;
        auto argv = CommandLineToArgvW((L"cmd " + wide(v[2])).c_str(), &count);
        if (!argv)
            throw std::invalid_argument("@invalid");
        for (int i = 1; i < count; i++)
            a.push_back(redact ? "***" : utf8(argv[i]));
        LocalFree(argv);
    }
    return a;
}
