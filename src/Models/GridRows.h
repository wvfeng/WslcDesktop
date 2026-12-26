#pragma once
#include <cstdint>
#include <string>
#include <variant>

struct ContainerRow
{
    std::string name, image, status, cpu, memory, ports, created, id;
    int64_t depth = 0;
    std::string state;
    std::string level() const { return depth ? "child" : "root"; }
    bool operator==(const ContainerRow &) const = default;
};

struct ImageRow
{
    std::string repository, tag, id, size, containers, created;
    bool operator==(const ImageRow &) const = default;
};

struct VolumeRow
{
    std::string name, driver, scope, mount, used;
    bool operator==(const VolumeRow &) const = default;
};

struct NetworkRow
{
    std::string name, driver, scope, id, ipv4, ipv6, created;
    bool operator==(const NetworkRow &) const = default;
};

struct ProjectRow
{
    std::string name, status, services, image;
    int64_t depth = 0;
    std::string level() const { return depth ? "child" : "root"; }
    bool disabled = false;
    double inactive() const { return disabled ? 1.0 : 0.0; }
    bool operator==(const ProjectRow &) const = default;
};

struct FileRow
{
    std::string name, kind, type, mode, modified, target;
    int64_t size = 0;
    std::string sizeText() const { return kind == "file" ? std::to_string(size) : ""; }
    std::string symbol() const
    {
        return kind == "dir" ? "\ue8b7" : kind == "link" ? "\ue71b" : kind == "file" ? "\ue8a5" : "\ue9ce";
    }
    bool operator==(const FileRow &) const = default;
};

using GridRow = std::variant<ContainerRow, ImageRow, VolumeRow, NetworkRow, FileRow, ProjectRow>;
