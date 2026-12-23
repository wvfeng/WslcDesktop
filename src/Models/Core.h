#pragma once
#include "Models/GridRows.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <chrono>
#include <atomic>
#include <memory>
#include <thread>
#include <mutex>
#include <functional>
#include <fstream>
#include <set>
#include <deque>
#include <sstream>
#include <optional>
#include <ranges>
using namespace std::chrono_literals;
using S = std::string;
using Args = std::vector<S>;
using Json = nlohmann::json;
using Stop = std::stop_token;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Line = std::function<void(S)>;
std::wstring wide(const S &);
S utf8(std::wstring_view);
inline S str(const fs::path &p)
{
    return utf8(p.native());
}
inline S trim(S s)
{
    auto a = s.find_first_not_of(" \r\n\t");
    return a == S::npos ? "" : s.substr(a, s.find_last_not_of(" \r\n\t") - a + 1);
}
inline Args split(S s, char sep = '\n')
{
    Args r;
    std::istringstream in(s);
    while (std::getline(in, s, sep))
        if (!(s = trim(s)).empty())
            r.push_back(s);
    return r;
}
inline S field(const Json &j, const S &k)
{
    auto it = j.find(k);
    return it == j.end() || it->is_null() ? S{} : it->is_string() ? it->get<S>() : it->dump();
}
inline void checkStop(Stop token)
{
    if (token.stop_requested())
        throw std::runtime_error("@cancelled");
}
inline S stamp(time_t time = std::time(nullptr), const char *format = "%H:%M:%S")
{
    tm t{};
    if (localtime_s(&t, &time))
        return "-";
    char b[64]{};
    strftime(b, sizeof b, format, &t);
    return b;
}
struct Result
{
    int code{};
    S out, err;
    S checked() const
    {
        if (code)
            throw std::runtime_error(trim(err + out).empty() ? "WSLC " + std::to_string(code)
                                                             : trim(err + out).substr(0, 2048));
        return out;
    }
};
struct IProcessRunner
{
    virtual ~IProcessRunner() = default;
    virtual Result run(const Args &, Stop = {}, int timeout = 30, Line = {}) = 0;
};
std::wstring command(const Args &);
class RuntimeLog
{
    std::mutex mutex;
    std::deque<std::shared_ptr<S>> records;

  public:
    static constexpr size_t limit = 500;
    std::atomic_uint64_t version{};
    std::shared_ptr<S> append(S message);
    void update(const std::shared_ptr<S> &entry, S result);
    void clear();
    S snapshot();
};
S commandSummary(const Args &);
struct ProcessRunner final : IProcessRunner
{
    std::wstring exe;
    RuntimeLog log;
    ProcessRunner();
    Result run(const Args &, Stop = {}, int timeout = 30, Line = {}) override;
    Result runLogged(const Args &, Stop, int timeout, Line, S context);
    void terminal(S id);

  private:
    Result launch(const Args &, Stop, int timeout, Line);
};
struct Row
{
    S key, target, name;
    GridRow data;
    Json raw;
    bool running = false;
};
using Rows = std::vector<Row>;
inline constexpr const char *resources[] = {"container", "image", "volume", "network"};
Rows parseRows(int kind, const S &);
Rows query(IProcessRunner &, int kind, Stop);
struct ActionFields
{
    S target, name, command, ports, environment, volumes, network, workdir, user, restartPolicy;
    bool removeAfter = false;
    bool validTarget() const;
};
Args runArgs(const ActionFields &fields, bool create, bool redact = false);
S pretty(S);
// Only the UI thread advances the generation. Forced requests coalesce into a trailing read.
struct RefreshCoordinator
{
    uint64_t epoch = 0;
    bool active = false, pending = false;
    bool request(bool force)
    {
        if (active)
        {
            if (force)
            {
                ++epoch;
                pending = true;
            }
            return false;
        }
        active = true;
        ++epoch;
        return true;
    }
    bool complete(uint64_t token)
    {
        active = false;
        pending = false;
        return token == epoch;
    }
};
