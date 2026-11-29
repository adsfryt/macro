#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef APIENTRY
#undef APIENTRY
#endif
#include <windows.h>

#include <glm/glm.hpp>
#include "core/FontAtlas.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

struct ColoredSegment {
    std::string text;
    glm::vec4 color = hexColor(0xFFFFFF);
};

class AnsiParser {
public:
    explicit AnsiParser(const glm::vec4& defaultColor = hexColor(0xFFFFFF))
        : defaultColor_(defaultColor), currentColor_(defaultColor) {}

    void reset() {
        currentColor_ = defaultColor_;
        bold_ = false;
        state_ = State::Text;
        seq_.clear();
        currentCol_ = 0;
    }

    std::vector<ColoredSegment> feed(std::string_view input) {
        std::vector<ColoredSegment> out;
        std::string currentText;

        auto flushText = [&]() {
            if (!currentText.empty()) {
                out.push_back({ std::move(currentText), currentColor_ });
                currentText.clear();
            }
        };

        auto emitSpaces = [&](int count) {
            if (count <= 0) return;
            const int capped = std::min(count, 256);
            currentText.append(static_cast<size_t>(capped), ' ');
            currentCol_ += capped;
        };

        for (char ch : input) {
            const uint8_t c = static_cast<uint8_t>(ch);
            switch (state_) {
            case State::Text:
                if (c == 0x1B) {
                    flushText();
                    state_ = State::Escape;
                    seq_.clear();
                } else if (c == '\r') {
                    currentCol_ = 0;
                } else if (c == '\n') {
                    currentText.push_back('\n');
                    currentCol_ = 0;
                } else if (c == '\t') {
                    const int spaces = 8 - (currentCol_ % 8);
                    emitSpaces(spaces);
                } else {
                    currentText.push_back(ch);
                    if ((c & 0xC0) != 0x80) {
                        ++currentCol_;
                    }
                }
                break;

            case State::Escape:
                if (ch == '[') {
                    state_ = State::Csi;
                    seq_.clear();
                } else if (ch == ']') {
                    state_ = State::Osc;
                    seq_.clear();
                } else {
                    state_ = State::Text;
                }
                break;

            case State::Csi:
                if (c >= 0x40 && c <= 0x7E) {
                    if (ch == 'm') {
                        applySgr(seq_);
                    } else if (ch == 'C') {
                        const int n = parseFirstParam(seq_, 1);
                        emitSpaces(n);
                    } else if (ch == 'G') {
                        const int col1 = parseFirstParam(seq_, 1);
                        if (col1 - 1 > currentCol_) {
                            emitSpaces((col1 - 1) - currentCol_);
                        }
                    }
                    state_ = State::Text;
                    seq_.clear();
                } else {
                    seq_.push_back(ch);
                    if (seq_.size() > 128) {
                        state_ = State::Text;
                        seq_.clear();
                    }
                }
                break;

            case State::Osc:
                if (c == 0x07) {
                    state_ = State::Text;
                    seq_.clear();
                } else if (c == 0x1B) {
                    state_ = State::OscEsc;
                }
                break;

            case State::OscEsc:
                state_ = (ch == '\\') ? State::Text : State::Osc;
                break;
            }
        }

        flushText();
        return out;
    }

private:
    enum class State { Text, Escape, Csi, Osc, OscEsc };

    glm::vec4 defaultColor_;
    glm::vec4 currentColor_;
    bool bold_ = false;
    int currentCol_ = 0;
    State state_ = State::Text;
    std::string seq_;

    static int parseFirstParam(const std::string& seq, int defVal) {
        if (seq.empty()) return defVal;
        int val = 0;
        bool hasDigit = false;
        for (char c : seq) {
            if (c >= '0' && c <= '9') {
                val = val * 10 + (c - '0');
                hasDigit = true;
            } else {
                break;
            }
        }
        return hasDigit ? val : defVal;
    }

    static glm::vec4 standardColor(int idx, bool bright) {
        static constexpr uint32_t kNormal[8] = {
            0x282A36, 0xFF5555, 0x50FA7B, 0xF1FA8C,
            0x6272A4, 0xFF79C6, 0x8BE9FD, 0xF8F8F2
        };
        static constexpr uint32_t kBright[8] = {
            0x6272A4, 0xFF6E6E, 0x69FF94, 0xFFFFA5,
            0x8BE9FD, 0xFF92DF, 0xA4FFFF, 0xFFFFFF
        };
        const int i = std::clamp(idx, 0, 7);
        return hexColor(bright ? kBright[i] : kNormal[i]);
    }

