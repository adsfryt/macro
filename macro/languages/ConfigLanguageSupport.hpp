#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ConfigLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "YAML / TOML"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".yml", ".yaml", ".toml", ".ini", ".cfg", ".conf"
        };
        return kExts.count(extLower) > 0;
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        const glm::vec4 colKey = hexColor(0x8BE9FD);
        const glm::vec4 colSection = hexColor(0x50FA7B);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
        const glm::vec4 colKeyword = hexColor(0xFF79C6);
        const glm::vec4 colComment = hexColor(0x6272A4);

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;
            while (i < n && (line[i] == U' ' || line[i] == U'\t')) ++i;
            if (i >= n) continue;

            // TOML/INI [section]
            if (line[i] == U'[') {
                const size_t close = line.find(U']', i);
                if (close != std::u32string::npos) {
                    LangUtils::fillRange(colors, i, close + 1, colSection);
                    i = close + 1;
                }
            }

            // YAML list dash '- '
            if (i < n && line[i] == U'-' && (i + 1 >= n || line[i + 1] == U' ')) {
                colors[i++] = colKeyword;
                while (i < n && line[i] == U' ') ++i;
            }

            // Key before ':' or '='
            if (i < n && line[i] != U'#' && line[i] != U';') {
                size_t sep = std::u32string::npos;
                bool inQ = false;
                char32_t q = 0;
                for (size_t j = i; j < n; ++j) {
                    if (inQ) {
                        if (line[j] == q) inQ = false;
                        continue;
                    }
                    if (line[j] == U'"' || line[j] == U'\'') { inQ = true; q = line[j]; continue; }
                    if (line[j] == U'#') break;
                    if (line[j] == U'=' || (line[j] == U':' && (j + 1 >= n || line[j + 1] == U' '))) {
                        sep = j;
                        break;
                    }
                }
                if (sep != std::u32string::npos && sep > i) {
                    LangUtils::fillRange(colors, i, sep, colKey);
                    colors[sep] = colKeyword;
                    i = sep + 1;
                }
            }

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
                        if (line[i] == U'\\' && i + 1 < n) { i += 2; continue; }
                        if (line[i] == q) { ++i; break; }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    continue;
                }
                if (LangUtils::isDigit(c)) {
                    const size_t start = i;
                    while (i < n && (LangUtils::isDigit(line[i]) || line[i] == U'.' ||
                                     line[i] == U'_' || line[i] == U'-' || line[i] == U':')) {
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colNumber);
                    continue;
                }
                if (LangUtils::isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    const std::string w = LangUtils::toLowerAscii(LangUtils::toAscii(line.substr(start, i - start)));
                    if (w == "true" || w == "false" || w == "null" || w == "yes" || w == "no") {
                        LangUtils::fillRange(colors, start, i, colKeyword);
                    }
                    continue;
                }
                ++i;
            }
        }
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& /*allLines*/, size_t /*row*/) const override {
        bool inStrOrComment = false;
        bool inStr = false;
        char32_t q = 0;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inStr) { if (line[j] == q) inStr = false; continue; }
            if (line[j] == U'#') { inStrOrComment = true; break; }
            if (line[j] == U'"' || line[j] == U'\'') { inStr = true; q = line[j]; }
        }
        return LangUtils::simpleBracketQuotePair(ch, line, col, inStrOrComment || inStr, false);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col]);
    }

    CommentStyle commentStyle() const override { return { "#", "", "" }; }
};
