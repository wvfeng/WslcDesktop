#include "Models/Files.h"
#include <windows.h>
static S unquote(S s)
{
    return s.size() > 1 && s.front() == '\'' && s.back() == '\'' ? s.substr(1, s.size() - 2) : s;
}
Folder browse(IProcessRunner &cli, S id, S path, bool running, Snap snap, Stop stop)
{
    Folder folder{id, normal(path)};
    if (running && !snap)
    {
        auto res =
            cli.run({"exec", "--env", "QUOTING_STYLE=literal", "--env", "LC_ALL=C", id, "find", folder.path,
                     "-mindepth", "1", "-maxdepth", "1", "-exec", "stat", "-c", "%A|%s|%Y|%N", "{}", "+"},
                    stop);
        if (res.code != 126 && res.code != 127 && res.err.find("executable file not found") == S::npos &&
            res.err.find("stat: No such file") == S::npos && res.err.find("0x80070002") == S::npos &&
            res.err.find("ERROR_FILE_NOT_FOUND") == S::npos)
        {
            if (res.code && res.out.empty())
                res.checked();
            folder.warning = trim(res.err);
            if (res.code && folder.warning.empty())
                folder.warning = "WSLC " + std::to_string(res.code);
            std::istringstream lines(res.out);
            S line;
            while (getline(lines, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty())
                    continue;
                std::istringstream stream(line);
                S mode, size, time, p, link;
                if (!getline(stream, mode, '|') || mode.empty() || !getline(stream, size, '|') ||
                    !getline(stream, time, '|') || !getline(stream, p))
                    throw std::runtime_error("@badList");
                if (mode[0] == 'l')
                {
                    auto k = p.find(" -> ");
                    if (k != S::npos)
                    {
                        link = unquote(p.substr(k + 4));
                        p = unquote(p.substr(0, k));
                    }
                }
                if (parent(p) != folder.path)
                    throw std::runtime_error("@badList");
                folder.files.push_back({p,
                                        mode[0] == 'd'   ? "dir"
                                        : mode[0] == '-' ? "file"
                                        : mode[0] == 'l' ? "link"
                                                         : "special",
                                        mode, stamp(std::stoll(time), "%Y-%m-%d %H:%M"), link,
                                        std::stoll(size)});
            }
            return folder;
        }
    }
    if (!snap)
    {
        snap = std::make_shared<Snapshot>();
        cli.run({"export", "--output", str(snap->tar()), id}, stop, 0).checked();
        snap->index(stop);
    }
    if (!snap->tree.count(folder.path))
        throw std::runtime_error("@missing");
    folder.files = snap->tree.at(folder.path);
    folder.snapshot = snap;
    return folder;
}
static void receive(IProcessRunner &cli, S id, FileEntry f, Snap snap, fs::path dest, Stop stop)
{
    if (f.type != "file" && f.type != "dir")
        throw std::runtime_error("@unsafe");
    if (snap)
        snap->extract(f, dest, stop);
    else
    {
        if (!safeName(f.name()))
            throw std::runtime_error("@unsafe");
        auto stage = dest.parent_path() / L"incoming";
        fs::create_directory(stage);
        cli.run({"cp", id + ":" + f.path, str(stage) + "\\"}, stop, 0).checked();
        auto src = stage / wide(f.name());
        if (!fs::exists(src) || fs::is_symlink(src))
            throw std::runtime_error("@unsafe");
        fs::rename(src, dest);
    }
}
S preview(IProcessRunner &cli, const Folder &folder, FileEntry file, Stop stop)
{
    if (file.type != "file")
        throw std::runtime_error("@unsafe");
    if (file.size > 2 * 1024 * 1024)
        throw std::runtime_error("@tooLarge");
    Temp temp;
    auto dest = temp.path / L"preview";
    receive(cli, folder.id, file, folder.snapshot, dest, stop);
    if (fs::is_symlink(dest) || !fs::is_regular_file(dest) || fs::file_size(dest) > 2 * 1024 * 1024)
        throw std::runtime_error("@tooLarge");
    std::ifstream in(dest, std::ios::binary);
    if (!in)
        throw std::runtime_error("@missing");
    S data(256 * 1024, 0);
    in.read(data.data(), data.size());
    data.resize(in.gcount());
    if (data.starts_with("\xff\xfe") || data.starts_with("\xfe\xff"))
    {
        std::wstring w;
        for (size_t i = 2; i + 1 < data.size(); i += 2)
        {
            auto x = (unsigned char)data[i], y = (unsigned char)data[i + 1];
            if (data[0] == '\xfe')
                std::swap(x, y);
            w.push_back(x + 256 * y);
        }
        data = utf8(w);
    }
    else if (data.starts_with("\xef\xbb\xbf"))
        data.erase(0, 3);
    if (data.find('\0') != S::npos)
        throw std::runtime_error("@binary");
    for (int i = 0;; i++)
    {
        try
        {
            wide(data);
            break;
        }
        catch (...)
        {
            if (i == 3 || file.size <= 256 * 1024)
                throw std::runtime_error("@binary");
            data.pop_back();
        }
    }
    if (file.path.ends_with(".json"))
        data = pretty(data);
    if (file.size > 256 * 1024)
        data += "\n… [256 KiB]";
    return data;
}
static bool reparse(fs::path p)
{
    auto a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES)
    {
        auto err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND)
            throw std::runtime_error("@unsafe");
        return false;
    }
    if (a & FILE_ATTRIBUTE_REPARSE_POINT)
        throw std::runtime_error("@unsafe");
    return true;
}
static S alternate(S name, int n)
{
    auto p = fs::path(wide(name));
    return str(p.stem()) + " (" + std::to_string(n) + ")" + str(p.extension());
}
void Transfer::execute(IProcessRunner &cli, Resolve resolve, Stop stop) const
{
    checkStop(stop);
    if (upload)
    {
        if (snapshot)
            throw std::runtime_error("@unsafe");
        std::function<void(fs::path, S)> send = [&](fs::path src, S dir) {
            checkStop(stop);
            if (!reparse(src))
                throw std::runtime_error("@missing");
            auto list = browse(cli, id, dir, true, {}, stop);
            if (list.snapshot || !list.warning.empty())
                throw std::runtime_error("@unsafe");
            S original = str(src.filename()), name = original;
            auto match = [&] {
                return std::ranges::find_if(list.files, [&](auto &f) { return f.name() == name; });
            };
            bool directory = fs::is_directory(src);
            if (auto it = match(); it != list.files.end())
            {
                auto decision = resolve(join(dir, name), directory);
                if (decision == Choice::Skip)
                    return;
                if (decision == Choice::Cancel)
                    throw std::runtime_error("@cancelled");
                if (decision == Choice::Rename)
                {
                    for (int n = 2; match() != list.files.end(); ++n)
                        name = alternate(original, n);
                }
                else if (it->type != (directory ? "dir" : "file"))
                    throw std::runtime_error("@unsafe");
                else if (directory)
                {
                    for (auto &f : fs::directory_iterator(src))
                        send(f.path(), join(dir, name));
                    return;
                }
            }
            if (directory)
                for (auto &f : fs::recursive_directory_iterator(src))
                {
                    checkStop(stop);
                    reparse(f.path());
                }
            std::unique_ptr<Temp> renamed;
            if (name != original)
            {
                renamed = std::make_unique<Temp>();
                auto tempPath = renamed->path / wide(name);
                fs::copy(src, tempPath, fs::copy_options::recursive);
                src = tempPath;
            }
            cli.run({"cp", str(src), id + ":" + (dir == "/" ? dir : dir + "/")}, stop, 0).checked();
        };
        send(local, remote);
    }
    else
    {
        if (!safeName(entry.name()) || !reparse(local))
            throw std::runtime_error("@unsafe");
        Temp temp;
        auto staged = temp.path / L"download";
        receive(cli, id, entry, snapshot, staged, stop);
        std::function<void(fs::path, fs::path)> save = [&](fs::path src, fs::path dst) {
            checkStop(stop);
            if (!reparse(src) || !safeName(str(dst.filename())))
                throw std::runtime_error("@unsafe");
            bool directory = fs::is_directory(src), overwrite = false;
            if (reparse(dst))
            {
                auto decision = resolve(str(dst), directory);
                if (decision == Choice::Skip)
                    return;
                if (decision == Choice::Cancel)
                    throw std::runtime_error("@cancelled");
                if (decision == Choice::Rename)
                {
                    auto name = str(dst.filename());
                    for (int n = 2; reparse(dst); ++n)
                        dst = dst.parent_path() / wide(alternate(name, n));
                }
                else
                {
                    if (fs::is_directory(dst) != directory)
                        throw std::runtime_error("@unsafe");
                    overwrite = true;
                }
            }
            if (directory)
            {
                if (!overwrite)
                    fs::create_directory(dst);
                for (auto &f : fs::directory_iterator(src))
                    save(f.path(), dst / f.path().filename());
            }
            else
            {
                auto progress = [](LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD,
                                   HANDLE, HANDLE, LPVOID p) -> DWORD {
                    return static_cast<Stop *>(p)->stop_requested() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
                };
                if (!CopyFileExW(src.c_str(), dst.c_str(), progress, &stop, nullptr,
                                 overwrite ? 0 : COPY_FILE_FAIL_IF_EXISTS))
                {
                    checkStop(stop);
                    throw std::runtime_error("@copyFail");
                }
            }
        };
        save(staged, local / wide(entry.name()));
    }
}