    static glm::vec4 color256(int n) {
        if (n < 8) return standardColor(n, false);
        if (n < 16) return standardColor(n - 8, true);
        if (n < 232) {
            const int v = n - 16;
            const int r = (v / 36) % 6;
            const int g = (v / 6) % 6;
            const int b = v % 6;
            auto toFloat = [](int c) { return c == 0 ? 0.0f : (55.0f + 40.0f * c) / 255.0f; };
            return glm::vec4(toFloat(r), toFloat(g), toFloat(b), 1.0f);
        }
        const float gray = (8.0f + 10.0f * static_cast<float>(n - 232)) / 255.0f;
        return glm::vec4(gray, gray, gray, 1.0f);
    }

    void applySgr(const std::string& paramsStr) {
        std::vector<int> params;
        if (paramsStr.empty()) {
            params.push_back(0);
        } else {
            std::stringstream ss(paramsStr);
            std::string item;
            while (std::getline(ss, item, ';')) {
                try {
                    params.push_back(item.empty() ? 0 : std::stoi(item));
                } catch (...) {
                    params.push_back(0);
                }
            }
        }

        for (size_t i = 0; i < params.size(); ++i) {
            const int p = params[i];
            if (p == 0) {
                bold_ = false;
                currentColor_ = defaultColor_;
            } else if (p == 1) {
                bold_ = true;
            } else if (p == 22) {
                bold_ = false;
            } else if (p >= 30 && p <= 37) {
                currentColor_ = standardColor(p - 30, bold_);
            } else if (p == 39) {
                currentColor_ = defaultColor_;
            } else if (p >= 90 && p <= 97) {
                currentColor_ = standardColor(p - 90, true);
            } else if (p == 38 && i + 1 < params.size()) {
                if (params[i + 1] == 5 && i + 2 < params.size()) {
                    currentColor_ = color256(params[i + 2]);
                    i += 2;
                } else if (params[i + 1] == 2 && i + 4 < params.size()) {
                    currentColor_ = glm::vec4(
                        std::clamp(params[i + 2], 0, 255) / 255.0f,
                        std::clamp(params[i + 3], 0, 255) / 255.0f,
                        std::clamp(params[i + 4], 0, 255) / 255.0f,
                        1.0f
                    );
                    i += 4;
                }
            }
        }
    }
};

class TerminalSession {
public:
    enum class ActionResult {
        None,
        ClearScreen,
        OpenEditor
    };

    TerminalSession() {
        cwd_ = std::filesystem::current_path();
        refreshPathFromRegistry();
        SetEnvironmentVariableW(L"TERM", L"xterm-256color");
        SetEnvironmentVariableW(L"COLORTERM", L"truecolor");
        SetEnvironmentVariableW(L"CLICOLOR_FORCE", L"1");
        SetEnvironmentVariableW(L"FORCE_COLOR", L"1");
        SetEnvironmentVariableW(L"WSL_UTF8", L"1");
    }

    ~TerminalSession() {
        forceTerminateRunning();
        if (worker_.joinable()) worker_.join();
    }

    const std::filesystem::path& cwd() const { return cwd_; }
    bool isRunning() const { return running_.load(); }
    const std::filesystem::path& pendingEditorFile() const { return pendingEditorFile_; }

