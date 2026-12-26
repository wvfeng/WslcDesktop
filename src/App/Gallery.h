#pragma once

#include "ViewModels/Desktop.h"
#include <functional>
#include <stdexcept>

// Use the same list parser, compose grouping, bindings and charts as the app.
// This fixture runs in a fresh, offline software host, without starting WSLC.
inline void renderGallery(Desktop &vm, const std::function<void(S)> &paint)
{
    if (!vm.test)
        throw std::logic_error("Gallery requires the offline test host");

    sunfleck::detail::check(ui_host_resize(vm.app.nativeHandle(), 1280, 800, 96));
    vm.hostDpi = 96;
    vm.fitClient(1280, 800);
    vm.detailHeight = 364;
    vm.config = {{"zh", true}, {"theme", 1}, {"collapsed", true}, {"all", true}};
    vm.view.engineVersion = "wslc 3.0.5.0";
    vm.cache[0] = parseRows(
        0,
        R"json({"ID":"a13bdc5628fe","Names":"web","Image":"nginx:alpine","State":"running","Status":"Up 3 hours","Ports":"127.0.0.1:8080->80/tcp","CreatedAt":"2026-12-16 13:02:12","Labels":"com.docker.compose.project=web-stack,com.docker.compose.service=web"}
{"ID":"8c718a6ef003","Names":"redis","Image":"redis:7","State":"running","Status":"Up 3 hours","Ports":"127.0.0.1:6379->6379/tcp","CreatedAt":"2026-12-16 13:02:01","Labels":"com.docker.compose.project=web-stack,com.docker.compose.service=redis"}
{"ID":"cf950d8aa3e3","Names":"analytics","Image":"postgres:16","State":"running","Status":"Up 5 hours","Ports":"127.0.0.1:5432->5432/tcp","CreatedAt":"2026-12-16 11:00:41"}
{"ID":"82c4207d91a7","Names":"dev-shell","Image":"alpine:3.21","State":"exited","Status":"Exited (0)","Ports":"","CreatedAt":"2026-12-15 16:59:15"})json");

    const auto &web = vm.cache[0][0].key;
    vm.stats[web] = {{"CPUPerc", "14.30%"},         {"MemPerc", "32.10%"},         {"MemUsage", "328.7 MiB / 1 GiB"},
                     {"NetIO", "12.4 MB / 3.2 MB"}, {"BlockIO", "1.5 GB / 96 MB"}, {"PIDs", "9"}};
    vm.stats[vm.cache[0][1].key] = {{"CPUPerc", "0.18%"}, {"MemUsage", "17 MiB / 1 GiB"}};
    vm.stats[vm.cache[0][2].key] = {{"CPUPerc", "1.42%"}, {"MemUsage", "128.1 MiB / 2 GiB"}};
    vm.sampledAt = "16:41:47";
    vm.history[web + "/CPUPerc"] = {
        3.2, 4.5, 5.1, 8.6, 10.1, 7.2, 5.4, 4.8, 8.2, 12.5, 13.7, 11.9, 9.7, 7.3,
        9.4, 15.8, 21.0, 18.9, 12.6, 9.2, 11.3, 9.1, 8.5, 5.6, 4.8, 6.1, 6.5, 8.8,
        12.5, 13.6, 11.9, 8.2, 12.4, 18.2, 19.1, 16.4, 12.2, 10.6, 11.9, 9.2, 10.8, 14.3};
    vm.history[web + "/MemPerc"] = {
        20.3, 20.7, 21.1, 21.5, 21.4, 21.5, 21.9, 21.6, 21.5, 21.4, 21.9, 22.5, 23.8, 24.5,
        25.1, 25.0, 24.9, 25.2, 25.8, 26.1, 26.4, 26.2, 26.0, 25.9, 26.0, 26.7, 27.6, 28.9,
        29.2, 29.4, 29.6, 29.0, 28.9, 29.1, 29.2, 29.8, 30.2, 30.2, 30.1, 30.8, 31.9, 32.1};

    vm.translate();
    vm.containers.select(web, false);
    vm.detail("stats");
    vm.notice(vm.t("ready") + "   ·   " + vm.sampledAt + "     3 " + vm.t("running"));
    paint("containers");
    vm.config["theme"] = 2;
    vm.translate();
    paint("containers-dark");

    // Supply a directory and a text preview directly. Navigating through the
    // live file service here would require a working engine and container.
    vm.config["theme"] = 1;
    vm.detail("");
    vm.tab = "files";
    vm.detailHeight = 436;
    vm.folder.id = web;
    vm.folderRunning = true;
    vm.folderLoaded = Clock::now();
    vm.folder.path = "/etc/nginx";
    vm.folder.files = {{"/etc/nginx/conf.d", "dir", "drwxr-xr-x", "2026-12-16"},
                       {"/etc/nginx/current", "link", "lrwxrwxrwx", "2026-12-16", "conf.d"},
                       {"/etc/nginx/fastcgi_params", "file", "-rw-r--r--", "2026-12-16", "", 1007},
                       {"/etc/nginx/mime.types", "file", "-rw-r--r--", "2026-12-16", "", 5349},
                       {"/etc/nginx/nginx.conf", "file", "-rw-r--r--", "2026-12-16", "", 648},
                       {"/etc/nginx/uwsgi_params", "file", "-rw-r--r--", "2026-12-16", "", 664}};
    vm.view.filePath = vm.folder.path;
    vm.translate();
    vm.previewKey = "/etc/nginx/nginx.conf";
    vm.files.select(vm.previewKey, false);
    vm.previewOpen = true;
    vm.previewText = "user nginx;\nworker_processes auto;\n\nevents {\n    worker_connections 1024;\n}\n\n"
                     "http {\n    include /etc/nginx/mime.types;\n    sendfile on;\n"
                     "    include /etc/nginx/conf.d/*.conf;\n}";
    vm.tickView();
    vm.layout();
    paint("files");
}
