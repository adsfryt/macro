#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ShellLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "Shell / PowerShell / CMake"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".sh", ".bash", ".zsh", ".bashrc", ".zshrc", ".profile",
            ".ps1", ".psm1", ".psd1", ".cmake"
        };
        return kExts.count(extLower) > 0;
    }

    bool supportsFile(const std::filesystem::path& filePath) const override {
        const std::string fname = LangUtils::toLowerAscii(filePath.filename().string());
        if (fname == "cmakelists.txt") return true;
        return supportsExtension(LangUtils::toLowerAscii(filePath.extension().string()));
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        const glm::vec4 colKeyword = hexColor(0xFF79C6);
        const glm::vec4 colBuiltin = hexColor(0x50FA7B);
        const glm::vec4 colVar = hexColor(0xBD93F9);
        const glm::vec4 colFlag = hexColor(0xFFB86C);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colComment = hexColor(0x6272A4);

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;

            while (i < n) {
                const char32_t c = line[i];

                if (c == U'#') {
                    LangUtils::fillRange(colors, i, n, colComment);
                    break;
                }

                if (c == U'"' || c == U'\'') {
                    const char32_t q = c;
                    const size_t start = i++;
                    while (i < n) {
                        if (q == U'"' && line[i] == U'\\' && i + 1 < n) { i += 2; continue; }
                        if (line[i] == q) { ++i; break; }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    continue;
                }

                // $VAR or ${VAR}
                if (c == U'$') {
                    const size_t start = i++;
                    if (i < n && line[i] == U'{') {
                        while (i < n && line[i] != U'}') ++i;
                        if (i < n) ++i;
                    } else {
                        while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U':')) ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colVar);
                    continue;
                }

                // -flag / --option
                if (c == U'-' && (i == 0 || line[i - 1] == U' ' || line[i - 1] == U'\t') &&
                    i + 1 < n && (LangUtils::isIdentStart(line[i + 1]) || line[i + 1] == U'-')) {
                    const size_t start = i++;
                    while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'-')) ++i;
                    LangUtils::fillRange(colors, start, i, colFlag);
                    continue;
                }

                if (LangUtils::isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'-')) ++i;
                    const std::string ident = LangUtils::toLowerAscii(LangUtils::toAscii(line.substr(start, i - start)));

                    glm::vec4 col = defaultColor;
                    if (keywords().count(ident)) col = colKeyword;
                    else if (builtins().count(ident) || (i < n && line[i] == U'(')) col = colBuiltin;
                    else if (LangUtils::isAllUpperMacro(LangUtils::toAscii(line.substr(start, i - start)))) col = colVar;

                    LangUtils::fillRange(colors, start, i, col);
                    continue;
                }

                ++i;
            }
        }
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& /*allLines*/, size_t /*row*/) const override {
        bool inStr = false;
        bool inComment = false;
        char32_t q = 0;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inStr) {
                if (q == U'"' && line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (line[j] == q) inStr = false;
                continue;
            }
            if (line[j] == U'#') { inComment = true; break; }
            if (line[j] == U'"' || line[j] == U'\'') { inStr = true; q = line[j]; }
        }
        return LangUtils::simpleBracketQuotePair(ch, line, col, inComment || inStr, true);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col], false, true);
    }

    CommentStyle commentStyle() const override { return { "#", "", "" }; }
    bool supportsAutoIndent() const override { return true; }
    bool shouldIncreaseIndent(const std::u32string& before) const override {
        return LangUtils::endsWithBraceOrParen(before);
    }
    bool isBetweenIndentPair(const std::u32string& before, const std::u32string& after) const override {
        return LangUtils::isBetweenBraces(before, after);
    }

private:
    static const std::unordered_set<std::string>& keywords() {
        static const std::unordered_set<std::string> k = {
            // Bash / POSIX
            "if", "then", "else", "elif", "fi", "for", "in", "do", "done",
            "while", "until", "case", "esac", "function", "return", "local", "export",
            // PowerShell
            "foreach", "switch", "break", "continue", "param", "try", "catch", "finally",
            "throw", "filter", "begin", "process", "end",
            // CMake
            "endif", "endforeach", "endwhile", "endfunction", "endmacro", "macro"
        };
        return k;
    }

    static const std::unordered_set<std::string>& builtins() {
        static const std::unordered_set<std::string> k = {
            "echo", "printf", "cd", "pwd", "ls", "mkdir", "rm", "cp", "mv", "grep", "sed", "awk",
            "write-host", "write-output", "get-childitem", "set-location", "invoke-webrequest",
            "cmake_minimum_required", "project", "add_executable", "add_library",
            "target_link_libraries", "target_include_directories", "set", "option", "message", "find_package"
        };
        return k;
    }
};