    ActionResult executeCommand(const std::string& rawCmd) {
        const std::string cmd = trim(rawCmd);
        if (cmd.empty()) {
            return ActionResult::None;
        }

        if (iequals(cmd, "cls") || iequals(cmd, "clear")) {
            return ActionResult::ClearScreen;
        }

        if (startsWithCommand(cmd, "macro")) {
            std::string arg = trim(cmd.substr(5));
            arg = unquote(arg);
            if (arg.empty()) {
                pushOutput("Usage: macro <file_path>\n", hexColor(0xFF5555));
                return ActionResult::None;
            }
            std::filesystem::path target = TextEncoding::utf8ToPath(arg);
            if (target.is_relative()) {
                target = cwd_ / target;
            }
            pendingEditorFile_ = target.lexically_normal();
            return ActionResult::OpenEditor;
        }

        if (iequals(cmd, "cd") || startsWithCommand(cmd, "cd")) {
            std::string arg = trim(cmd.substr(2));
            if (arg.size() >= 2 && (arg[0] == '/' || arg[0] == '-') &&
                (arg[1] == 'd' || arg[1] == 'D')) {
                arg = trim(arg.substr(2));
            }
            arg = unquote(arg);
            if (arg.empty()) {
                pushOutput(TextEncoding::pathToUtf8(cwd_) + "\n", hexColor(0xFFFFFF));
            } else {
                std::error_code ec;
                std::filesystem::path next = TextEncoding::utf8ToPath(arg);
                if (next.is_relative()) next = cwd_ / next;
                next = std::filesystem::weakly_canonical(next, ec);
                if (!ec && std::filesystem::is_directory(next, ec)) {
                    cwd_ = next;
                } else {
                    pushOutput("The system cannot find the path specified: " + arg + "\n", hexColor(0xFF5555));
                }
            }
            return ActionResult::None;
        }

        if (cmd.size() == 2 && std::isalpha(static_cast<unsigned char>(cmd[0])) && cmd[1] == ':') {
            std::error_code ec;
            std::filesystem::path drivePath(cmd + "\\");
            if (std::filesystem::is_directory(drivePath, ec)) {
                cwd_ = drivePath;
            } else {
                pushOutput("Drive not ready: " + cmd + "\n", hexColor(0xFF5555));
            }
            return ActionResult::None;
        }

        startExternalProcess(cmd);
        return ActionResult::None;
    }

    void sendInput(const std::string& utf8Text) {
        std::lock_guard<std::mutex> lock(procMutex_);
        if (ptyInWrite_ && !utf8Text.empty()) {
            DWORD written = 0;
            WriteFile(ptyInWrite_, utf8Text.data(), static_cast<DWORD>(utf8Text.size()), &written, nullptr);
        }
    }

    void resizePty(short cols, short rows) {
        std::lock_guard<std::mutex> lock(procMutex_);
        ptyCols_ = std::max<short>(20, cols);
        ptyRows_ = std::max<short>(5, rows);
        if (hPC_) {
            ResizePseudoConsole(hPC_, { ptyCols_, ptyRows_ });
        }
    }

    bool pollOutput(std::vector<ColoredSegment>& outSegments, bool& outJustFinished) {
        std::lock_guard<std::mutex> lock(mutex_);
        outJustFinished = justFinished_;
        justFinished_ = false;
        if (pendingSegments_.empty()) {
            return outJustFinished;
        }
        outSegments.swap(pendingSegments_);
        return true;
    }

    void sendCtrlC() {
        const auto now = std::chrono::steady_clock::now();
        const bool doubleTap = (now - lastCtrlCTime_) < std::chrono::milliseconds(1200);
        lastCtrlCTime_ = now;

        if (!interactiveShell_ || doubleTap) {
            pushOutput("^C\n", hexColor(0xFF5555));
            forceTerminateRunning();
            return;
        }

        std::lock_guard<std::mutex> lock(procMutex_);
        if (ptyInWrite_) {
            const char etx = '\x03';
            DWORD written = 0;
            WriteFile(ptyInWrite_, &etx, 1, &written, nullptr);
        }
    }

    void forceTerminateRunning() {
        HANDLE job = nullptr;
        HANDLE proc = nullptr;
        HPCON hpc = nullptr;
        HANDLE inW = nullptr;
        {
            std::lock_guard<std::mutex> lock(procMutex_);
            job = jobHandle_;
            proc = processHandle_;
            hpc = hPC_;
            inW = ptyInWrite_;
            ptyInWrite_ = nullptr;
        }
        if (inW) CloseHandle(inW);
        if (job) TerminateJobObject(job, 1);
        if (proc) TerminateProcess(proc, 1);
        if (hpc) ClosePseudoConsole(hpc);
        {
            std::lock_guard<std::mutex> lock(procMutex_);
            if (hPC_ == hpc) hPC_ = nullptr;
        }
    }

private:
    std::filesystem::path cwd_;
    std::filesystem::path pendingEditorFile_;
    AnsiParser ansi_;

    std::mutex mutex_;
    std::vector<ColoredSegment> pendingSegments_;
    std::atomic<bool> running_{ false };
    bool justFinished_ = false;
    bool interactiveShell_ = false;
    std::chrono::steady_clock::time_point lastCtrlCTime_{};

