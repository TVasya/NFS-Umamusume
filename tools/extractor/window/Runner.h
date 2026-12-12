#pragma once
// Runs one child process (extract.py) and hands its output lines to the window.
// The child and everything it starts (the per-Uma workers, vgmstream) sit in one job: Stop() and closing the window
// end them all. They share one hidden console, so no worker opens a console window of its own.
#include <windows.h>
#include <deque>
#include <mutex>
#include <string>

class Runner {
public:
    ~Runner();
    // cmd: the whole command line; cwd: its folder. false + err when it could not start.
    bool Start(const std::wstring& cmd, const std::wstring& cwd, std::string* err);
    void Stop();                    // ends the child and all its children
    bool Pop(std::string& line);    // the next whole output line (UTF-8), if any
    bool Running() const;           // started and its output not yet fully read
    int ExitCode() const { return exitCode_; }

private:
    static DWORD WINAPI ReadThread(void* self);
    void Close();
    HANDLE job_ = nullptr, proc_ = nullptr, pipe_ = nullptr, thread_ = nullptr;
    mutable std::mutex m_;
    std::deque<std::string> lines_;
    volatile LONG reading_ = 0;
    int exitCode_ = 0;
};

// one argument quoted for CommandLineToArgvW / the MSVC runtime (backslashes before quotes doubled)
std::wstring ArgQuote(const std::wstring& a);
std::wstring Wide(const std::string& utf8);
std::string Utf8(const std::wstring& w);
