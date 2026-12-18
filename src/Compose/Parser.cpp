#include "Compose/Compose.h"
#include <windows.h>
#include <wincrypt.h>
#include <yaml-cpp/yaml.h>
#include <regex>
namespace compose
{
S digest(const S &text)
{
    HCRYPTPROV provider{};
    HCRYPTHASH hash{};
    BYTE bytes[32]{};
    DWORD len = 32;
    bool ok = CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) &&
              CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) &&
              CryptHashData(hash, reinterpret_cast<const BYTE *>(text.data()),
                            static_cast<DWORD>(text.size()), 0) &&
              CryptGetHashParam(hash, HP_HASHVAL, bytes, &len, 0);
    if (hash)
        CryptDestroyHash(hash);
    if (provider)
        CryptReleaseContext(provider, 0);
    if (!ok)
        throw std::runtime_error("SHA-256");
    S result;
    for (auto b : bytes)
    {
        result += "0123456789abcdef"[b >> 4];
        result += "0123456789abcdef"[b & 15];
    }
    return result;
}
namespace
{
[[noreturn]] void bad(const S &key)
{
    throw std::runtime_error("Compose · " + key);
}
S read(const fs::path &f)
{
    if (!fs::is_regular_file(f) || fs::file_size(f) > 4194304)
        bad(str(f));
    std::ifstream in(f, std::ios::binary);
    if (!in)
        bad(str(f));
    S data((std::istreambuf_iterator<char>(in)), {});
    if (data.starts_with("\xef\xbb\xbf"))
        data.erase(0, 3);
    if (data.find('\0') != S::npos)
        bad(str(f));
    return data;
}
bool valid(const S &name)
{
    static const std::regex pattern("[a-zA-Z0-9][a-zA-Z0-9_.-]*");
    return std::regex_match(name, pattern);
}
void check(const Json &obj, const S &allowed, const S &at)
{
    if (obj.is_null())
        return;
    if (!obj.is_object())
        bad(at);
    for (auto &[k, v] : obj.items())
        if (!k.starts_with("x-") && (" " + allowed + " ").find(" " + k + " ") == S::npos)
            bad(at + "." + k);
}
S scalar(const Json &v)
{
    if (!v.is_string())
        bad("@scalar");
    return v.get<S>();
}
Args strings(const Json &a)
{
    if (a.is_null())
        return {};
    if (a.is_string())
        return {scalar(a)};
    if (!a.is_array())
        bad("@list");
    return a.get<Args>();
}
void arg(Args &a, const S &k, const S &v)
{
    a.insert(a.end(), {"--" + k, v});
}
bool yes(const S &v)
{
    if (v == "true" || v == "yes" || v == "1")
        return true;
    if (v == "false" || v == "no" || v == "0" || v.empty())
        return false;
    bad("boolean");
}
S expand(const S &value, const Dict &env)
{
    static const std::regex var(
        R"(\$\$|\$([a-zA-Z_][a-zA-Z_0-9]*)|\$\{([a-zA-Z_][a-zA-Z_0-9]*)(:?[-+?])?([^{}]*)\})");
    S out;
    size_t pos = 0;
    for (std::sregex_iterator it(value.begin(), value.end(), var), end; it != end; ++it)
    {
        auto &m = *it;
        out += value.substr(pos, m.position() - pos);
        pos = m.position() + m.length();
        if (m.str() == "$$")
        {
            out += "$";
            continue;
        }
        S k = m[1].matched ? m[1].str() : m[2].str(), op = m[3], fallback = m[4];
        if (op.empty() && !fallback.empty())
            bad(k);
        auto p = _wgetenv(wide(k).c_str());
        const bool exists = p || env.contains(k);
        S v = p ? utf8(p) : exists ? env.at(k) : "";
        bool missing = !exists || (op.starts_with(':') && v.empty());
        if (op.ends_with('?') && missing)
            bad("$" + k);
        if (op.ends_with('+'))
            v = missing ? "" : fallback;
        if (op.ends_with('-') && missing)
            v = fallback;
        out += v;
        if (out.size() > 4194304)
            bad(k);
    }
    return out + value.substr(pos);
}
Dict dotenv(const fs::path &f, const Dict &base)
{
    Dict values, env = base;
    for (auto line : split(read(f)))
    {
        if (line.starts_with('#'))
            continue;
        if (line.starts_with("export "))
            line = trim(line.substr(7));
        auto i = line.find('=');
        if (i == S::npos || !i)
            bad(str(f));
        S k = trim(line.substr(0, i)), v = trim(line.substr(i + 1));
        bool literal = v.starts_with('\'');
        if (literal || v.starts_with('"'))
        {
            if (v.size() < 2 || v.back() != v.front())
                bad(k);
            v = v.substr(1, v.size() - 2);
        }
        else if (auto pos = v.find(" #"); pos != S::npos)
            v = trim(v.substr(0, pos));
        values[k] = env[k] = literal ? v : expand(v, env);
    }
    return values;
}
Json decode(const YAML::Node &n, const Dict &env, int depth, size_t &budget)
{
    if (depth > 48 || budget == 0)
        bad("YAML");
    --budget;
    if (n.IsNull())
        return nullptr;
    if (n.IsScalar())
    {
        S s = expand(n.Scalar(), env);
        if (s.size() > budget || s.find('\0') != S::npos)
            bad("YAML");
        budget -= s.size();
        return s;
    }
    if (n.IsSequence())
    {
        Json a = Json::array();
        for (auto v : n)
            a.push_back(decode(v, env, depth + 1, budget));
        return a;
    }
    Json o = Json::object();
    std::set<S> seen;
    for (auto kv : n)
    {
        S k = kv.first.as<S>();
        if (!seen.insert(k).second)
            bad(k);
        auto v = decode(kv.second, env, depth + 1, budget);
        if (k == "<<")
        {
            if (!v.is_array())
                v = Json::array({v});
            for (auto &obj : v)
            {
                if (!obj.is_object())
                    bad(k);
                for (auto &[name, val] : obj.items())
                    if (!o.contains(name))
                        o[name] = val;
            }
        }
        else
            o[k] = v;
    }
    return o;
}
void merge(Json &into, const Json &next, const S &key = "")
{
    if (into.is_object() && next.is_object())
    {
        for (auto &[k, v] : next.items())
            merge(into[k], v, k);
    }
    else if (into.is_array() && next.is_array() && key != "command" && key != "entrypoint" && key != "test")
    {
        for (auto &v : next)
        {
            if (key == "volumes" && v.is_string())
            {
                auto target = [](S m) {
                    auto pos = m.rfind(":/");
                    if (pos != S::npos)
                        m = m.substr(pos + 1);
                    return m.substr(0, m.find(':'));
                };
                std::erase_if(into.get_ref<Json::array_t &>(), [&](auto &old) {
                    return old.is_string() && target(scalar(old)) == target(scalar(v));
                });
            }
            if (std::find(into.begin(), into.end(), v) == into.end())
                into.push_back(v);
        }
    }
    else
        into = next;
}
Json mapping(const Json &v, char sep = '=')
{
    if (v.is_object())
        return v;
    Json out = Json::object();
    for (auto &entry : strings(v))
    {
        auto pos = entry.find(sep);
        S key = entry.substr(0, pos);
        if (key.empty())
            bad("key");
        out[key] = pos == S::npos ? Json(nullptr) : Json(entry.substr(pos + 1));
    }
    return out;
}
Args words(const Json &cmd)
{
    if (!cmd.is_string())
        return strings(cmd);
    Args result;
    S token;
    char quote = 0;
    bool escape = false, started = false;
    for (char c : scalar(cmd))
    {
        if (escape)
        {
            token += c;
            escape = false;
        }
        else if (c == '\\' && quote != '\'')
            escape = true;
        else if (quote)
        {
            if (c == quote)
                quote = 0;
            else
                token += c;
        }
        else if (c == '\'' || c == '"')
            quote = c;
        else if (isspace((unsigned char)c))
        {
            if (started)
                result.push_back(token);
            token.clear();
            started = false;
            continue;
        }
        else
            token += c;
        started = true;
    }
    if (escape || quote)
        bad("command");
    if (started)
        result.push_back(token);
    return result;
}
S pathAt(const fs::path &dir, const S &path)
{
    if (path.empty() || path.starts_with("\\\\") || path.starts_with("//") || path.find("://") != S::npos)
        bad("path");
    return str((dir / wide(path)).lexically_normal());
}
S mountTarget(Project &p, const fs::path &dir, const Json &m)
{
    S src, dest, mode, type;
    if (m.is_object())
    {
        check(m, "type source target read_only", "volumes");
        src = field(m, "source");
        dest = field(m, "target");
        type = field(m, "type");
        if (type != "bind" && type != "volume")
            bad("volumes.type");
        if (yes(field(m, "read_only")))
            mode = ":ro";
    }
    else
    {
        S v = scalar(m);
        auto pos = v.rfind(":/");
        if (pos == S::npos)
            bad("volumes.source");
        src = v.substr(0, pos);
        dest = v.substr(pos + 1);
        if (auto colon = dest.find(':'); colon != S::npos)
        {
            mode = dest.substr(colon);
            dest.resize(colon);
        }
    }
    if (!dest.starts_with("/") || (!mode.empty() && mode != ":ro" && mode != ":rw"))
        bad("volumes.target");
    if (type == "bind" ||
        (type.empty() && (src.starts_with('.') || src.starts_with('/') || fs::path(wide(src)).is_absolute())))
    {
        if (!src.starts_with('/'))
            src = pathAt(dir, src);
    }
    else
    {
        if (!p.volumes.contains(src))
            bad("volumes." + src);
        src = p.volumes.at(src).name;
    }
    return src + ":" + dest + mode;
}
void health(Args &a, Json h)
{
    if (h.is_null())
        return;
    check(h, "disable test retries interval start_period timeout", "healthcheck");
    auto test = strings(h["test"]);
    if (yes(field(h, "disable")) || test == Args{"NONE"})
    {
        a.push_back("--no-healthcheck");
        return;
    }
    if (!test.empty())
    {
        S cmd;
        if (h["test"].is_string())
            cmd = test.front();
        else if (test.front() == "CMD-SHELL" && test.size() == 2)
            cmd = test[1];
        else if (test.front() == "CMD" && test.size() > 1)
        {
            for (size_t i = 1; i < test.size(); ++i)
            {
                cmd += " '";
                for (char c : test[i])
                {
                    if (c == '\'')
                        cmd += "'\\''";
                    else
                        cmd += c;
                }
                cmd += "'";
            }
        }
        else
            bad("healthcheck.test");
        arg(a, "health-cmd", cmd);
    }
    for (S k : {"interval", "timeout", "retries", "start_period"})
        if (h.contains(k))
            arg(a, "health-" + (k == "start_period" ? "start-period" : k), scalar(h[k]));
}

Service service(Project &p, const S &k, Json v, const fs::path &dir, const Dict &env)
{
    check(v,
          "image build container_name ports expose environment env_file volumes networks restart healthcheck "
          "command entrypoint depends_on profiles working_dir user hostname labels tty stdin_open cpus "
          "mem_limit pull_policy",
          k);
    Service s;
    s.key = k;
    s.name = v.value("container_name", p.name + "-" + k + "-1");
    s.image = field(v, "image");
    s.pullPolicy = field(v, "pull_policy");
    if (!s.pullPolicy.empty() && s.pullPolicy != "always" && s.pullPolicy != "missing" &&
        s.pullPolicy != "never")
        bad(k + ".pull_policy");
    for (S key : {"volumes", "ports", "expose"})
        if (v.contains(key) && !v[key].is_array())
            bad(k + "." + key);
    if (!valid(k) || !valid(s.name))
        bad(k);
    if (v.contains("build"))
    {
        auto b = v["build"];
        if (b.is_string())
            b = Json{{"context", b}};
        check(b, "context dockerfile args target", "build");
        if (s.image.empty())
            s.image = p.name + "-" + k;
        auto context = pathAt(dir, b.value("context", "."));
        s.build = {"build", "--tag", s.image};
        if (b.contains("dockerfile"))
            arg(s.build, "file", pathAt(wide(context), scalar(b["dockerfile"])));
        if (b.contains("target"))
            arg(s.build, "target", scalar(b["target"]));
        auto vars = mapping(b["args"]);
        for (auto &[key, val] : vars.items())
            arg(s.build, "build-arg", key + "=" + scalar(val));
        s.build.push_back(context);
    }
    if (s.image.empty() || s.image.starts_with('-') || s.image.find_first_of(" \r\n\t") != S::npos)
        bad(k + ".image");
    auto &a = s.create;
    a = {"container", "create", "--name", s.name};
    for (auto key : {"restart", "hostname", "user", "working_dir", "cpus", "mem_limit", "pull_policy"})
        if (v.contains(key))
        {
            S opt = key;
            if (opt == "working_dir")
                opt = "workdir";
            if (opt == "mem_limit")
                opt = "memory";
            if (opt == "pull_policy")
                opt = "pull";
            arg(a, opt, scalar(v[key]));
        }
    for (auto key : {"stdin_open", "tty"})
        if (yes(field(v, key)))
            a.push_back(S(key) == "tty" ? "--tty" : "--interactive");
    auto labels = mapping(v["labels"]);
    for (auto &[name, val] : labels.items())
    {
        if (name.starts_with("com.docker.compose.") || name.starts_with("io.wslcdesktop."))
            bad("labels." + name);
        arg(a, "label", name + "=" + field(labels, name));
    }
    Dict vars;
    for (auto &file : strings(v["env_file"]))
    {
        auto data = dotenv(wide(pathAt(dir, file)), env);
        for (auto &[name, val] : data)
            vars[name] = val;
    }
    auto custom = mapping(v["environment"]);
    for (auto &[name, val] : custom.items())
    {
        if (val.is_null())
        {
            auto ptr = _wgetenv(wide(name).c_str());
            if (ptr)
                vars[name] = utf8(ptr);
            else if (env.contains(name))
                vars[name] = env.at(name);
            else
                vars.erase(name);
        }
        else
            vars[name] = scalar(val);
    }
    for (auto &[name, val] : vars)
    {
        arg(a, "env", name + "=" + val);
        s.variables.push_back(name);
    }
    for (auto &port : v["ports"])
    {
        S spec;
        if (port.is_object())
        {
            check(port, "target published host_ip protocol", "ports");
            for (auto key : {"host_ip", "published"})
                if (port.contains(key))
                    spec += scalar(port[key]) + ":";
            spec += field(port, "target") + "/" + port.value("protocol", "tcp");
        }
        else
            spec = scalar(port);
        static const std::regex syntax(R"(((\d{1,3}\.){3}\d{1,3}:)?(\d{1,5}:)?\d{1,5}(/tcp|/udp)?)");
        if (!std::regex_match(spec, syntax))
            bad("ports");
        for (auto part : split(spec.substr(0, spec.find('/')), ':'))
            if (part.find('.') == S::npos && (std::stoi(part) < 1 || std::stoi(part) > 65535))
                bad("ports");
        arg(a, "publish", spec);
        s.ports.push_back(spec);
    }
    for (auto &m : v["volumes"])
    {
        s.mounts.push_back(mountTarget(p, dir, m));
        arg(a, "volume", s.mounts.back());
    }
    auto nets = mapping(v["networks"]);
    if (nets.empty())
        nets["default"] = nullptr;
    for (auto &[key, net] : nets.items())
    {
        if (!p.networks.contains(key))
            bad("networks." + key);
        check(net, "aliases", "networks." + key);
        S name = p.networks.at(key).name;
        bool first = s.networks.empty();
        Args flags;
        if (first)
            arg(flags, "network", name);
        arg(flags, "network-alias", k);
        for (auto &alias : strings(net["aliases"]))
            arg(flags, "network-alias", alias);
        if (first)
            a.insert(a.end(), flags.begin(), flags.end());
        else
        {
            flags.push_back(name);
            s.connections.push_back(flags);
        }
        s.networks.push_back(name);
    }
    auto dependencies = mapping(v["depends_on"]);
    for (auto &[key, d] : dependencies.items())
    {
        check(d, "condition", "depends_on." + key);
        S condition = d.is_null() ? "service_started" : field(d, "condition");
        if (condition != "service_started" && condition != "service_healthy" &&
            condition != "service_completed_successfully")
            bad("depends_on." + key);
        s.dependencies[key] = condition;
    }
    health(a, v["healthcheck"]);
    auto ep = words(v["entrypoint"]), cmd = words(v["command"]);
    if (!ep.empty())
        arg(a, "entrypoint", ep.front());
    a.push_back(s.image);
    if (!ep.empty())
        a.insert(a.end(), ep.begin() + 1, ep.end());
    a.insert(a.end(), cmd.begin(), cmd.end());
    s.hash = digest(Json::array({a, s.build, s.connections}).dump());
    return s;
}
} // namespace
Json Project::metadata() const
{
    return Json{{"name", name}, {"files", paths}, {"profiles", profiles}};
}
S Project::summary(std::string_view inactiveLabel) const
{
    S out;
    for (auto &path : paths)
        out += path + "\n";
    auto append = [&](const Service &s, bool active) {
        out += "\n" + s.key + "   ·   " + s.image + "   ·   " + s.name;
        if (!active)
            out += "   ·   " + S(inactiveLabel);
        out += '\n';
        auto list = [&](S key, Args values) {
            if (!values.empty())
            {
                out += "  " + key;
                for (auto &v : values)
                    out += "   " + v;
                out += "\n";
            }
        };
        list("profiles", s.profiles);
        if (!s.build.empty())
            list("build", {s.build.back()});
        list("ports", s.ports);
        list("networks", s.networks);
        list("volumes", s.mounts);
        list("environment", s.variables);
        for (auto &[k, c] : s.dependencies)
            list("depends_on", {k, c});
    };
    for (const auto &s : services)
        append(s, true);
    for (const auto &s : inactiveServices)
        append(s, false);
    return out;
}
Project load(const Args &paths, const Args &profiles)
try
{
    if (paths.empty())
        bad("compose.yaml");
    auto dir = fs::absolute(wide(paths.front())).parent_path();
    Dict env;
    if (fs::exists(dir / ".env"))
        env = dotenv(dir / ".env", {});
    Json root;
    for (auto &path : paths)
    {
        size_t budget = 8388608;
        auto docs = YAML::LoadAll(read(wide(path)));
        if (docs.size() != 1)
            bad(path);
        Json parsed = decode(docs[0], env, 0, budget);
        check(parsed, "name version services networks volumes", "compose");
        for (auto &[key, obj] : parsed["services"].items())
        {
            if (!obj.is_object())
                bad("services." + key);
            for (auto prop : {"environment", "labels", "networks", "depends_on"})
                if (obj.contains(prop))
                    obj[prop] = mapping(obj[prop]);
        }
        merge(root, parsed);
    }
    Project p;
    p.paths = paths;
    p.profiles = profiles;
    p.name = field(root, "name");
    if (env.contains("COMPOSE_PROJECT_NAME"))
        p.name = env["COMPOSE_PROJECT_NAME"];
    if (p.name.empty())
    {
        for (unsigned char c : str(dir.filename()))
            if (c < 128 && (isalnum(c) || (!p.name.empty() && (c == '-' || c == '_'))))
                p.name += char(tolower(c));
        if (p.name.empty())
            p.name = "project-" + digest(str(dir)).substr(0, 8);
    }
    if (!std::regex_match(p.name, std::regex("[a-z0-9][a-z0-9_-]*")))
        bad("name");
    p.owner = digest(str(fs::weakly_canonical(wide(paths[0]))) + "|" + p.name);
    if (!root["services"].is_object() || root["services"].empty())
        bad("services");
    for (S kind : {"networks", "volumes"})
    {
        auto &items = root[kind];
        if (!items.is_null() && !items.is_object())
            bad(kind);
        for (auto &[key, x] : items.items())
        {
            check(x, kind == "networks" ? "name external driver internal" : "name external driver",
                  kind + "." + key);
            Resource r;
            r.external = yes(field(x, "external"));
            r.name = field(x, "name");
            if (r.name.empty())
                r.name = r.external ? key : p.name + "_" + key;
            if (!valid(r.name))
                bad(key);
            if (x.contains("driver"))
                arg(r.options, "driver", scalar(x["driver"]));
            if (yes(field(x, "internal")))
                r.options.push_back("--internal");
            (kind == "networks" ? p.networks : p.volumes)[key] = r;
        }
    }
    p.networks.try_emplace("default", Resource{p.name + "_default"});
    std::map<S, Service> all;
    std::set<S> names;
    for (auto &[k, v] : root["services"].items())
    {
        auto filters = strings(v["profiles"]);
        if (!filters.empty() && !std::ranges::any_of(profiles, [&](auto &pr) {
                return pr == "*" || std::ranges::find(filters, pr) != filters.end();
            }))
        {
            // Resolve only display fields. Full validation runs when the profile is enabled.
            Service entry;
            entry.key = k;
            entry.name = field(v, "container_name");
            if (entry.name.empty())
                entry.name = p.name + "-" + k + "-1";
            entry.image = field(v, "image");
            if (entry.image.empty() && v.contains("build"))
                entry.image = p.name + "-" + k;
            entry.profiles = std::move(filters);
            p.inactiveServices.push_back(std::move(entry));
            continue;
        }
        auto s = service(p, k, v, dir, env);
        s.profiles = std::move(filters);
        if (!names.insert(s.name).second)
            bad(s.name);
        all.emplace(k, std::move(s));
    }
    if (all.empty())
        p.error = "@profilesNeeded";
    std::set<S> done, visiting;
    std::function<void(S)> visit = [&](S k) {
        if (done.contains(k))
            return;
        if (!all.contains(k) || !visiting.insert(k).second)
            bad("depends_on." + k);
        for (auto &[dep, c] : all.at(k).dependencies)
            visit(dep);
        done.insert(k);
        p.services.push_back(all.at(k));
    };
    for (auto &[k, s] : all)
        visit(k);
    std::erase_if(p.networks, [&](auto &entry) {
        return std::ranges::none_of(p.services, [&](auto &s) {
            return std::ranges::find(s.networks, entry.second.name) != s.networks.end();
        });
    });
    std::erase_if(p.volumes, [&](auto &entry) {
        return std::ranges::none_of(p.services, [&](auto &s) {
            return std::ranges::any_of(s.mounts,
                                       [&](auto &m) { return m.starts_with(entry.second.name + ":"); });
        });
    });
    return p;
}
catch (const YAML::Exception &e)
{
    bad("YAML @ " + std::to_string(e.mark.line + 1) + ":" + std::to_string(e.mark.column + 1));
}
catch (const Json::exception &)
{
    bad("YAML / schema");
}
} // namespace compose
