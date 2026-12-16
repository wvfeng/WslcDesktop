#pragma once
#include <windows.h>
#include <stdexcept>
#include <string_view>

// The resource bytes belong to this module and remain valid until process exit.
inline std::string_view embeddedText(const wchar_t *name)
{
    const auto module = GetModuleHandleW(nullptr);
    const auto info = FindResourceW(module, name, RT_RCDATA);
    const auto resource = info ? LoadResource(module, info) : nullptr;
    const auto data = resource ? static_cast<const char *>(LockResource(resource)) : nullptr;
    const auto length = info ? SizeofResource(module, info) : 0;
    if (!data || !length)
        throw std::runtime_error("Missing embedded WSLC Desktop resource");
    return {data, length};
}
