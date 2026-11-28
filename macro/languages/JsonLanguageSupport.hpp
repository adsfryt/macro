#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class JsonLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "JSON"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = { ".json", ".jsonc" };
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
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
        const glm::vec4 colBoolNull = hexColor(0xFF79C6);
        const glm::vec4 colPunct = hexColor(0xFF79C6);
        const glm::vec4 colComment = hexColor(0x6272A4);

        bool inBlockComment = false;

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;

            while (i < n) {
                if (inBlockComment) {
                    const size_t start = i;
                    while (i < n) {
                        if (i + 1 < n && line[i] == U'*' && line[i + 1] == U'/') {
                            i += 2;
                            inBlockComment = false;
                            break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                const char32_t c = line[i];
                if (c == U'/' && i + 1 < n && line[i + 1] == U'/') {
                    LangUtils::fillRange(colors, i, n, colComment);
                    break;
                }
                if (c == U'/' && i + 1 < n && line[i + 1] == U'*') {
                    inBlockComment = true;
                    const size_t start = i;
                    i += 2;
                    while (i < n) {
                        if (i + 1 < n && line[i] == U'*' && line[i + 1] == U'/') {
                            i += 2;
                            inBlockComment = false;
                            break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                if (c == U'"') {
                    const size_t start = i++;
                    while (i < n) {
                        if (line[i] == U'\\' && i + 1 < n) { i += 2; continue; }
                        if (line[i] == U'"') { ++i; break; }
                        ++i;
                    }
                    size_t ws = i;
                    while (ws < n && (line[ws] == U' ' || line[ws] == U'\t')) ++ws;
                    const bool isKey = (ws < n && line[ws] == U':');
                    LangUtils::fillRange(colors, start, i, isKey ? colKey : colString);
                    continue;
                }

                if (LangUtils::isDigit(c) || (c == U'-' && i + 1 < n && LangUtils::isDigit(line[i + 1]))) {
                    const size_t start = i++;
                    while (i < n && (LangUtils::isDigit(line[i]) || line[i] == U'.' ||
                                     line[i] == U'e' || line[i] == U'E' || line[i] == U'+' || line[i] == U'-')) {
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colNumber);
                    continue;
                }

                if (LangUtils::isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    const std::string word = LangUtils::toAscii(line.substr(start, i - start));
                    if (word == "true" || word == "false" || word == "null") {
                        LangUtils::fillRange(colors, start, i, colBoolNull);
                    }
                    continue;
                }

                if (c == U'{' || c == U'}' || c == U'[' || c == U']' || c == U':' || c == U',') {
                    colors[i++] = colPunct;
                    continue;
                }

                ++i;
            }
        }
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& /*allLines*/, size_t /*row*/) const override {
        bool inStr = false;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inStr && line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
            if (line[j] == U'"') inStr = !inStr;
        }
        return LangUtils::simpleBracketQuotePair(ch, line, col, inStr, false);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col]);
    }

    CommentStyle commentStyle() const override { return { "//", "/*", "*/" }; }
    bool supportsAutoIndent() const override { return true; }
    bool shouldIncreaseIndent(const std::u32string& before) const override {
        return LangUtils::endsWithBraceOrParen(before);
    }
    bool isBetweenIndentPair(const std::u32string& before, const std::u32string& after) const override {
        return LangUtils::isBetweenBraces(before, after);
    }
};
