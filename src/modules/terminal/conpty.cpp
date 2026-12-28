// conpty.cpp - shell in a Windows pseudo console (see conpty.h).
#include "conpty.h"
#include <wctype.h>
#include <algorithm>
#include <vector>

namespace {

bool file_exists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring env(const wchar_t* name) {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : std::wstring();
}

}  // namespace

std::wstring conpty_default_shell() {
    wchar_t buf[MAX_PATH];
    if (SearchPathW(nullptr, L"pwsh.exe", nullptr, MAX_PATH, buf, nullptr) > 0) {
        return L"\"" + std::wstring(buf) + L"\" -NoLogo";
    }
    const std::wstring pf = env(L"ProgramFiles");
    if (!pf.empty() && file_exists(pf + L"\\PowerShell\\7\\pwsh.exe")) {
        return L"\"" + pf + L"\\PowerShell\\7\\pwsh.exe\" -NoLogo";
    }
    std::wstring sys;
    const UINT n = GetSystemDirectoryW(buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) sys.assign(buf, n);
    if (!sys.empty() && file_exists(sys + L"\\WindowsPowerShell\\v1.0\\powershell.exe")) {
        return L"\"" + sys + L"\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoLogo";
    }
    const std::wstring comspec = env(L"ComSpec");
    if (!comspec.empty() && file_exists(comspec)) return L"\"" + comspec + L"\"";
    return sys.empty() ? std::wstring(L"cmd.exe") : L"\"" + sys + L"\\cmd.exe\"";
}

bool conpty_is_powershell(const std::wstring& cmdline) {
    std::wstring low = cmdline;
    std::transform(low.begin(), low.end(), low.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    // The program name: up to the closing quote, or the first space.
    std::wstring prog;
    if (!low.empty() && low[0] == L'"') {
        const size_t q = low.find(L'"', 1);
        prog = low.substr(1, q == std::wstring::npos ? std::wstring::npos : q - 1);
    } else {
        prog = low.substr(0, low.find(L' '));
    }
    const size_t slash = prog.find_last_of(L"\\/");
    if (slash != std::wstring::npos) prog.erase(0, slash + 1);
    return prog == L"pwsh" || prog == L"pwsh.exe" || prog == L"powershell" || prog == L"powershell.exe";
}

std::wstring conpty_cd_command(const std::wstring& dir, bool powershell) {
    if (powershell) {
        std::wstring q;
        for (wchar_t c : dir) {
            q.push_back(c);
            if (c == L'\'' || c == L'\u2018' || c == L'\u2019') q.push_back(c);   // PowerShell quote escaping
        }
        return L"Set-Location -LiteralPath '" + q + L"'";
    }
    return L"cd /d \"" + dir + L"\"";
}

bool ConPty::start(const std::wstring& cmdline, const std::wstring& cwd, int cols, int rows, HWND notify, UINT msg,
                   LPARAM tag) {
    stop();
    error_.clear();
    exited_ = false;
    posted_ = false;
    notify_ = notify;
    msg_ = msg;
    tag_ = tag;
    cols_ = std::max(1, cols);
    rows_ = std::max(1, rows);
    HANDLE in_r = nullptr, out_w = nullptr;
    if (!CreatePipe(&in_r, &in_w_, nullptr, 0) || !CreatePipe(&out_r_, &out_w, nullptr, 0)) {
        error_ = L"Cannot create pipes";
        if (in_r) CloseHandle(in_r);
        stop();
        return false;
    }
    const COORD size = {static_cast<SHORT>(std::min(cols_, 32767)), static_cast<SHORT>(std::min(rows_, 32767))};
    const HRESULT hr = CreatePseudoConsole(size, in_r, out_w, 0, &pc_);
    CloseHandle(in_r);    // the pseudo console has its own references now
    CloseHandle(out_w);
    if (FAILED(hr)) {
        pc_ = nullptr;
        error_ = L"Pseudo console is not available (Windows 10 1809 or later needed)";
        stop();
        return false;
    }
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<unsigned char> attr_buf(attr_size);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size) ||
        !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, pc_, sizeof(pc_), nullptr,
                                   nullptr)) {
        error_ = L"Cannot attach the pseudo console";
        stop();
        return false;
    }
    STARTUPINFOEXW si = {};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;   // no handles: the shell must not inherit ELFiles's (if any)
    si.lpAttributeList = attrs;
    job_ = CreateJobObjectW(nullptr, nullptr);
    if (job_) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &li, sizeof(li));
    }
    std::vector<wchar_t> cl(cmdline.begin(), cmdline.end());
    cl.push_back(L'\0');
    PROCESS_INFORMATION pi = {};
    const DWORD cwd_attr = cwd.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(cwd.c_str());
    const bool cwd_ok = cwd_attr != INVALID_FILE_ATTRIBUTES && (cwd_attr & FILE_ATTRIBUTE_DIRECTORY);
    const BOOL ok = CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE,
                                   EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
                                   nullptr, cwd_ok ? cwd.c_str() : nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    if (!ok) {
        error_ = L"Cannot start " + cmdline + L" (error " + std::to_wstring(GetLastError()) + L")";
        stop();
        return false;
    }
    if (job_) AssignProcessToJobObject(job_, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    pid_ = pi.dwProcessId;
    reader_ = CreateThread(nullptr, 0, reader_main, this, 0, nullptr);
    if (!RegisterWaitForSingleObject(&wait_, process_, on_exit, this, INFINITE, WT_EXECUTEONLYONCE)) wait_ = nullptr;
    return true;
}

