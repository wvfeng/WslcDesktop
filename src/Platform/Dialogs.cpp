#include "Platform/Dialogs.h"
#include <shobjidl.h>
#include <commctrl.h>
#include <wrl/client.h>
#include <tlhelp32.h>
#pragma comment(                                                                                             \
    linker,                                                                                                  \
    "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
using Microsoft::WRL::ComPtr;
std::vector<fs::path> pick(HWND owner, bool directory, bool many, S last)
{
    ComPtr<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))))
        throw std::runtime_error("IFileOpenDialog");
    DWORD f;
    d->GetOptions(&f);
    d->SetOptions(f | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                  (directory ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST) | (many ? FOS_ALLOWMULTISELECT : 0));
    ComPtr<IShellItem> initial;
    if (!last.empty() &&
        SUCCEEDED(SHCreateItemFromParsingName(wide(last).c_str(), nullptr, IID_PPV_ARGS(&initial))))
        d->SetFolder(initial.Get());
    std::vector<fs::path> result;
    ComPtr<IShellItemArray> items;
    if (FAILED(d->Show(owner)) || FAILED(d->GetResults(&items)))
        return result;
    DWORD count = 0;
    items->GetCount(&count);
    for (DWORD i = 0; i < count; ++i)
    {
        ComPtr<IShellItem> item;
        PWSTR p = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)))
        {
            result.emplace_back(p);
            CoTaskMemFree(p);
        }
    }
    return result;
}
void clipboard(HWND owner, S s)
{
    auto w = wide(s);
    auto bytes = (w.size() + 1) * sizeof(wchar_t);
    if (!OpenClipboard(owner))
        return;
    auto h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (auto p = GlobalLock(h))
    {
        memcpy(p, w.c_str(), bytes);
        GlobalUnlock(h);
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, h))
            h = nullptr;
    }
    if (h)
        GlobalFree(h);
    CloseClipboard();
}
int popup(HWND owner, const Args &labels, const std::set<int> &disabled, const std::set<int> &checked)
{
    auto m = CreatePopupMenu();
    int i = 0;
    for (auto &label : labels)
    {
        UINT flags = label.empty() ? MF_SEPARATOR : MF_STRING;
        if (disabled.contains(i))
            flags |= MF_GRAYED;
        if (checked.contains(i))
            flags |= MF_CHECKED;
        AppendMenuW(m, flags, ++i, wide(label).c_str());
    }
    POINT p{};
    GetCursorPos(&p);
    int index = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, owner, nullptr);
    DestroyMenu(m);
    return index - 1;
}
bool vmActive()
{
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    wchar_t user[256]{};
    GetEnvironmentVariableW(L"USERNAME", user, 256);
    auto expected = std::wstring(L"vmmemwslc-cli-") + user;
    PROCESSENTRY32W e{sizeof(e)};
    bool found = false;
    if (Process32FirstW(h, &e))
        do
        {
            if (!_wcsicmp(e.szExeFile, expected.c_str()))
            {
                found = true;
                break;
            }
        } while (Process32NextW(h, &e));
    CloseHandle(h);
    return found;
}
