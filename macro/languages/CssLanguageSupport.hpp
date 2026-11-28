#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class CssLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "CSS"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = { ".css", ".scss", ".less" };
        return kExts.count(extLower) > 0;
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        const glm::vec4 colSelector = hexColor(0xFF79C6);
        const glm::vec4 colClassId = hexColor(0x50FA7B);
        const glm::vec4 colProp = hexColor(0x8BE9FD);
        const glm::vec4 colValue = hexColor(0xBD93F9);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colComment = hexColor(0x6272A4);
        const glm::vec4 colImportant = hexColor(0xFF5555);
        const glm::vec4 colHex = hexColor(0xFFB86C);

        bool inBlockComment = false;
        int braceDepth = 0;

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;
            bool pastColonInRule = false;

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

                if (c == U'{') {
                    ++braceDepth;
                    pastColonInRule = false;
                    colors[i++] = colSelector;
                    continue;
                }
                if (c == U'}') {
                    braceDepth = std::max(0, braceDepth - 1);
                    pastColonInRule = false;
                    colors[i++] = colSelector;
                    continue;
                }
                if (c == U';') {
                    pastColonInRule = false;
                    colors[i++] = colSelector;
                    continue;
                }
                if (c == U':') {
                    if (braceDepth > 0) pastColonInRule = true;
                    colors[i++] = colSelector;
                    continue;
                }

                // @media / @import / @keyframes
                if (c == U'@') {
                    const size_t start = i++;
                    while (i < n && isCssIdentChar(line[i])) ++i;
                    LangUtils::fillRange(colors, start, i, colSelector);
                    continue;
                }

                // !important
                if (c == U'!') {
                    const size_t start = i++;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    LangUtils::fillRange(colors, start, i, colImportant);
                    continue;
                }

                // #id or #hexcolor
                if (c == U'#') {
                    const size_t start = i++;
                    while (i < n && isCssIdentChar(line[i])) ++i;
                    LangUtils::fillRange(colors, start, i, (braceDepth > 0) ? colHex : colClassId);
                    continue;
                }

                // .class or number
                if (c == U'.' && braceDepth == 0 && i + 1 < n && !LangUtils::isDigit(line[i + 1])) {
                    const size_t start = i++;
                    while (i < n && isCssIdentChar(line[i])) ++i;
                    LangUtils::fillRange(colors, start, i, colClassId);
                    continue;
                }

                if (LangUtils::isDigit(c) || (c == U'.' && i + 1 < n && LangUtils::isDigit(line[i + 1]))) {
                    const size_t start = i;
                    while (i < n && (LangUtils::isDigit(line[i]) || line[i] == U'.' ||
                                     (line[i] >= U'a' && line[i] <= U'z') ||
                                     (line[i] >= U'A' && line[i] <= U'Z') || line[i] == U'%')) {
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colValue);
                    continue;
                }

                if (isCssIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && isCssIdentChar(line[i])) ++i;
                    const bool followedByParen = (i < n && line[i] == U'(');
                    glm::vec4 col = defaultColor;
                    if (braceDepth == 0) {
                        col = colSelector;
                    } else if (!pastColonInRule) {
                        col = colProp;
                    } else if (followedByParen) {
                        col = colClassId;
                    } else {
                        col = colValue;
                    }
                    LangUtils::fillRange(colors, start, i, col);
                    continue;
                }

                ++i;
            }
        }
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& allLines, size_t row) const override {
        if ((ch == U')' || ch == U']' || ch == U'}' || ch == U'"' || ch == U'\'') &&
            col < line.size() && line[col] == ch) {
            return { true, {}, 1, false };
        }

        if (isInsideCommentOrString(line, col, allLines, row)) return {};

        if (ch == U'"' || ch == U'\'') {
            if (col < line.size() && isCssIdentChar(line[col])) return {};
            return { true, std::u32string{ ch, ch }, 1, false };
        }

        if (ch == U'(' || ch == U'[' || ch == U'{') {
            if (col < line.size() && isCssIdentChar(line[col])) return {};
            const char32_t close = (ch == U'(') ? U')' : ((ch == U'[') ? U']' : U'}');
            return { true, std::u32string{ ch, close }, 1, false };
        }

        return {};
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        if (col == 0 || col >= line.size()) return false;
        return LangUtils::isEmptyPair(line[col - 1], line[col], false, false);
    }

    CommentStyle commentStyle() const override { return { "", "/*", "*/" }; }
    bool supportsAutoIndent() const override { return true; }
    bool shouldIncreaseIndent(const std::u32string& before) const override {
        return LangUtils::endsWithBraceOrParen(before);
    }
    bool isBetweenIndentPair(const std::u32string& before, const std::u32string& after) const override {
        return LangUtils::isBetweenBraces(before, after);
    }

private:
    static bool isCssIdentStart(char32_t c) {
        return LangUtils::isIdentStart(c) || c == U'-';
    }
    static bool isCssIdentChar(char32_t c) {
        return LangUtils::isIdentChar(c) || c == U'-';
    }

    static bool isInsideCommentOrString(const std::u32string& line, size_t col,
                                        const std::vector<std::u32string>& allLines, size_t row) {
        bool inBlock = false;
        const size_t startRow = (row > 150) ? (row - 150) : 0;
        for (size_t r = startRow; r < row; ++r) {
            const auto& l = allLines[r];
            for (size_t j = 0; j < l.size(); ++j) {
                if (!inBlock && l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'*') {
                    inBlock = true; ++j;
                } else if (inBlock && l[j] == U'*' && j + 1 < l.size() && l[j + 1] == U'/') {
                    inBlock = false; ++j;
                }
            }
        }
        bool inStr = false;
        char32_t q = 0;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inBlock) {
                if (line[j] == U'*' && j + 1 < line.size() && line[j + 1] == U'/') {
                    inBlock = false; ++j;
                }
                continue;
            }
            if (inStr) {
                if (line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (line[j] == q) inStr = false;
                continue;
            }
            if (line[j] == U'/' && j + 1 < line.size() && line[j + 1] == U'/') return true;
            if (line[j] == U'/' && j + 1 < line.size() && line[j + 1] == U'*') { inBlock = true; ++j; continue; }
            if (line[j] == U'"' || line[j] == U'\'') { inStr = true; q = line[j]; }
        }
        return inBlock || inStr;
    }
};
