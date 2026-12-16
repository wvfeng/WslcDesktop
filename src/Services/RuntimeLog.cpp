#include "Models/Core.h"

// Only log known WSLC operands. Never traverse the command following the image,
// even if it contains tokens that look like WSLC options.
S commandSummary(const Args &a)
{
    auto safe = [](const S &s) {
        return !s.empty() && s.size() <= 256 &&
                       s.find_first_not_of(
                           "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-/:") == S::npos
                   ? s
                   : S("***");
    };
    if (a.empty())
        return {};
    if (a.size() == 1)
        return safe(a[0]);
    if (a[0] == "exec")
        return a.size() > 6 && a[5].size() && a[6] == "find" ? "exec … " + safe(a[5]) + " find …" : "exec …";
    if (a[0] == "cp")
        return "cp …";
    if (a[0] == "export")
        return "export --output … " + safe(a.back());
    if (a[0] == "build" && a.size() >= 3 && a[1] == "--tag")
        return "build --tag " + safe(a.at(2)) + " …";
    if (a[0] == "logs" || a[0] == "stats")
    {
        S line = a[0];
        for (size_t i = 1; i < a.size(); ++i)
            line += " " + safe(a[i]);
        return line;
    }
    if (std::ranges::find(resources, a[0]) == std::end(resources))
        return safe(a[0]) + " …";
    S cmd = a[0] + " " + safe(a[1]);
    if (a[1] == "list" || a[1] == "logs")
    {
        for (size_t i = 2; i < a.size(); ++i)
            cmd += " " + safe(a[i]);
        return cmd;
    }
    if (a[1] == "tag" && a.size() == 4)
        return cmd + " " + safe(a[2]) + " " + safe(a[3]);
    if (a[1] == "connect")
        return cmd + " … " + safe(a.at(a.size() - 2)) + " " + safe(a.back());
    if (a[1] != "create" && a[1] != "run")
        return cmd + " " + safe(a.back());
    if (a[0] != "container")
        return cmd + " … " + safe(a.back());
    for (size_t i = 2; i < a.size(); ++i)
    {
        const S &flag = a[i];
        if (!flag.starts_with("--"))
            return cmd + " " + safe(flag) + (i + 1 < a.size() ? " ***" : "");
        if (flag == "--tty" || flag == "--interactive" || flag == "--no-healthcheck" || flag == "--detach" ||
            flag == "--rm")
        {
            cmd += " " + flag;
            continue;
        }
        if (++i == a.size())
            break;
        if (flag == "--name" || flag == "--publish" || flag == "--network")
            cmd += " " + flag + " " + safe(a[i]);
        else if (flag == "--env" || flag == "--health-cmd" || flag == "--entrypoint")
            cmd += " " + flag + " ***";
        if (cmd.size() > 600)
            return cmd + " …";
    }
    return cmd;
}
std::shared_ptr<S> RuntimeLog::append(S message)
{
    auto entry = std::make_shared<S>(stamp() + "   " + message);
    std::lock_guard lock(mutex);
    records.push_back(entry);
    if (records.size() > limit)
        records.pop_front();
    ++version;
    return entry;
}
void RuntimeLog::update(const std::shared_ptr<S> &entry, S result)
{
    std::lock_guard lock(mutex);
    // A cleared entry is never reinserted, even when its process finishes later.
    *entry += "   ·   " + result;
    ++version;
}
void RuntimeLog::clear()
{
    std::lock_guard lock(mutex);
    records.clear();
    ++version;
}
S RuntimeLog::snapshot()
{
    std::lock_guard lock(mutex);
    S s;
    for (auto &v : records)
        s += *v + "\n";
    return s;
}
