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

#include <atomic>
#include <cctype>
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

        for (char ch : input) {
            const uint8_t c = static_cast<uint8_t>(ch);
            switch (state_) {
            case State::Text:
                if (c == 0x1B) {
                    flushText();
                    state_ = State::Escape;
                    seq_.clear();
                } else {
                    currentText.push_back(ch);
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
    State state_ = State::Text;
    std::string seq_;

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
        SetEnvironmentVariableW(L"TERM", L"xterm-256color");
        SetEnvironmentVariableW(L"COLORTERM", L"truecolor");
        SetEnvironmentVariableW(L"CLICOLOR_FORCE", L"1");
        SetEnvironmentVariableW(L"FORCE_COLOR", L"1");
    }

    ~TerminalSession() {
        terminateRunning();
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

    void terminateRunning() {
        HANDLE proc = nullptr;
        {
            std::lock_guard<std::mutex> lock(procMutex_);
            proc = processHandle_;
        }
        if (proc) {
            TerminateProcess(proc, 1);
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

    std::mutex procMutex_;
    HANDLE processHandle_ = nullptr;
    std::thread worker_;

    void pushOutput(const std::string& text, const glm::vec4& color) {
        std::lock_guard<std::mutex> lock(mutex_);
        pendingSegments_.push_back({ text, color });
    }

    void startExternalProcess(const std::string& cmd) {
        if (worker_.joinable()) worker_.join();
        ansi_.reset();
        running_ = true;

        const std::string baseCmd = extractBaseCommand(cmd);
        const std::wstring wCwd = cwd_.wstring();
        const std::wstring wCmd = utf8ToWide("cmd.exe /c " + cmd);

        worker_ = std::thread([this, wCmd, wCwd, baseCmd]() {
            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;

            HANDLE readPipe = nullptr;
            HANDLE writePipe = nullptr;
            if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
                pushOutput("Failed to create process pipe.\n", hexColor(0xFF5555));
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                justFinished_ = true;
                return;
            }
            SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = writePipe;
            si.hStdError = writePipe;
            si.hStdInput = nullptr;

            PROCESS_INFORMATION pi{};
            std::wstring cmdMutable = wCmd;
            BOOL ok = CreateProcessW(
                nullptr,
                cmdMutable.data(),
                nullptr,
                nullptr,
                TRUE,
                CREATE_NO_WINDOW,
                nullptr,
                wCwd.c_str(),
                &si,
                &pi
            );

            CloseHandle(writePipe);

            if (!ok) {
                CloseHandle(readPipe);
                pushOutput("Failed to start command.\n", hexColor(0xFF5555));
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                justFinished_ = true;
                return;
            }

            {
                std::lock_guard<std::mutex> lock(procMutex_);
                processHandle_ = pi.hProcess;
            }

            char buffer[4096];
            DWORD bytesRead = 0;
            std::string pendingLine;
            while (ReadFile(readPipe, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
                pendingLine.append(buffer, bytesRead);
                size_t nlPos = std::string::npos;
                while ((nlPos = pendingLine.find('\n')) != std::string::npos) {
                    std::string line = pendingLine.substr(0, nlPos + 1);
                    pendingLine.erase(0, nlPos + 1);
                    std::string utf8Line = normalizeToUtf8(line);
                    const bool hasAnsi = (utf8Line.find('\x1B') != std::string::npos);
                    auto segs = hasAnsi ? ansi_.feed(utf8Line) : colorizeCommandLine(baseCmd, utf8Line);
                    if (!segs.empty()) {
                        std::lock_guard<std::mutex> lock(mutex_);
                        pendingSegments_.insert(pendingSegments_.end(), segs.begin(), segs.end());
                    }
                }
            }
            if (!pendingLine.empty()) {
                std::string utf8Line = normalizeToUtf8(pendingLine);
                const bool hasAnsi = (utf8Line.find('\x1B') != std::string::npos);
                auto segs = hasAnsi ? ansi_.feed(utf8Line) : colorizeCommandLine(baseCmd, utf8Line);
                if (!segs.empty()) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    pendingSegments_.insert(pendingSegments_.end(), segs.begin(), segs.end());
                }
            }

            WaitForSingleObject(pi.hProcess, INFINITE);
            {
                std::lock_guard<std::mutex> lock(procMutex_);
                processHandle_ = nullptr;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            CloseHandle(readPipe);

            {
                std::lock_guard<std::mutex> lock(mutex_);
                running_ = false;
                justFinished_ = true;
            }
        });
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

    static std::vector<ColoredSegment> colorizeCommandLine(const std::string& baseCmd, const std::string& line) {
        // Common error patterns across cmd.exe / Windows tools
        if (line.find("не является внутренней или внешней") != std::string::npos ||
            line.find("is not recognized as an internal or external") != std::string::npos ||
            line.find("Не удается найти") != std::string::npos ||
            line.find("The system cannot find") != std::string::npos ||
            line.find("Отказано в доступе") != std::string::npos ||
            line.find("Access is denied") != std::string::npos ||
            line.find("ERROR:") != std::string::npos ||
            line.find("Ошибка") != std::string::npos) {
            return { { line, hexColor(0xFF5555) } };
        }

        if (baseCmd == "dir") {
            const size_t dirPos = line.find("<DIR>");
            if (dirPos != std::string::npos) {
                std::vector<ColoredSegment> segs;
                segs.push_back({ line.substr(0, dirPos), hexColor(0xBD93F9) });
                segs.push_back({ "<DIR>", hexColor(0xFF79C6) });
                segs.push_back({ line.substr(dirPos + 5), hexColor(0x8BE9FD) });
                return segs;
            }
            if (line.find("Содержимое папки") != std::string::npos ||
                line.find("Directory of") != std::string::npos ||
                line.find("файлов") != std::string::npos ||
                line.find("папок") != std::string::npos ||
                line.find("File(s)") != std::string::npos ||
                line.find("Dir(s)") != std::string::npos) {
                return { { line, hexColor(0xF1FA8C) } };
            }
        } else if (baseCmd == "ping") {
            if (line.find("Reply from") != std::string::npos || line.find("Ответ от") != std::string::npos) {
                return { { line, hexColor(0x50FA7B) } };
            }
            if (line.find("timed out") != std::string::npos ||
                line.find("Превышен интервал") != std::string::npos ||
                line.find("100% потерь") != std::string::npos ||
                line.find("100% loss") != std::string::npos) {
                return { { line, hexColor(0xFF5555) } };
            }
            if (line.find("Статистика") != std::string::npos || line.find("Ping statistics") != std::string::npos ||
                line.find("Приблизительное время") != std::string::npos || line.find("Approximate round trip") != std::string::npos) {
                return { { line, hexColor(0xF1FA8C) } };
            }
        } else if (baseCmd == "ipconfig" || baseCmd == "systeminfo") {
            const size_t colonPos = line.find(':');
            if (colonPos != std::string::npos) {
                if (colonPos + 1 >= line.size() || line[colonPos + 1] == '\r' || line[colonPos + 1] == '\n') {
                    return { { line, hexColor(0x8BE9FD) } };
                }
                std::vector<ColoredSegment> segs;
                segs.push_back({ line.substr(0, colonPos), hexColor(0xBD93F9) });
                segs.push_back({ ":", hexColor(0xFF79C6) });
                segs.push_back({ line.substr(colonPos + 1), hexColor(0x50FA7B) });
                return segs;
            }
        } else if (baseCmd == "tree") {
            return { { line, hexColor(0x8BE9FD) } };
        }

        return { { line, hexColor(0xFFFFFF) } };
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
