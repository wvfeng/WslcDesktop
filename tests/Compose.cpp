#include "Compose/Compose.h"
#include <iostream>
using namespace compose;
#define REQUIRE(e)                                                                                           \
    do                                                                                                       \
    {                                                                                                        \
        if (!(e))                                                                                            \
            throw std::runtime_error(#e);                                                                    \
    } while (false)
int main(int argc, char **argv)
{
    // Offline WSLC stand-in. An actual child process exercises the same history as the desktop.
    if (argc >= 3 && (S(argv[1]) == "container" || S(argv[1]) == "network" || S(argv[1]) == "volume" ||
                      S(argv[1]) == "build"))
    {
        if (S(argv[1]) == "container" && S(argv[2]) == "create")
            std::cout << "abc123\n";
        if (S(argv[2]) == "start")
        {
            std::cerr << "WSAEADDRINUSE private-detail\n";
            return 17;
        }
        return 0;
    }
    auto dir =
        fs::temp_directory_path() / ("wcdcompose" + std::to_string(Clock::now().time_since_epoch().count()));
    fs::create_directory(dir);
    try
    {
        S name = str(dir.filename());
        auto yaml = dir / "compose.yaml";
        std::ofstream(yaml) << "name: " << name << R"(
services:
  api:
    image: hello-world:latest
    depends_on: [redis]
    environment:
      KEY: ${VALUE:-missing}
    volumes: [data:/data]
  redis:
    image: hello-world:latest
  test:
    profiles: [dev]
    image: busybox:latest
    container_name: optional-test
volumes:
  data:
)";
        std::ofstream(dir / ".env") << "VALUE=testvalue";
        auto p = load({str(yaml)});
        REQUIRE(p.services.size() == 2 && p.services.front().key == "redis");
        REQUIRE(std::ranges::find(p.services.back().create, "KEY=testvalue") !=
                p.services.back().create.end());
        REQUIRE(p.summary().find("testvalue") == S::npos);
        REQUIRE(p.inactiveServices.size() == 1 && p.inactiveServices.front().key == "test");
        REQUIRE(p.summary().find("busybox:latest   ·   optional-test   ·   Profile disabled") != S::npos);
        REQUIRE(p.summary().find("profiles   dev") != S::npos);
        for (const S profile : {"dev", "*"})
        {
            auto enabled = load({str(yaml)}, {profile});
            REQUIRE(enabled.services.size() == 3 && enabled.inactiveServices.empty());
        }
        auto optional = dir / "optional.yaml";
        std::ofstream(optional) << "services: {debug: {profiles: [dev], image: busybox:latest}}";
        auto disabled = load({str(optional)});
        REQUIRE(disabled.error == "@profilesNeeded" && disabled.services.empty());
        REQUIRE(disabled.inactiveServices.size() == 1);
        auto overlay = dir / "override.yml";
        std::ofstream(overlay) << R"(services:
  api:
    environment: [KEY=changed]
    command: ["echo", "hello world"]
    ports: [ "8080:80/tcp" ]
)";
        auto merged = load({str(yaml), str(overlay)});
        REQUIRE(merged.services.back().hash != p.services.back().hash);
        REQUIRE(merged.services.back().create.back() == "hello world");
        REQUIRE(merged.services.back().ports.front() == "8080:80/tcp");
        REQUIRE(merged.services.front().hash == p.services.front().hash);
        {
            ProcessRunner mock;
            mock.exe = fs::absolute(argv[0]).wstring();
            auto sample = merged;
            auto &service = sample.services.front();
            service.build = {"build", "--tag", service.image, "--build-arg", "TOKEN=private-build", "."};
            service.create.insert(service.create.begin() + 2,
                                  {"--env", "KEY=private-env", "--health-cmd", "private-health", "--label",
                                   "test=private-label"});
            service.create.insert(service.create.end(), {"--name", "private-command"});
            bool failed = false;
            try
            {
                execute(mock, sample, "up", {});
            }
            catch (const std::exception &e)
            {
                failed = S(e.what()).find("WSAEADDRINUSE") != S::npos;
            }
            REQUIRE(failed);
            auto history = mock.log.snapshot();
            REQUIRE(history.find("[Compose " + name + " / up]   wslc container start abc123") != S::npos);
            REQUIRE(history.find("exit 17") != S::npos);
            REQUIRE(history.find("wslc network create") != S::npos);
            REQUIRE(history.find("wslc build --tag hello-world:latest") != S::npos);
            REQUIRE(history.find("wslc container create --env ***") != S::npos);
            REQUIRE(history.find("private-") == S::npos);
            REQUIRE(history.find("WSAEADDRINUSE") != S::npos);
        }
        for (S input :
             {"services: {a: {image: x, depends_on: [a]}}", "services: {a: {image: x, ports: ['99999:80']}}",
              "services: {a: {image: x, privileged: true}}",
              "services: {a: {image: x, volumes: ['missing:/data']}}",
              "services: {a: {image: x, depends_on: [b]}}"})
        {
            std::ofstream(dir / "bad.yaml") << input;
            bool rejected = false;
            try
            {
                load({str(dir / "bad.yaml")});
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            REQUIRE(rejected);
        }
        if (argc == 2 && S(argv[1]) == "--integration")
        {
            std::ofstream(yaml) << "name: " << name << R"(
services:
  api:
    image: redis:8.8.0
    command: ["redis-cli", "-h", "redis", "ping"]
    depends_on:
      redis:
        condition: service_healthy
    environment: [KEY=one]
  redis:
    image: redis:8.8.0
    volumes: [data:/data]
    healthcheck:
      test: ["CMD-SHELL", "redis-cli ping"]
      timeout: 3s
      interval: 2s
      retries: 5
volumes:
  data:
)";
            p = load({str(yaml)});
            ProcessRunner cli;
            auto report = [](S s) { std::cout << s << std::endl; };
            auto cleanup = [&] {
                execute(cli, p, "down", {}, report);
                auto inspect = cli.run({"volume", "inspect", name + "_data"});
                if (!inspect.code && inspect.out.find(p.owner) != S::npos)
                    cli.run({"volume", "remove", name + "_data"}).checked();
            };
            try
            {
                execute(cli, p, "up", {}, report);
                auto identify = [&] {
                    Dict ids;
                    for (auto &row : query(cli, 0, {}))
                        if (label(row, ownerKey) == p.owner)
                            ids[label(row, serviceKey)] = row.key;
                    return ids;
                };
                auto ids = identify();
                REQUIRE(ids.size() == 2);
                std::this_thread::sleep_for(1s);
                REQUIRE(cli.run({"container", "logs", ids.at("api")}).checked().find("PONG") != S::npos);
                std::ofstream(overlay) << "services:\n  api:\n    environment: [KEY=two]\n";
                auto changed = load({str(yaml), str(overlay)});
                execute(cli, changed, "up", {}, report);
                auto after = identify();
                REQUIRE(after.at("redis") == ids.at("redis") && after.at("api") != ids.at("api"));
                std::atomic_bool output = false;
                std::jthread logger([&](Stop stop) {
                    try
                    {
                        execute(cli, changed, "logs", stop, [&](S line) {
                            if (line.find("[redis]") != S::npos)
                                output = true;
                        });
                    }
                    catch (const std::exception &)
                    {
                    }
                });
                for (int i = 0; i < 80 && !output; ++i)
                    std::this_thread::sleep_for(100ms);
                logger.request_stop();
                logger.join();
                REQUIRE(output);
                p = changed;
                auto first = query(cli, 0, {});
                REQUIRE(std::ranges::count_if(first,
                                              [&](auto &r) { return label(r, ownerKey) == p.owner; }) == 2);
                execute(cli, p, "up", {}, report);
                execute(cli, p, "stop", {}, report);
                execute(cli, p, "start", {}, report);
                execute(cli, p, "restart", {}, report);
                execute(cli, p, "down", {}, report);
                REQUIRE(cli.run({"volume", "inspect", name + "_data"}).code == 0);
            }
            catch (...)
            {
                cleanup();
                throw;
            }
            cleanup();
        }
        fs::remove_all(dir);
        std::cout << "Compose OK\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
