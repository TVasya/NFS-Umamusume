#include "Runner.h"

std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring ArgQuote(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    for (size_t i = 0;; ++i) {
        size_t bs = 0;
        while (i < a.size() && a[i] == L'\\') { ++i; ++bs; }
        if (i == a.size()) { out.append(bs * 2, L'\\'); break; }
        if (a[i] == L'"') { out.append(bs * 2 + 1, L'\\'); out += L'"'; }
        else { out.append(bs, L'\\'); out += a[i]; }
    }
    return out + L"\"";
}

Runner::~Runner() {
    Stop();
    if (thread_) WaitForSingleObject(thread_, 2000);
    Close();
}

void Runner::Close() {
    for (HANDLE* h : {&thread_, &proc_, &pipe_, &job_})
        if (*h) { CloseHandle(*h); *h = nullptr; }
}

bool Runner::Running() const { return reading_ != 0; }

bool Runner::Start(const std::wstring& cmd, const std::wstring& cwd, std::string* err) {
    if (Running()) { if (err) *err = "already running"; return false; }
    if (thread_) WaitForSingleObject(thread_, INFINITE);
    Close();
    { std::lock_guard<std::mutex> l(m_); lines_.clear(); }
    exitCode_ = 0;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { if (err) *err = "could not make a pipe"; return false; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    job_ = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &li, sizeof(li));
    STARTUPINFOW si = {sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;  // its own console, hidden: the workers it starts inherit it instead of opening one each
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {};
    std::wstring line = cmd;
    const BOOL ok = CreateProcessW(nullptr, &line[0], nullptr, nullptr, TRUE,
                                   CREATE_NEW_CONSOLE | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, nullptr,
                                   cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        if (err) *err = "could not start: " + Utf8(cmd) + " (error " + std::to_string(GetLastError()) + ")";
        Close();
        return false;
    }
    AssignProcessToJobObject(job_, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    proc_ = pi.hProcess;
    pipe_ = rd;
    reading_ = 1;
    thread_ = CreateThread(nullptr, 0, &Runner::ReadThread, this, 0, nullptr);
    return true;
}

DWORD WINAPI Runner::ReadThread(void* p) {
    Runner* r = static_cast<Runner*>(p);
    std::string part;
    char buf[8192];
    DWORD n = 0;
    while (ReadFile(r->pipe_, buf, sizeof buf, &n, nullptr) && n) {
        part.append(buf, n);
        size_t at;
        while ((at = part.find('\n')) != std::string::npos) {
            std::string l = part.substr(0, at);
            part.erase(0, at + 1);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            std::lock_guard<std::mutex> g(r->m_);
            r->lines_.push_back(std::move(l));
        }
    }
    if (!part.empty()) { std::lock_guard<std::mutex> g(r->m_); r->lines_.push_back(part); }
    WaitForSingleObject(r->proc_, 5000);
    DWORD code = 0;
    GetExitCodeProcess(r->proc_, &code);
    r->exitCode_ = int(code);
    InterlockedExchange(&r->reading_, 0);
    return 0;
}

bool Runner::Pop(std::string& line) {
    std::lock_guard<std::mutex> l(m_);
    if (lines_.empty()) return false;
    line = std::move(lines_.front());
    lines_.pop_front();
    return true;
}

void Runner::Stop() {
    if (job_) TerminateJobObject(job_, 1);
}