    std::mutex procMutex_;
    HANDLE processHandle_ = nullptr;
    HANDLE jobHandle_ = nullptr;
    HANDLE ptyInWrite_ = nullptr;
    HPCON hPC_ = nullptr;
    short ptyCols_ = 120;
    short ptyRows_ = 30;
    std::thread worker_;

    void pushOutput(const std::string& text, const glm::vec4& color) {
        std::lock_guard<std::mutex> lock(mutex_);
        pendingSegments_.push_back({ text, color });
    }

    static std::wstring readRegPathValue(HKEY root, const wchar_t* subKey) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return {};
        DWORD type = 0;
        DWORD bytes = 0;
        RegQueryValueExW(hKey, L"Path", nullptr, &type, nullptr, &bytes);
        if (bytes == 0) {
            RegCloseKey(hKey);
            return {};
        }
        std::wstring raw(bytes / sizeof(wchar_t), L'\0');
        if (RegQueryValueExW(hKey, L"Path", nullptr, &type, reinterpret_cast<LPBYTE>(raw.data()), &bytes) != ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return {};
        }
        RegCloseKey(hKey);
        while (!raw.empty() && raw.back() == L'\0') raw.pop_back();

        DWORD expLen = ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0);
        if (expLen == 0) return raw;
        std::wstring expanded(expLen, L'\0');
        ExpandEnvironmentStringsW(raw.c_str(), expanded.data(), expLen);
        while (!expanded.empty() && expanded.back() == L'\0') expanded.pop_back();
        return expanded;
    }

    static void refreshPathFromRegistry() {
        const std::wstring sysPath = readRegPathValue(
            HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment");
        const std::wstring usrPath = readRegPathValue(HKEY_CURRENT_USER, L"Environment");

        DWORD curLen = GetEnvironmentVariableW(L"PATH", nullptr, 0);
        std::wstring curPath(curLen, L'\0');
        if (curLen > 0) {
            GetEnvironmentVariableW(L"PATH", curPath.data(), curLen);
            while (!curPath.empty() && curPath.back() == L'\0') curPath.pop_back();
        }

        std::wstring combined = sysPath;
        if (!usrPath.empty()) {
            if (!combined.empty() && combined.back() != L';') combined.push_back(L';');
            combined += usrPath;
        }
        if (!curPath.empty()) {
            if (!combined.empty() && combined.back() != L';') combined.push_back(L';');
            combined += curPath;
        }
        if (!combined.empty()) {
            SetEnvironmentVariableW(L"PATH", combined.c_str());
        }
    }

    static bool parseWslUncPath(const std::filesystem::path& p, std::string& outDistro, std::string& outLinuxPath) {
        std::string s = TextEncoding::pathToUtf8(p);
        for (char& c : s) {
            if (c == '/') c = '\\';
        }
        const std::string lower = [&]() {
            std::string r = s;
            for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return r;
        }();

        size_t prefixLen = 0;
        if (lower.rfind("\\\\wsl.localhost\\", 0) == 0) prefixLen = 16;
        else if (lower.rfind("\\\\wsl$\\", 0) == 0) prefixLen = 7;
        else return false;

        const size_t distroEnd = s.find('\\', prefixLen);
        if (distroEnd == std::string::npos) {
            outDistro = s.substr(prefixLen);
            outLinuxPath = "/";
        } else {
            outDistro = s.substr(prefixLen, distroEnd - prefixLen);
            outLinuxPath = s.substr(distroEnd);
            for (char& c : outLinuxPath) {
                if (c == '\\') c = '/';
            }
            if (outLinuxPath.empty()) outLinuxPath = "/";
        }
        return !outDistro.empty();
    }

    void startExternalProcess(const std::string& cmd) {
        if (running_.load()) {
            forceTerminateRunning();
        }
        if (worker_.joinable()) worker_.join();
        ansi_.reset();
        running_ = true;

        const std::string baseCmd = extractBaseCommand(cmd);
        interactiveShell_ = (baseCmd == "wsl" || baseCmd == "bash" || baseCmd == "sh" ||
                             baseCmd == "powershell" || baseCmd == "pwsh" ||
                             baseCmd == "cmd" || baseCmd == "python" || baseCmd == "node") &&
                            (trim(cmd).size() == baseCmd.size());

        std::string wslDistro, wslLinuxPath;
        const bool isWslCwd = parseWslUncPath(cwd_, wslDistro, wslLinuxPath);
        const std::string cwdUtf8 = TextEncoding::pathToUtf8(cwd_);
        const bool isOtherUnc = !isWslCwd && cwdUtf8.size() >= 2 &&
                                ((cwdUtf8[0] == '\\' && cwdUtf8[1] == '\\') || (cwdUtf8[0] == '/' && cwdUtf8[1] == '/'));

        std::wstring wCwd = cwd_.wstring();
        std::wstring wCmd;

        if (isWslCwd) {
            wCwd = std::filesystem::temp_directory_path().wstring();
            if (baseCmd == "wsl") {
                wCmd = utf8ToWide(cmd);
            } else {
                const std::string distroArg = (wslDistro.find(' ') != std::string::npos)
                    ? ("\"" + wslDistro + "\"") : wslDistro;
                const std::string cdArg = (wslLinuxPath.find(' ') != std::string::npos)
                    ? ("\"" + wslLinuxPath + "\"") : wslLinuxPath;
                wCmd = utf8ToWide("wsl.exe -d " + distroArg + " --cd " + cdArg + " -- bash -lc \"" + escapeDoubleQuotes(cmd) + "\"");
            }
        } else if (isOtherUnc) {
            wCwd = std::filesystem::temp_directory_path().wstring();
            wCmd = utf8ToWide("cmd.exe /c pushd \"" + cwdUtf8 + "\" && " + cmd + " & popd");
        } else {
            wCmd = (baseCmd == "wsl")
                ? utf8ToWide(cmd)
                : utf8ToWide("cmd.exe /c " + cmd);
        }

        worker_ = std::thread([this, wCmd, wCwd, baseCmd]() {
            HANDLE ptyInRead = nullptr, ptyInWrite = nullptr;
            HANDLE ptyOutRead = nullptr, ptyOutWrite = nullptr;
            if (!CreatePipe(&ptyInRead, &ptyInWrite, nullptr, 0) ||
                !CreatePipe(&ptyOutRead, &ptyOutWrite, nullptr, 0)) {
                if (ptyInRead) CloseHandle(ptyInRead);
                if (ptyInWrite) CloseHandle(ptyInWrite);
                if (ptyOutRead) CloseHandle(ptyOutRead);
                if (ptyOutWrite) CloseHandle(ptyOutWrite);
                pushOutput("Failed to create terminal pipes.\n", hexColor(0xFF5555));
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                justFinished_ = true;
                return;
            }

            HPCON hPC = nullptr;
            COORD size{ ptyCols_, ptyRows_ };
            HRESULT hr = CreatePseudoConsole(size, ptyInRead, ptyOutWrite, 0, &hPC);
            CloseHandle(ptyInRead);
            CloseHandle(ptyOutWrite);

            if (FAILED(hr) || !hPC) {
                CloseHandle(ptyInWrite);
                CloseHandle(ptyOutRead);
                pushOutput("Failed to create Windows ConPTY.\n", hexColor(0xFF5555));
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                justFinished_ = true;
                return;
            }

            SIZE_T attrSize = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
            std::vector<uint8_t> attrBuf(attrSize);
            LPPROC_THREAD_ATTRIBUTE_LIST attrList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
            InitializeProcThreadAttributeList(attrList, 1, 0, &attrSize);
            UpdateProcThreadAttribute(attrList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hPC, sizeof(HPCON), nullptr, nullptr);

            STARTUPINFOEXW siEx{};
            siEx.StartupInfo.cb = sizeof(STARTUPINFOEXW);
            siEx.lpAttributeList = attrList;

            HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
            if (hJob) {
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
                jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
            }

            PROCESS_INFORMATION pi{};
            std::wstring cmdMutable = wCmd;
            BOOL ok = CreateProcessW(
                nullptr,
                cmdMutable.data(),
                nullptr,
                nullptr,
                FALSE,
                EXTENDED_STARTUPINFO_PRESENT,
                nullptr,
                wCwd.c_str(),
                &siEx.StartupInfo,
                &pi
            );

            DeleteProcThreadAttributeList(attrList);

            if (!ok) {
                ClosePseudoConsole(hPC);
                CloseHandle(ptyInWrite);
                CloseHandle(ptyOutRead);
                if (hJob) CloseHandle(hJob);
                pushOutput("Failed to start command.\n", hexColor(0xFF5555));
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                justFinished_ = true;
                return;
            }

            if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                processHandle_ = pi.hProcess;
                jobHandle_ = hJob;
                ptyInWrite_ = ptyInWrite;
                hPC_ = hPC;
            }

            // Close ConPTY when process exits so ReadFile hits EOF cleanly
            std::thread exitWatcher([this, hProc = pi.hProcess]() {
                WaitForSingleObject(hProc, INFINITE);
                HPCON ptyToClose = nullptr;
                {
                    std::lock_guard<std::mutex> lock(procMutex_);
                    ptyToClose = hPC_;
                    hPC_ = nullptr;
                }
                if (ptyToClose) ClosePseudoConsole(ptyToClose);
            });

            char buffer[4096];
            DWORD bytesRead = 0;
            while (ReadFile(ptyOutRead, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
                std::string chunk(buffer, bytesRead);
                std::string utf8 = normalizeToUtf8(chunk);
                auto segs = ansi_.feed(utf8);
                if (!segs.empty()) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    pendingSegments_.insert(pendingSegments_.end(), segs.begin(), segs.end());
                }
            }

            exitWatcher.join();

            HANDLE inToClose = nullptr;
            {
                std::lock_guard<std::mutex> lock(procMutex_);
                inToClose = ptyInWrite_;
                ptyInWrite_ = nullptr;
                processHandle_ = nullptr;
                jobHandle_ = nullptr;
                hPC_ = nullptr;
            }
            if (inToClose) CloseHandle(inToClose);
            if (hJob) CloseHandle(hJob);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            CloseHandle(ptyOutRead);

            {
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                interactiveShell_ = false;
                justFinished_ = true;
            }
        });
    }

    static std::string escapeDoubleQuotes(std::string_view s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    }

    static std::string extractBaseCommand(std::string_view cmd) {
        size_t i = 0;
        while (i < cmd.size() && std::isspace(static_cast<unsigned char>(cmd[i]))) ++i;
        size_t start = i;
        while (i < cmd.size() && !std::isspace(static_cast<unsigned char>(cmd[i]))) ++i;
        std::string out(cmd.substr(start, i - start));
        for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }

    static bool isValidUtf8(std::string_view s) {
        size_t i = 0;
        const size_t n = s.size();
        while (i < n) {
            const uint8_t c = static_cast<uint8_t>(s[i]);
            size_t extra = 0;
            if (c < 0x80) {
                extra = 0;
            } else if ((c & 0xE0) == 0xC0) {
                if ((c & 0x1E) == 0) return false;
                extra = 1;
            } else if ((c & 0xF0) == 0xE0) {
                extra = 2;
            } else if ((c & 0xF8) == 0xF0 && c <= 0xF4) {
                extra = 3;
            } else {
                return false;
            }
            if (i + extra >= n) return false;
            for (size_t j = 1; j <= extra; ++j) {
                if ((static_cast<uint8_t>(s[i + j]) & 0xC0) != 0x80) return false;
            }
            i += 1 + extra;
        }
        return true;
    }

    static std::string normalizeToUtf8(std::string_view raw) {
        if (raw.empty() || isValidUtf8(raw)) {
            return std::string(raw);
        }
        const int wLen = MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
        if (wLen <= 0) return std::string(raw);
        std::wstring wide(static_cast<size_t>(wLen), L'\0');
        MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wLen);

        const int uLen = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wLen, nullptr, 0, nullptr, nullptr);
        if (uLen <= 0) return std::string(raw);
        std::string utf8(static_cast<size_t>(uLen), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), wLen, utf8.data(), uLen, nullptr, nullptr);
        return utf8;
    }

    static std::wstring utf8ToWide(const std::string& utf8) {
        if (utf8.empty()) return {};
        int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        std::wstring out(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
        return out;
    }

    static std::string trim(std::string s) {
        size_t start = 0;
        while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
        size_t end = s.size();
        while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
        return s.substr(start, end - start);
    }

    static std::string unquote(const std::string& s) {
        if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
            return s.substr(1, s.size() - 2);
        }
        return s;
    }

    static bool iequals(std::string_view a, std::string_view b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(a[i])) !=
                std::tolower(static_cast<unsigned char>(b[i]))) {
                return false;
            }
        }
        return true;
    }

    static bool startsWithCommand(std::string_view cmd, std::string_view prefix) {
        if (cmd.size() < prefix.size()) return false;
        if (!iequals(cmd.substr(0, prefix.size()), prefix)) return false;
        return cmd.size() == prefix.size() || std::isspace(static_cast<unsigned char>(cmd[prefix.size()]));
    }
};
