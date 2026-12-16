#include "Models/Files.h"
#include <windows.h>
#include <objbase.h>
#include <archive.h>
#include <archive_entry.h>
Temp::Temp()
{
    GUID id{};
    if (FAILED(CoCreateGuid(&id)))
        throw std::runtime_error("GUID");
    wchar_t value[50];
    StringFromGUID2(id, value, 50);
    path = fs::temp_directory_path() / (std::wstring(L"WslcDesktop-") + value);
    if (!fs::create_directory(path))
        throw std::runtime_error("@temp");
}
Temp::~Temp()
{
    std::error_code ec;
    fs::remove_all(path, ec);
}
S parent(S p)
{
    auto i = p.rfind('/');
    return i && i != S::npos ? p.substr(0, i) : "/";
}
S join(S dir, S name)
{
    return (dir == "/" ? "" : dir) + "/" + name;
}
S normal(S path)
{
    if (!path.starts_with('/'))
        throw std::runtime_error("@absolute");
    S out = "/";
    std::istringstream input(path);
    S part;
    while (getline(input, part, '/'))
    {
        if (part == "..")
            out = parent(out);
        else if (part != "." && !part.empty())
            out = join(out, part);
    }
    return out;
}
bool safeName(S s)
{
    if (s.empty() || s.back() == '.' || s.back() == ' ' || s.find_first_of("\\/:*?\"<>|") != S::npos)
        return false;
    for (unsigned char c : s)
        if (c < 32)
            return false;
    auto w = wide(s.substr(0, s.find('.')));
    while (!w.empty() && w.back() == ' ')
        w.pop_back();
    CharUpperBuffW(w.data(), (DWORD)w.size());
    return w != L"CON" && w != L"NUL" && w != L"PRN" && w != L"AUX" && w != L"CONIN$" && w != L"CONOUT$" &&
           !(w.size() == 4 && (w.starts_with(L"COM") || w.starts_with(L"LPT")) &&
             wcschr(L"0123456789¹²³", w[3]));
}
static S entryPath(archive_entry *e)
{
    auto p = archive_entry_pathname_utf8(e);
    if (!p)
        p = archive_entry_pathname(e);
    if (!p)
        throw std::runtime_error("@unsafe");
    S name = p;
    if (name.starts_with('/') || name.find('\\') != S::npos || ("/" + name + "/").find("/../") != S::npos)
        throw std::runtime_error("@unsafe");
    return normal("/" + name);
}
template <class F> static void scan(fs::path tar, Stop stop, F fn)
{
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    auto a = reader.get();
    archive_read_support_format_tar(a);
    archive_read_set_options(a, "hdrcharset=UTF-8");
    if (archive_read_open_filename_w(a, tar.c_str(), 65536) != ARCHIVE_OK)
        throw std::runtime_error("@badTar");
    archive_entry *e;
    for (;;)
    {
        checkStop(stop);
        int rc = archive_read_next_header(a, &e);
        if (rc == ARCHIVE_EOF)
            break;
        if (rc < ARCHIVE_WARN)
            throw std::runtime_error("@badTar");
        if (!fn(a, e, entryPath(e)))
            break;
    }
}
void Snapshot::index(Stop stop)
{
    std::map<S, FileEntry> entries;
    scan(tar(), stop, [&](archive *, archive_entry *e, S path) {
        if (path == "/")
            return true;
        auto type = archive_entry_filetype(e);
        const char *link = archive_entry_symlink_utf8(e);
        entries[path] = {path,
                         archive_entry_hardlink(e) ? "special"
                         : type == AE_IFDIR        ? "dir"
                         : type == AE_IFREG        ? "file"
                         : type == AE_IFLNK        ? "link"
                                                   : "special",
                         archive_entry_strmode(e),
                         stamp(archive_entry_mtime(e), "%Y-%m-%d %H:%M"),
                         link ? link : "",
                         archive_entry_size(e)};
        for (S p = parent(path); p != "/" && !entries.count(p); p = parent(p))
            entries[p] = {p, "dir"};
        return true;
    });
    tree.clear();
    tree["/"];
    for (auto &[p, f] : entries)
    {
        tree[parent(p)].push_back(f);
        if (f.type == "dir")
            tree[p];
    }
}
void Snapshot::extract(const FileEntry &file, fs::path dest, Stop stop) const
{
    bool found = false;
    if (file.type == "dir")
        fs::create_directories(dest);
    scan(tar(), stop, [&](archive *a, archive_entry *e, S path) {
        if (file.path != path && (file.type != "dir" || !path.starts_with(file.path + "/")))
            return true;
        auto target = dest;
        if (path != file.path)
        {
            std::istringstream names(path.substr(file.path.size() + 1));
            S part;
            while (getline(names, part, '/'))
            {
                if (!safeName(part))
                    throw std::runtime_error("@unsafe");
                target /= wide(part);
            }
        }
        auto type = archive_entry_filetype(e);
        if (type == AE_IFDIR)
        {
            fs::create_directories(target);
            found = true;
        }
        else if (type == AE_IFREG && !archive_entry_hardlink(e))
        {
            fs::create_directories(target.parent_path());
            if (fs::exists(target))
                throw std::runtime_error("@unsafe");
            std::ofstream out(target, std::ios::binary);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            char buf[65536];
            for (;;)
            {
                checkStop(stop);
                auto n = archive_read_data(a, buf, sizeof buf);
                if (n < 0)
                    throw std::runtime_error("@badTar");
                if (!n)
                    break;
                out.write(buf, n);
            }
            out.close();
            found = true;
        }
        else
            throw std::runtime_error("@unsafe");
        return file.type == "dir";
    });
    if (!found)
        throw std::runtime_error("@missing");
}
