#pragma once
#include "Core.h"
struct Temp
{
    fs::path path;
    Temp();
    ~Temp();
    Temp(const Temp &) = delete;
};
struct FileEntry
{
    S path, type, mode, modified, link;
    int64_t size = 0;
    S name() const
    {
        return path.substr(path.rfind('/') + 1);
    }
};
using Entries = std::vector<FileEntry>;
S normal(S path);
S parent(S path);
S join(S dir, S name);
bool safeName(S);
struct Snapshot
{
    Temp temp;
    S created = stamp();
    std::map<S, Entries> tree;
    fs::path tar() const
    {
        return temp.path / L"snapshot.tar";
    }
    void index(Stop);
    void extract(const FileEntry &, fs::path target, Stop) const;
};
using Snap = std::shared_ptr<Snapshot>;
struct Folder
{
    S id, path, warning;
    Entries files;
    Snap snapshot;
};
Folder browse(IProcessRunner &, S id, S path, bool running, Snap cached, Stop);
S preview(IProcessRunner &, const Folder &, FileEntry, Stop);
enum class Choice
{
    Replace,
    Skip,
    Rename,
    Cancel
};
using Resolve = std::function<Choice(S, bool)>;
struct Transfer
{
    S id, remote;
    fs::path local;
    bool upload;
    Snap snapshot;
    FileEntry entry;
    void execute(IProcessRunner &, Resolve, Stop) const;
};