DWORD WINAPI ConPty::reader_main(void* self) {
    ConPty* p = static_cast<ConPty*>(self);
    std::vector<char> buf(65536);
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(p->out_r_, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr) || got == 0) break;
        {
            std::lock_guard<std::mutex> lock(p->mu_);
            p->pending_.append(buf.data(), got);
        }
        if (!p->posted_.exchange(true) && p->notify_) PostMessageW(p->notify_, p->msg_, 0, p->tag_);
    }
    return 0;
}

void CALLBACK ConPty::on_exit(void* self, BOOLEAN) {
    ConPty* p = static_cast<ConPty*>(self);
    p->exited_ = true;
    if (p->notify_) PostMessageW(p->notify_, p->msg_, 1, p->tag_);
}

void ConPty::stop() {
    if (wait_) {
        UnregisterWaitEx(wait_, INVALID_HANDLE_VALUE);   // waits for a running callback
        wait_ = nullptr;
    }
    // The shell and everything it started first, then the pseudo console (its host then has no clients left and
    // closes the output pipe, which ends the reader).
    if (job_) {
        TerminateJobObject(job_, 1);
        CloseHandle(job_);
        job_ = nullptr;
    }
    if (process_) {
        if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT) TerminateProcess(process_, 1);   // not in the job
        CloseHandle(process_);
        process_ = nullptr;
    }
    if (pc_) {
        ClosePseudoConsole(pc_);
        pc_ = nullptr;
    }
    if (in_w_) {
        CloseHandle(in_w_);
        in_w_ = nullptr;
    }
    if (reader_) {
        if (WaitForSingleObject(reader_, 3000) == WAIT_TIMEOUT) {
            CancelSynchronousIo(reader_);
            WaitForSingleObject(reader_, 2000);
        }
        CloseHandle(reader_);
        reader_ = nullptr;
    }
    if (out_r_) {
        CloseHandle(out_r_);
        out_r_ = nullptr;
    }
    std::lock_guard<std::mutex> lock(mu_);
    pending_.clear();
}

void ConPty::write(const std::string& bytes) {
    if (!in_w_ || bytes.empty()) return;
    DWORD done = 0;
    WriteFile(in_w_, bytes.data(), static_cast<DWORD>(bytes.size()), &done, nullptr);
}

void ConPty::resize(int cols, int rows) {
    cols = std::max(1, std::min(cols, 32767));
    rows = std::max(1, std::min(rows, 32767));
    if (!pc_ || (cols == cols_ && rows == rows_)) return;
    cols_ = cols;
    rows_ = rows;
    ResizePseudoConsole(pc_, COORD{static_cast<SHORT>(cols), static_cast<SHORT>(rows)});
}

bool ConPty::read(std::string& out) {
    posted_ = false;   // output arriving from now on posts a new message
    std::lock_guard<std::mutex> lock(mu_);
    if (pending_.empty()) return false;
    out.append(pending_);
    pending_.clear();
    return true;
}

std::wstring conpty_quote_path(const std::wstring& path, bool powershell) {
    bool plain = !path.empty();
    for (wchar_t c : path) {
        const bool safe = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
                          c == L'\\' || c == L'/' || c == L':' || c == L'.' || c == L'_' || c == L'-' ||
                          (c > 0x7F && !iswspace(c));
        if (!safe) plain = false;
    }
    if (plain && !(powershell && path[0] == L'-')) return path;
    if (powershell) {
        std::wstring q = L"'";
        for (wchar_t c : path) {
            if (c == L'\'' || c == 0x2018 || c == 0x2019) q.push_back(c);   // PowerShell takes curly quotes too
            q.push_back(c);
        }
        return q + L"'";
    }
    return L"\"" + path + L"\"";   // file names cannot contain '"'
}
