// conpty.h - a shell running in a Windows pseudo console (ConPTY) for the built-in terminal.
// start() creates the pseudo console and the shell process (in a job object that kills the whole process tree
// when the session stops or ELFiles exits). A reader thread collects the output and posts `msg` (wParam 0) to the
// window once per batch; when the shell exits the window gets `msg` with wParam 1. lParam is the `tag` given to start(). The UI thread takes the bytes
// with read() and feeds them to a VtScreen.
#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>

#include "term_api.h"

class ConPty {
public:
    ConPty() = default;
    ~ConPty() { stop(); }
    ConPty(const ConPty&) = delete;
    ConPty& operator=(const ConPty&) = delete;

    // cmdline: full command line of the shell; cwd: its working folder (empty: inherited).
    TERM_API bool start(const std::wstring& cmdline, const std::wstring& cwd, int cols, int rows, HWND notify, UINT msg,
                        LPARAM tag = 0);
    TERM_API void stop();                                  // ends the shell and everything it started; waits for the reader
    bool running() const { return pc_ != nullptr; }
    bool exited() const { return exited_.load(); }
    TERM_API void write(const std::string& bytes);         // keyboard input (UTF-8 / VT sequences)
    TERM_API void resize(int cols, int rows);
    TERM_API bool read(std::string& out);                  // appends the pending output; false when there was none
    const std::wstring& error() const { return error_; }
    DWORD process_id() const { return pid_; }   // the shell (0 before start)

private:
    static DWORD WINAPI reader_main(void* self);
    static void CALLBACK on_exit(void* self, BOOLEAN timed_out);

    HPCON pc_ = nullptr;
    HANDLE in_w_ = nullptr;      // our end of the input pipe
    HANDLE out_r_ = nullptr;     // our end of the output pipe
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
    HANDLE reader_ = nullptr;
    HANDLE wait_ = nullptr;
    HWND notify_ = nullptr;
    UINT msg_ = 0;
    LPARAM tag_ = 0;
    DWORD pid_ = 0;
    int cols_ = 0, rows_ = 0;
    std::mutex mu_;
    std::string pending_;
    std::atomic<bool> posted_{false};
    std::atomic<bool> exited_{false};
    std::wstring error_;
};

// Default shell command line: pwsh (PowerShell 7) when installed, else Windows PowerShell, else cmd.exe.
TERM_API std::wstring conpty_default_shell();
// True for PowerShell command lines (pwsh / powershell), false for cmd and others.
TERM_API bool conpty_is_powershell(const std::wstring& cmdline);
// Command that makes the shell change to `dir` ("Set-Location -LiteralPath '...'" / "cd /d \"...\"").
// A path as an argument for the shell: PowerShell 'single quotes' ('' inside), cmd "double quotes"; bare when it
// has no character the shell would take apart.
TERM_API std::wstring conpty_quote_path(const std::wstring& path, bool powershell);
TERM_API std::wstring conpty_cd_command(const std::wstring& dir, bool powershell);
