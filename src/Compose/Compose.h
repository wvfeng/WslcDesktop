#pragma once
#include "Models/Core.h"
#include <map>
namespace compose
{
using Dict = std::map<S, S>;
struct Resource
{
    S name;
    bool external = false;
    Args options;
};
struct Service
{
    S key, name, image, hash, pullPolicy;
    Args create, build;
    Dict dependencies;
    std::vector<Args> connections;
    Args networks, mounts, ports, variables, profiles;
};
struct Project
{
    S name, owner, error;
    Args paths, profiles;
    std::map<S, Resource> networks, volumes;
    std::vector<Service> services;
    // Display metadata for services excluded from the current deployment plan.
    std::vector<Service> inactiveServices;
    Json metadata() const;
    S summary(std::string_view inactiveLabel = "Profile disabled") const;
};
S digest(const S &);
Project load(const Args &files, const Args &profiles = {});
inline constexpr auto ownerKey = "io.wslcdesktop.owner", serviceKey = "com.docker.compose.service",
                      projectKey = "com.docker.compose.project", hashKey = "io.wslcdesktop.config";
S label(const Row &, const S &);
void execute(IProcessRunner &, const Project &, const S &operation, Stop, Line progress = {});
void execute(ProcessRunner &, const Project &, const S &operation, Stop, Line progress = {});
} // namespace compose
