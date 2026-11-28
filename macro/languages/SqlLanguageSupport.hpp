#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class SqlLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "SQL"; }

    bool supportsExtension(std::string_view extLower) const override {
        return extLower == ".sql";
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        const glm::vec4 colKeyword = hexColor(0xFF79C6);
        const glm::vec4 colType = hexColor(0x8BE9FD);
        const glm::vec4 colFunc = hexColor(0x50FA7B);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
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
                            i += 2; inBlockComment = false; break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                const char32_t c = line[i];
                if (c == U'-' && i + 1 < n && line[i + 1] == U'-') {
                    LangUtils::fillRange(colors, i, n, colComment);
                    break;
                }
                if (c == U'/' && i + 1 < n && line[i + 1] == U'*') {
                    inBlockComment = true;
                    const size_t start = i;
                    i += 2;
                    while (i < n) {
                        if (i + 1 < n && line[i] == U'*' && line[i + 1] == U'/') {
                            i += 2; inBlockComment = false; break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                if (c == U'\'' || c == U'"') {
                    const char32_t q = c;
                    const size_t start = i++;
                    while (i < n) {
                        if (line[i] == q) {
                            if (i + 1 < n && line[i + 1] == q) { i += 2; continue; }
                            ++i; break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    continue;
                }

                if (LangUtils::isDigit(c)) {
                    const size_t start = i;
                    while (i < n && (LangUtils::isDigit(line[i]) || line[i] == U'.')) ++i;
                    LangUtils::fillRange(colors, start, i, colNumber);
                    continue;
                }

                if (LangUtils::isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    const std::string word = LangUtils::toLowerAscii(LangUtils::toAscii(line.substr(start, i - start)));
                    const bool isCall = (i < n && line[i] == U'(');

                    glm::vec4 col = defaultColor;
                    if (keywords().count(word)) col = colKeyword;
                    else if (types().count(word)) col = colType;
                    else if (isCall) col = colFunc;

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
            if (inStr) { if (line[j] == q) inStr = false; continue; }
            if (line[j] == U'-' && j + 1 < line.size() && line[j + 1] == U'-') { inComment = true; break; }
            if (line[j] == U'\'' || line[j] == U'"') { inStr = true; q = line[j]; }
        }
        return LangUtils::simpleBracketQuotePair(ch, line, col, inComment || inStr, false);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col]);
    }

    CommentStyle commentStyle() const override { return { "--", "/*", "*/" }; }

private:
    static const std::unordered_set<std::string>& keywords() {
        static const std::unordered_set<std::string> k = {
            "select", "from", "where", "and", "or", "not", "in", "is", "null", "as",
            "join", "inner", "left", "right", "full", "outer", "on", "group", "by",
            "having", "order", "asc", "desc", "limit", "offset", "distinct", "union",
            "insert", "into", "values", "update", "set", "delete", "create", "alter",
            "drop", "table", "view", "index", "primary", "key", "foreign", "references",
            "constraint", "default", "case", "when", "then", "else", "end", "exists", "like"
        };
        return k;
    }

    static const std::unordered_set<std::string>& types() {
        static const std::unordered_set<std::string> k = {
            "int", "integer", "bigint", "smallint", "tinyint", "float", "double", "real",
            "decimal", "numeric", "boolean", "bool", "char", "varchar", "text", "nvarchar",
            "date", "time", "datetime", "timestamp", "blob", "json", "uuid"
        };
        return k;
    }
};
