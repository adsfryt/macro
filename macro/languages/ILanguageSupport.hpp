#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct AutoPairResult {
    bool handled = false;
    std::u32string insertText;
    int caretDelta = 0;
    bool replaceNextChar = false;
};

struct CommentStyle {
    std::string linePrefix;
    std::string blockStart;
    std::string blockEnd;
};

namespace LangUtils {

inline void fillRange(std::vector<glm::vec4>& colors, size_t start, size_t end, const glm::vec4& c) {
    const size_t clampedEnd = std::min(end, colors.size());
    for (size_t i = start; i < clampedEnd; ++i) {
        colors[i] = c;
    }
}

inline bool isDigit(char32_t c) {
    return c >= U'0' && c <= U'9';
}

inline bool isIdentStart(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c == U'_';
}

inline bool isIdentChar(char32_t c) {
    return isIdentStart(c) || isDigit(c);
}

inline std::string toAscii(const std::u32string& s) {
    std::string out;
    out.reserve(s.size());
    for (char32_t c : s) {
        out.push_back((c < 128) ? static_cast<char>(c) : '?');
    }
    return out;
}

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

inline bool isAllUpperMacro(std::string_view s) {
    if (s.size() < 2) return false;
    bool hasAlpha = false;
    for (char c : s) {
        if (c >= 'a' && c <= 'z') return false;
        if (c >= 'A' && c <= 'Z') hasAlpha = true;
    }
    return hasAlpha;
}

inline bool isEmptyPair(char32_t prev, char32_t next, bool includeAngle = false, bool includeBacktick = false) {
    return (prev == U'(' && next == U')') ||
           (prev == U'[' && next == U']') ||
           (prev == U'{' && next == U'}') ||
           (prev == U'"' && next == U'"') ||
           (prev == U'\'' && next == U'\'') ||
           (includeAngle && prev == U'<' && next == U'>') ||
           (includeBacktick && prev == U'`' && next == U'`');
}

inline bool endsWithBraceOrParen(const std::u32string& lineBeforeCaret) {
    size_t i = lineBeforeCaret.size();
    while (i > 0 && (lineBeforeCaret[i - 1] == U' ' || lineBeforeCaret[i - 1] == U'\t')) --i;
    if (i == 0) return false;
    const char32_t c = lineBeforeCaret[i - 1];
    return c == U'{' || c == U'(' || c == U'[';
}

inline bool isBetweenBraces(const std::u32string& before, const std::u32string& after) {
    size_t b = before.size();
    while (b > 0 && (before[b - 1] == U' ' || before[b - 1] == U'\t')) --b;
    size_t a = 0;
    while (a < after.size() && (after[a] == U' ' || after[a] == U'\t')) ++a;
    if (b == 0 || a >= after.size()) return false;
    const char32_t l = before[b - 1];
    const char32_t r = after[a];
    return (l == U'{' && r == U'}') || (l == U'[' && r == U']') || (l == U'(' && r == U')');
}

inline AutoPairResult simpleBracketQuotePair(char32_t ch, const std::u32string& line, size_t col,
                                             bool inCommentOrString, bool allowBacktick = false) {
    if ((ch == U')' || ch == U']' || ch == U'}' || ch == U'"' || ch == U'\'' ||
         (allowBacktick && ch == U'`')) &&
        col < line.size() && line[col] == ch) {
        return { true, {}, 1, false };
    }
    if (inCommentOrString) return {};
    if (ch == U'"' || ch == U'\'' || (allowBacktick && ch == U'`')) {
        if (col > 0 && line[col - 1] == U'\\') return {};
        if (col < line.size() && isIdentChar(line[col])) return {};
        return { true, std::u32string{ ch, ch }, 1, false };
    }
    if (ch == U'(' || ch == U'[' || ch == U'{') {
        if (col < line.size() && isIdentChar(line[col])) return {};
        const char32_t close = (ch == U'(') ? U')' : ((ch == U'[') ? U']' : U'}');
        return { true, std::u32string{ ch, close }, 1, false };
    }
    return {};
}

} // namespace LangUtils

class ILanguageSupport {
public:
    virtual ~ILanguageSupport() = default;

    virtual std::string_view name() const = 0;
    virtual bool supportsExtension(std::string_view extLower) const = 0;
    virtual bool supportsFile(const std::filesystem::path& filePath) const {
        return supportsExtension(LangUtils::toLowerAscii(filePath.extension().string()));
    }

    virtual void setFileContext(const std::filesystem::path& /*filePath*/,
                                const std::vector<std::filesystem::path>& /*includeDirs*/) {}

    virtual void highlightDocument(const std::vector<std::u32string>& lines,
                                   std::vector<std::vector<glm::vec4>>& outColors,
                                   const glm::vec4& defaultColor) = 0;

    virtual AutoPairResult onCharInput(char32_t /*ch*/,
                                       const std::u32string& /*line*/,
                                       size_t /*col*/,
                                       const std::vector<std::u32string>& /*allLines*/,
                                       size_t /*row*/) const {
        return {};
    }

    virtual bool onBackspacePair(const std::u32string& /*line*/, size_t /*col*/) const {
        return false;
    }

    virtual CommentStyle commentStyle() const {
        return {};
    }

    virtual bool supportsAutoIndent() const {
        return false;
    }

    virtual bool shouldIncreaseIndent(const std::u32string& /*lineBeforeCaret*/) const {
        return false;
    }

    virtual bool isBetweenIndentPair(const std::u32string& /*lineBeforeCaret*/,
                                     const std::u32string& /*lineAfterCaret*/) const {
        return false;
    }
};

class LanguageRegistry {
public:
    void registerLanguage(std::shared_ptr<ILanguageSupport> lang) {
        languages_.push_back(std::move(lang));
    }

    std::shared_ptr<ILanguageSupport> findForFile(const std::filesystem::path& filePath) const {
        for (const auto& lang : languages_) {
            if (lang->supportsFile(filePath)) {
                return lang;
            }
        }
        return nullptr;
    }

private:
    std::vector<std::shared_ptr<ILanguageSupport>> languages_;
};
