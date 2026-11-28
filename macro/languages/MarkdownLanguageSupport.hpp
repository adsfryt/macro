#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class MarkdownLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "Markdown"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = { ".md", ".markdown" };
        return kExts.count(extLower) > 0;
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        const glm::vec4 colHeading = hexColor(0xFF79C6);
        const glm::vec4 colCode = hexColor(0x50FA7B);
        const glm::vec4 colBold = hexColor(0xFFB86C);
        const glm::vec4 colLink = hexColor(0x8BE9FD);
        const glm::vec4 colQuote = hexColor(0x6272A4);
        const glm::vec4 colList = hexColor(0xF1FA8C);

        bool inFence = false;

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t ws = 0;
            while (ws < n && (line[ws] == U' ' || line[ws] == U'\t')) ++ws;

            if (ws + 2 < n && line[ws] == U'`' && line[ws + 1] == U'`' && line[ws + 2] == U'`') {
                inFence = !inFence;
                LangUtils::fillRange(colors, ws, n, colCode);
                continue;
            }
            if (inFence) {
                LangUtils::fillRange(colors, 0, n, colCode);
                continue;
            }
            if (ws >= n) continue;

            if (line[ws] == U'#') {
                LangUtils::fillRange(colors, ws, n, colHeading);
                continue;
            }
            if (line[ws] == U'>') {
                LangUtils::fillRange(colors, ws, n, colQuote);
                continue;
            }
            if ((line[ws] == U'-' || line[ws] == U'*' || line[ws] == U'+') &&
                ws + 1 < n && line[ws + 1] == U' ') {
                colors[ws] = colList;
            }

            size_t i = ws;
            while (i < n) {
                if (line[i] == U'`') {
                    const size_t start = i++;
                    while (i < n && line[i] != U'`') ++i;
                    if (i < n) ++i;
                    LangUtils::fillRange(colors, start, i, colCode);
                    continue;
                }
                if (i + 1 < n && line[i] == U'*' && line[i + 1] == U'*') {
                    const size_t start = i;
                    i += 2;
                    while (i + 1 < n && !(line[i] == U'*' && line[i + 1] == U'*')) ++i;
                    if (i + 1 < n) i += 2;
                    LangUtils::fillRange(colors, start, i, colBold);
                    continue;
                }
                if (line[i] == U'[') {
                    const size_t closeB = line.find(U']', i + 1);
                    if (closeB != std::u32string::npos) {
                        LangUtils::fillRange(colors, i, closeB + 1, colLink);
                        if (closeB + 1 < n && line[closeB + 1] == U'(') {
                            const size_t closeP = line.find(U')', closeB + 2);
                            if (closeP != std::u32string::npos) {
                                LangUtils::fillRange(colors, closeB + 1, closeP + 1, colList);
                                i = closeP + 1;
                                continue;
                            }
                        }
                        i = closeB + 1;
                        continue;
                    }
                }
                ++i;
            }
        }
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& /*allLines*/, size_t /*row*/) const override {
        return LangUtils::simpleBracketQuotePair(ch, line, col, false, true);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col], false, true);
    }

    CommentStyle commentStyle() const override { return { "", "<!--", "-->" }; }
};
