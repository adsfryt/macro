#pragma once

#include "languages/ILanguageSupport.hpp"
#include "languages/CssLanguageSupport.hpp"
#include "languages/JsLanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class HtmlLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "HTML / XML"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".html", ".htm", ".xhtml", ".svg", ".xml", ".xaml",
            ".vcxproj", ".csproj", ".props", ".targets", ".filters", ".config", ".plist"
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

        const glm::vec4 colBracket = hexColor(0x8C587A);
        const glm::vec4 colTag = hexColor(0xFF79C6);
        const glm::vec4 colAttr = hexColor(0x50FA7B);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colComment = hexColor(0x6272A4);
        const glm::vec4 colEntity = hexColor(0xBD93F9);

        bool inComment = false;
        enum class EmbedMode { None, Style, Script };
        EmbedMode embed = EmbedMode::None;
        std::vector<std::u32string> embedLines;
        std::vector<size_t> embedRows;

        auto flushEmbedded = [&]() {
            if (embed == EmbedMode::None || embedLines.empty()) return;
            std::vector<std::vector<glm::vec4>> subColors;
            if (embed == EmbedMode::Style) {
                cssSupport_.highlightDocument(embedLines, subColors, defaultColor);
            } else {
                jsSupport_.highlightDocument(embedLines, subColors, defaultColor);
            }
            for (size_t idx = 0; idx < embedRows.size(); ++idx) {
                outColors[embedRows[idx]] = std::move(subColors[idx]);
            }
            embedLines.clear();
            embedRows.clear();
            embed = EmbedMode::None;
        };

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            const std::string lower = LangUtils::toLowerAscii(LangUtils::toAscii(line));

            if (embed == EmbedMode::Style) {
                if (lower.find("</style") != std::string::npos) {
                    flushEmbedded();
                } else {
                    embedLines.push_back(line);
                    embedRows.push_back(row);
                    continue;
                }
            } else if (embed == EmbedMode::Script) {
                if (lower.find("</script") != std::string::npos) {
                    flushEmbedded();
                } else {
                    embedLines.push_back(line);
                    embedRows.push_back(row);
                    continue;
                }
            }

            size_t i = 0;
            while (i < n) {
                if (inComment) {
                    const size_t start = i;
                    while (i < n) {
                        if (i + 2 < n && line[i] == U'-' && line[i + 1] == U'-' && line[i + 2] == U'>') {
                            i += 3;
                            inComment = false;
                            break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                // <!-- comment -->
                if (i + 3 < n && line[i] == U'<' && line[i + 1] == U'!' &&
                    line[i + 2] == U'-' && line[i + 3] == U'-') {
                    inComment = true;
                    const size_t start = i;
                    i += 4;
                    while (i < n) {
                        if (i + 2 < n && line[i] == U'-' && line[i + 1] == U'-' && line[i + 2] == U'>') {
                            i += 3;
                            inComment = false;
                            break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                // Tag <...>
                if (line[i] == U'<') {
                    colors[i++] = colBracket;
                    if (i < n && (line[i] == U'/' || line[i] == U'!' || line[i] == U'?')) {
                        colors[i++] = colBracket;
                    }
                    const size_t tagStart = i;
                    while (i < n && isTagIdentChar(line[i])) ++i;
                    const std::string tagName = LangUtils::toLowerAscii(LangUtils::toAscii(line.substr(tagStart, i - tagStart)));
                    LangUtils::fillRange(colors, tagStart, i, colTag);

                    bool isClosingTag = (tagStart > 0 && line[tagStart - 1] == U'/');
                    bool selfClosing = false;

                    while (i < n && line[i] != U'>') {
                        if (line[i] == U'"' || line[i] == U'\'') {
                            const char32_t q = line[i];
                            const size_t sStart = i++;
                            while (i < n && line[i] != q) ++i;
                            if (i < n) ++i;
                            LangUtils::fillRange(colors, sStart, i, colString);
                        } else if (line[i] == U'/' || line[i] == U'=') {
                            if (line[i] == U'/') selfClosing = true;
                            colors[i++] = colBracket;
                        } else if (isTagIdentChar(line[i])) {
                            const size_t aStart = i++;
                            while (i < n && isTagIdentChar(line[i])) ++i;
                            LangUtils::fillRange(colors, aStart, i, colAttr);
                        } else {
                            ++i;
                        }
                    }

                    if (i < n && line[i] == U'>') {
                        colors[i++] = colBracket;
                        if (!isClosingTag && !selfClosing) {
                            if (tagName == "style") embed = EmbedMode::Style;
                            else if (tagName == "script") embed = EmbedMode::Script;
                        }
                    }
                    continue;
                }

                // HTML Entity &amp;
                if (line[i] == U'&') {
                    const size_t start = i++;
                    while (i < n && i - start < 10 && (LangUtils::isIdentChar(line[i]) || line[i] == U'#')) ++i;
                    if (i < n && line[i] == U';') {
                        ++i;
                        LangUtils::fillRange(colors, start, i, colEntity);
                        continue;
                    }
                    i = start + 1;
                    continue;
                }

                ++i;
            }
        }
        flushEmbedded();
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& /*allLines*/, size_t /*row*/) const override {
        const bool insideTag = isInsideOpenTag(line, col);

        if ((ch == U'>' || ch == U'"' || ch == U'\'') && col < line.size() && line[col] == ch) {
            if (ch == U'>' && insideTag) {
                const std::string tag = extractOpeningTagName(line, col);
                if (!tag.empty() && !voidTags().count(tag)) {
                    const std::u32string closeTag = U"></" + TextEncoding::utf8ToUtf32(tag) + U">";
                    return { true, closeTag, 1, true };
                }
            }
            return { true, {}, 1, false };
        }

        if (ch == U'<' && !insideTag) {
            return { true, U"<>", 1, false };
        }

        if ((ch == U'"' || ch == U'\'') && insideTag) {
            if (col > 0 && line[col - 1] == U'=') {
                return { true, std::u32string{ ch, ch }, 1, false };
            }
        }

        if (ch == U'>' && insideTag) {
            const std::string tag = extractOpeningTagName(line, col);
            if (!tag.empty() && !voidTags().count(tag)) {
                const std::u32string closeTag = U">" + std::u32string(U"</") + TextEncoding::utf8ToUtf32(tag) + U">";
                return { true, closeTag, 1, false };
            }
        }

        return {};
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        if (col == 0 || col >= line.size()) return false;
        return LangUtils::isEmptyPair(line[col - 1], line[col], true, false);
    }

    CommentStyle commentStyle() const override { return { "", "<!--", "-->" }; }
    bool supportsAutoIndent() const override { return true; }
    bool isBetweenIndentPair(const std::u32string& before, const std::u32string& after) const override {
        size_t b = before.size();
        while (b > 0 && (before[b - 1] == U' ' || before[b - 1] == U'\t')) --b;
        size_t a = 0;
        while (a < after.size() && (after[a] == U' ' || after[a] == U'\t')) ++a;
        return b > 0 && before[b - 1] == U'>' && a + 1 < after.size() && after[a] == U'<' && after[a + 1] == U'/';
    }

private:
    CssLanguageSupport cssSupport_;
    JsLanguageSupport jsSupport_;

    static bool isTagIdentChar(char32_t c) {
        return LangUtils::isIdentChar(c) || c == U'-' || c == U':';
    }

    static bool isInsideOpenTag(const std::u32string& line, size_t col) {
        for (size_t i = col; i > 0; --i) {
            const char32_t c = line[i - 1];
            if (c == U'>') return false;
            if (c == U'<') return true;
        }
        return false;
    }

    static std::string extractOpeningTagName(const std::u32string& line, size_t col) {
        size_t lt = col;
        while (lt > 0 && line[lt - 1] != U'<') --lt;
        if (lt == 0) return {};
        if (lt < col && (line[lt] == U'/' || line[lt] == U'!')) return {};
        if (col > 0 && line[col - 1] == U'/') return {};

        size_t te = lt;
        while (te < col && isTagIdentChar(line[te])) ++te;
        if (te == lt) return {};
        return LangUtils::toLowerAscii(LangUtils::toAscii(line.substr(lt, te - lt)));
    }

    static const std::unordered_set<std::string>& voidTags() {
        static const std::unordered_set<std::string> k = {
            "area", "base", "br", "col", "embed", "hr", "img", "input",
            "link", "meta", "param", "source", "track", "wbr"
        };
        return k;
    }
};
