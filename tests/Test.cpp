#include "Models/Files.h"
#include <iostream>
#include <archive.h>
#include <archive_entry.h>
#include <windows.h>
#include <shellapi.h>
#define REQUIRE(c)                                                                                           \
    if (!(c))                                                                                                \
    throw std::runtime_error(#c)
struct Fake : IProcessRunner
{
    Result result;
    Args last;
    Result run(const Args &a, Stop, int, Line) override
    {
        last = a;
        return result;
    }
};
static void unit()
{
    Fake cli;
    REQUIRE(query(cli, 0, {}).empty());
    REQUIRE(cli.last.back() == "--all");
    cli.result.out = "{\"ID\":\"same\",\"Repository\":\"demo\",\"Tag\":\"a\"}\r\n{\"ID\":\"same\","
                     "\"Repository\":\"demo\",\"Tag\":\"b\"}\n";
    auto images = query(cli, 1, {});
    REQUIRE(images.size() == 2 && images[0].key != images[1].key);
    RefreshCoordinator state;
    REQUIRE(state.request(false));
    auto epoch = state.epoch;
    REQUIRE(!state.request(true));
    REQUIRE(!state.request(true));
    REQUIRE(state.pending);
    REQUIRE(!state.complete(epoch));
    REQUIRE(state.request(true));
    REQUIRE(state.complete(state.epoch));
    Args values = {"hello", "x y", "C:\\temp path\\", "a\"\\b", "", "中文"};
    int count = 0;
    auto argv = CommandLineToArgvW(command(values).c_str(), &count);
    REQUIRE(count == values.size());
    for (int i = 0; i < count; i++)
    {
        REQUIRE(utf8(argv[i]) == values[i]);
    }
    LocalFree(argv);
    ActionFields fields{.target = "alpine", .name = " test ", .command = "echo secret",
                        .ports = "8000:80/tcp", .environment = "PASSWORD=secret", .volumes = "data:/data"};
    REQUIRE(command(runArgs(fields, false, true)).find(L"secret") == std::wstring::npos);
    REQUIRE(commandSummary(runArgs(fields, false)).find("secret") == S::npos);
    REQUIRE(commandSummary(runArgs(fields, true)).find("--name test") != S::npos);
    REQUIRE(fields.validTarget());
    for (const auto *target : {"", "   ", "  -invalid", "image\nother", "image\rother"})
    {
        fields.target = target;
        REQUIRE(!fields.validTarget());
    }
    REQUIRE(commandSummary({"cp", "secret.txt", "id:/secret.txt"}).find("secret") == S::npos);
    RuntimeLog log;
    auto old = log.append("old");
    log.clear();
    log.update(old, "finished");
    REQUIRE(log.snapshot().empty());
    for (size_t i = 0; i <= RuntimeLog::limit; ++i)
        log.append("item-" + std::to_string(i));
    auto lines = split(log.snapshot());
    REQUIRE(lines.size() == RuntimeLog::limit);
    REQUIRE(lines.front().ends_with("item-1"));
    REQUIRE(lines.back().ends_with("item-" + std::to_string(RuntimeLog::limit)));
    REQUIRE(normal("/a/b/../d") == "/a/d");
    for (S n : {"..", "AUX", "a/b", "COM1.log", "C:evil", "\\dir", "a?b", "a."})
    {
        REQUIRE(!safeName(n));
    }
    cli.result.out = "drwxrwxrwx|0|0|/tmp/中文 路径\n-rw-r--r--|42|0|/tmp/file|1\n";
    auto listing = browse(cli, "id", "/tmp", true, nullptr, {});
    REQUIRE(listing.files.size() == 2 && listing.files[1].name() == "file|1");
    Snapshot snap;
    auto a = archive_write_new();
    archive_write_set_format_pax_restricted(a);
    archive_write_open_filename_w(a, snap.tar().c_str());
    auto e = archive_entry_new();
    archive_entry_set_pathname(e, "../out");
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_size(e, 0);
    archive_write_header(a, e);
    archive_entry_free(e);
    archive_write_free(a);
    bool rejected = false;
    try
    {
        snap.index({});
    }
    catch (std::exception &)
    {
        rejected = true;
    }
    REQUIRE(rejected);
    std::stop_source cancelled;
    cancelled.request_stop();
    rejected = false;
    try
    {
        checkStop(cancelled.get_token());
    }
    catch (...)
    {
        rejected = true;
    }
    REQUIRE(rejected);
}
static S load(fs::path file)
{
    std::ifstream in(file, std::ios::binary);
    return S(std::istreambuf_iterator<char>(in), {});
}
static void integration()
{
    ProcessRunner cli;
    Temp temp;
    S name = "wslcdesktop-test-" + std::to_string(GetTickCount64());
    auto cmd = [&](Args args) {
        std::cout << args[0] << " " << args[1] << std::endl;
        return trim(cli.run(args).checked());
    };
    ActionFields params{.target = "busybox:1.37.0", .name = name, .command = "sleep 360"};
    S id = cmd(runArgs(params, false));
    if (id.find('\n') != S::npos)
        id = trim(id.substr(id.rfind('\n') + 1));
    REQUIRE(id.size() >= 12 && id.find_first_not_of("0123456789abcdef") == S::npos);
    struct Clean
    {
        ProcessRunner &cli;
        S id;
        ~Clean()
        {
            if (id.empty())
                return;
            try
            {
                cli.run({"container", "remove", "--force", id}).checked();
            }
            catch (std::exception &e)
            {
                std::cerr << "cleanup: " << id << " " << e.what();
            }
        }
    } clean{cli, id};
    auto present = [&] {
        auto rows = query(cli, 0, {});
        return std::ranges::any_of(rows, [&](auto &r) { return r.target == id; });
    };
    REQUIRE(present());
    auto dir = temp.path / L"中文 test";
    fs::create_directory(dir);
    S bytes;
    for (int n = 0; n < 65536; n++)
        bytes.push_back((char)n);
    std::ofstream(dir / L"binary.bin", std::ios::binary).write(bytes.data(), bytes.size());
    std::ofstream(dir / L"one.txt", std::ios::binary) << "hello";
    auto reject = [](S, bool) -> Choice { throw std::runtime_error("unexpected collision"); };
    std::cout << "upload" << std::endl;
    Transfer{id, "/tmp", dir, true}.execute(cli, reject, {});
    std::cout << "listing" << std::endl;
    auto live = browse(cli, id, "/tmp/中文 test", true, nullptr, {});
    REQUIRE(!live.snapshot && live.files.size() == 2);
    for (auto &f : live.files)
        if (f.name() == "one.txt")
        {
            REQUIRE(preview(cli, live, f, {}) == "hello");
        }
    std::cout << "download dir" << std::endl;
    auto root = browse(cli, id, "/tmp", true, nullptr, {});
    auto entry = root.files.at(0);
    auto out = temp.path / L"out";
    fs::create_directory(out);
    Transfer download{id, "/tmp", out, false, {}, entry};
    download.execute(cli, reject, {});
    REQUIRE(load(out / dir.filename() / L"binary.bin") == bytes);
    download.execute(cli, [](S, bool) { return Choice::Rename; }, {});
    REQUIRE(load(out / L"中文 test (2)" / L"binary.bin") == bytes);
    cmd({"container", "stop", id});
    auto snap = browse(cli, id, "/tmp/中文 test", false, nullptr, {});
    REQUIRE(snap.snapshot && snap.files.size() == 2);
    for (auto &f : snap.files)
        if (f.name() == "one.txt")
        {
            REQUIRE(preview(cli, snap, f, {}) == "hello");
        }
    std::cout << "live and snapshot OK" << std::endl;
    cmd({"container", "remove", id});
    clean.id.clear();
    REQUIRE(!present());
    for (int k : {1, 2, 3})
    {
        S target = k == 1 ? name + ":test" : name;
        if (k == 1)
            cmd({"image", "tag", "busybox:1.37.0", target});
        else
            cmd({resources[k], "create", target});
        auto exists = [&] {
            auto rows = query(cli, k, {});
            return std::ranges::any_of(rows, [&](auto &r) { return r.name == target; });
        };
        try
        {
            REQUIRE(exists());
        }
        catch (...)
        {
            cmd({resources[k], "remove", target});
            throw;
        }
        cmd({resources[k], "remove", target});
        REQUIRE(!exists());
    }
}
int main(int argc, char **argv)
{
    try
    {
        unit();
        if (argc == 2 && S(argv[1]) == "--integration")
            integration();
        std::cout << "PASS\n";
        return 0;
    }
    catch (std::exception &err)
    {
        std::cerr << err.what() << std::endl;
        return 1;
    }
}
