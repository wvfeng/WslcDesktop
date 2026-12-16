#include "Models/Core.h"
#include <windows.h>
#include <shellapi.h>
S utf8(std::wstring_view s)
{
    S r(WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), (int)r.size(), nullptr, nullptr);
    return r;
}
std::wstring wide(const S &s)
{
    std::wstring r(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0),
                   0);
    if (!s.empty() && r.empty())
        throw std::runtime_error("UTF-8");
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), (int)r.size());
    return r;
}
std::wstring command(const Args &args)
{
    std::wstring r;
    for (auto &arg : args)
    {
        if (arg.find('\0') != S::npos)
            throw std::invalid_argument("NUL");
        if (!r.empty())
            r += ' ';
        r += '"';
        int slashes = 0;
        for (auto c : wide(arg))
        {
            if (c == '\\')
            {
                slashes++;
                continue;
            }
            r.append(c == '"' ? 2 * slashes + 1 : slashes, L'\\');
            slashes = 0;
            r += c;
        }
        r.append(2 * slashes, L'\\');
        r += '"';
    }
    return r;
}
struct Handle
{
    HANDLE h = nullptr;
    void reset()
    {
        if (h && h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        h = nullptr;
    }
    ~Handle()
    {
        reset();
    }
};
static void require(BOOL success)
{
    if (!success)
        throw std::system_error(GetLastError(), std::system_category());
}
ProcessRunner::ProcessRunner()
{
    wchar_t path[32768]{};
    if (GetEnvironmentVariableW(L"WslcDesktop_WSLC_PATH", path, 32768))
        exe = path;
    else
    {
        GetEnvironmentVariableW(L"ProgramFiles", path, 32768);
        exe = std::wstring(path) + L"\\WSL\\wslc.exe";
    }
}
Result ProcessRunner::run(const Args &args, Stop stop, int timeout, Line report)
{
    return runLogged(args, stop, timeout, std::move(report), {});
}
Result ProcessRunner::runLogged(const Args &args, Stop stop, int timeout, Line report, S context)
{
    checkStop(stop);
    auto begin = Clock::now();
    auto record = log.append("[CMD]   " + context + "wslc " + commandSummary(args));
    auto finish = [&](S status) {
        log.update(record, std::to_string((Clock::now() - begin) / 1ms) + " ms   ·   " + status);
    };
    try
    {
        auto result = launch(args, stop, timeout, std::move(report));
        S status = (result.code ? S("[ERROR] ") : S{}) + "exit " + std::to_string(result.code);
        if (result.code && result.err.find("WSAEADDRINUSE") != S::npos)
            status += "   ·   WSAEADDRINUSE";
        finish(status);
        return result;
    }
    catch (const std::exception &e)
    {
        // An exception from an output callback may contain application data.
        finish(stop.stop_requested()       ? "cancelled"
               : S(e.what()) == "@timeout" ? "[ERROR] timeout"
                                           : "[ERROR] failed");
        throw;
    }
}
Result ProcessRunner::launch(const Args &args, Stop stop, int timeout, Line report)
{
    auto begin = Clock::now();
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle out, err, outW, errW, input, proc, thread;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    PROCESS_INFORMATION pi{};
    auto cmd = L"\"" + exe + L"\" " + command(args);
    {
        static std::mutex launches;
        std::lock_guard lock(launches);
        require(CreatePipe(&out.h, &outW.h, &sa, 0));
        require(CreatePipe(&err.h, &errW.h, &sa, 0));
        input.h = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0,
                              nullptr);
        si.StartupInfo.hStdInput = input.h;
        si.StartupInfo.hStdOutput = outW.h;
        si.StartupInfo.hStdError = errW.h;
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        std::vector<char> buf(bytes);
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
        require(InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes));
        HANDLE handles[] = {input.h, outW.h, errW.h};
        BOOL ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                            sizeof handles, nullptr, nullptr) &&
                  CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                                 &si.StartupInfo, &pi);
        DWORD error = GetLastError();
        DeleteProcThreadAttributeList(si.lpAttributeList);
        if (!ok)
            throw std::runtime_error("wslc.exe · Win32 " + std::to_string(error));
        proc.h = pi.hProcess;
        thread.h = pi.hThread;
        outW.reset();
        errW.reset();
    }
    Result result;
    S partial[2];
    bool cancelled = false;
    auto drain = [&](HANDLE h, S &dest, int i) {
        for (int n = 0; n < 16; n++)
        {
            DWORD available = 0, read = 0;
            char b[16384];
            if (!PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr) || !available ||
                !ReadFile(h, b, std::min<DWORD>(sizeof b, available), &read, nullptr))
                break;
            if (report)
            {
                partial[i].append(b, read);
                auto &p = partial[i];
                size_t pos;
                while ((pos = p.find('\n')) != S::npos)
                {
                    report(p.substr(0, pos));
                    p.erase(0, pos + 1);
                }
                if (p.size() > 65536)
                {
                    auto end = p.size() - 4;
                    while (end > 0 && (p[end] & 0xc0) == 0x80)
                        --end;
                    if (!end)
                        throw std::runtime_error("@binary");
                    report(p.substr(0, end));
                    p.erase(0, end);
                }
            }
            if (!report || i)
            {
                dest.append(b, read);
                if (report && dest.size() > 4096)
                    dest.erase(0, dest.size() - 4096);
            }
            if (dest.size() > 128 * 1024 * 1024)
                throw std::runtime_error("@tooLarge");
        }
    };
    try
    {
        for (;;)
        {
            bool finished = WaitForSingleObject(proc.h, 0) == WAIT_OBJECT_0;
            drain(out.h, result.out, 0);
            drain(err.h, result.err, 1);
            if (finished)
                break;
            if (stop.stop_requested() || (timeout && Clock::now() - begin > std::chrono::seconds(timeout)))
            {
                cancelled = true;
                TerminateProcess(proc.h, 1);
                WaitForSingleObject(proc.h, 3000);
                break;
            }
            WaitForSingleObject(proc.h, 8);
        }
        if (report)
            for (auto &s : partial)
                if (!s.empty())
                    report(s);
    }
    catch (...)
    {
        TerminateProcess(proc.h, 1);
        throw;
    }
    DWORD code;
    require(GetExitCodeProcess(proc.h, &code));
    result.code = (int)code;
    if (cancelled)
        throw std::runtime_error(stop.stop_requested() ? "@cancelled" : "@timeout");
    return result;
}
void ProcessRunner::terminal(S id)
{
    auto record = log.append("[CMD]   wslc exec -it " + id.substr(0, 12) + " /bin/sh");
    auto args = command({"exec", "-it", id, "/bin/sh"});
    auto wt = L"\"" + exe + L"\" " + args;
    if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"wt.exe", wt.c_str(), nullptr, SW_SHOW) > 32)
    {
        log.update(record, "Windows Terminal");
        return;
    }
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), wt.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr,
                        &si, &pi))
    {
        auto code = GetLastError();
        log.update(record, "[ERROR] Win32 " + std::to_string(code));
        throw std::system_error(code, std::system_category());
    }
    log.update(record, "Console");
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}
