#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class PythonLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "Python"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = { ".py", ".pyw", ".pyi" };
        return kExts.count(extLower) > 0;
    }

    void setFileContext(const std::filesystem::path& filePath,
                        const std::vector<std::filesystem::path>& includeDirs) override {
        currentFilePath_ = filePath;
        searchDirs_ = includeDirs;
        lastImportSig_.clear();
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        updateImportSymbolsIfNeeded(lines);

        std::unordered_set<std::string> localTypes;
        std::unordered_set<std::string> localFuncs;
        std::unordered_set<std::string> localConsts;
        scanLocalSymbols(lines, localTypes, localFuncs, localConsts);

        const glm::vec4 colKeyword = hexColor(0xFF79C6);
        const glm::vec4 colBuiltin = hexColor(0x8BE9FD);
        const glm::vec4 colFunc = hexColor(0x50FA7B);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
        const glm::vec4 colComment = hexColor(0x6272A4);
        const glm::vec4 colDecorator = hexColor(0xFFB86C);
        const glm::vec4 colConst = hexColor(0xFFB86C);
        const glm::vec4 colOperator = hexColor(0xFF79C6);

        bool inTriple = false;
        char32_t tripleQuote = 0;
        bool tripleIsFString = false;

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;

            while (i < n) {
                if (inTriple) {
                    const size_t start = i;
                    while (i < n) {
                        if (line[i] == U'\\' && i + 1 < n) {
                            i += 2;
                            continue;
                        }
                        if (i + 2 < n && line[i] == tripleQuote &&
                            line[i + 1] == tripleQuote && line[i + 2] == tripleQuote) {
                            i += 3;
                            inTriple = false;
                            break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    if (tripleIsFString) {
                        highlightFStringBraces(line, start, i, colors, colKeyword);
                    }
                    continue;
                }

                const char32_t c = line[i];

                // Comment
                if (c == U'#') {
                    LangUtils::fillRange(colors, i, n, colComment);
                    break;
                }

                // Decorator
                if (c == U'@') {
                    size_t ws = 0;
                    while (ws < i && (line[ws] == U' ' || line[ws] == U'\t')) ++ws;
                    if (ws == i) {
                        const size_t start = i++;
                        while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'.')) ++i;
                        LangUtils::fillRange(colors, start, i, colDecorator);
                        continue;
                    }
                }

                // String with optional prefix (f, r, b, u, fr, rf, br, rb)
                if (isStringStart(line, i)) {
                    const size_t prefixStart = i;
                    bool isF = false;
                    while (i < n && isStringPrefixChar(line[i])) {
                        if (line[i] == U'f' || line[i] == U'F') isF = true;
                        ++i;
                    }
                    const char32_t quote = line[i];
                    LangUtils::fillRange(colors, prefixStart, i, colKeyword);

                    if (i + 2 < n && line[i + 1] == quote && line[i + 2] == quote) {
                        inTriple = true;
                        tripleQuote = quote;
                        tripleIsFString = isF;
                        const size_t start = i;
                        i += 3;
                        while (i < n) {
                            if (line[i] == U'\\' && i + 1 < n) {
                                i += 2;
                                continue;
                            }
                            if (i + 2 < n && line[i] == quote && line[i + 1] == quote && line[i + 2] == quote) {
                                i += 3;
                                inTriple = false;
                                break;
                            }
                            ++i;
                        }
                        LangUtils::fillRange(colors, start, i, colString);
                        if (isF) highlightFStringBraces(line, start, i, colors, colKeyword);
                        continue;
                    }

                    const size_t start = i++;
                    while (i < n) {
                        if (line[i] == U'\\' && i + 1 < n) {
                            i += 2;
                            continue;
                        }
                        if (line[i] == quote) {
                            ++i;
                            break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    if (isF) highlightFStringBraces(line, start, i, colors, colKeyword);
                    continue;
                }

                // Numbers
                if (LangUtils::isDigit(c) || (c == U'.' && i + 1 < n && LangUtils::isDigit(line[i + 1]))) {
                    const size_t start = i;
                    while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'.')) {
                        if ((line[i] == U'e' || line[i] == U'E') && i + 1 < n &&
                            (line[i + 1] == U'+' || line[i + 1] == U'-')) {
                            i += 2;
                            continue;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colNumber);
                    continue;
                }

                // Identifiers
                if (LangUtils::isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    const std::string ident = LangUtils::toAscii(line.substr(start, i - start));

                    size_t afterWs = i;
                    while (afterWs < n && (line[afterWs] == U' ' || line[afterWs] == U'\t')) ++afterWs;
                    const bool followedByParen = (afterWs < n && line[afterWs] == U'(');

                    glm::vec4 tokColor = defaultColor;
                    if (keywords().count(ident)) {
                        tokColor = colKeyword;
                    } else if (builtinTypes().count(ident) || localTypes.count(ident) || importedTypes_.count(ident)) {
                        tokColor = colBuiltin;
                    } else if (builtinFuncs().count(ident) || followedByParen ||
                               localFuncs.count(ident) || importedFuncs_.count(ident)) {
                        tokColor = colFunc;
                    } else if (localConsts.count(ident) || importedConsts_.count(ident) || LangUtils::isAllUpperMacro(ident)) {
                        tokColor = colConst;
                    } else if (!ident.empty() && ident[0] >= 'A' && ident[0] <= 'Z' && ident.size() > 1) {
                        tokColor = colBuiltin;
                    }

                    LangUtils::fillRange(colors, start, i, tokColor);
                    continue;
                }

                // Operators
                if (isOperatorChar(c)) {
                    colors[i] = colOperator;
                    ++i;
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

        const LexState lex = analyzeLinePrefix(line, col, allLines, row);
        if (lex.inComment) return {};

        if (ch == U'"' || ch == U'\'') {
            if (lex.inString) return {};
            if (col > 0 && line[col - 1] == U'\\') return {};
            if (col < line.size() && LangUtils::isIdentChar(line[col])) return {};
            return { true, std::u32string{ ch, ch }, 1, false };
        }

        if (ch == U'{' && lex.inFString) {
            return { true, U"{}", 1, false };
        }
        if (lex.inString) return {};

        if (ch == U'(' || ch == U'[' || ch == U'{') {
            if (col < line.size() && LangUtils::isIdentChar(line[col])) return {};
            const char32_t close = (ch == U'(') ? U')' : ((ch == U'[') ? U']' : U'}');
            return { true, std::u32string{ ch, close }, 1, false };
        }

        return {};
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        if (col == 0 || col >= line.size()) return false;
        return LangUtils::isEmptyPair(line[col - 1], line[col], false, false);
    }

    CommentStyle commentStyle() const override { return { "#", "", "" }; }
    bool supportsAutoIndent() const override { return true; }
    bool shouldIncreaseIndent(const std::u32string& before) const override {
        size_t i = before.size();
        while (i > 0 && (before[i - 1] == U' ' || before[i - 1] == U'\t')) --i;
        if (i == 0) return false;
        const char32_t c = before[i - 1];
        return c == U':' || c == U'(' || c == U'[' || c == U'{';
    }
    bool isBetweenIndentPair(const std::u32string& before, const std::u32string& after) const override {
        return LangUtils::isBetweenBraces(before, after);
    }

private:
    struct CachedModule {
        std::filesystem::file_time_type mtime{};
        std::unordered_set<std::string> types;
        std::unordered_set<std::string> funcs;
        std::unordered_set<std::string> consts;
    };

    struct LexState {
        bool inComment = false;
        bool inString = false;
        bool inFString = false;
    };

    std::filesystem::path currentFilePath_;
    std::vector<std::filesystem::path> searchDirs_;
    std::string lastImportSig_;
    std::unordered_set<std::string> importedTypes_;
    std::unordered_set<std::string> importedFuncs_;
    std::unordered_set<std::string> importedConsts_;

    static std::mutex& cacheMutex() {
        static std::mutex m;
        return m;
    }

    static std::unordered_map<std::string, CachedModule>& moduleCache() {
        static std::unordered_map<std::string, CachedModule> c;
        return c;
    }

    static bool isStringPrefixChar(char32_t c) {
        return c == U'f' || c == U'F' || c == U'r' || c == U'R' ||
               c == U'b' || c == U'B' || c == U'u' || c == U'U';
    }

    static bool isStringStart(const std::u32string& line, size_t i) {
        if (i >= line.size()) return false;
        if (line[i] == U'"' || line[i] == U'\'') return true;
        if (isStringPrefixChar(line[i])) {
            if (i + 1 < line.size() && (line[i + 1] == U'"' || line[i + 1] == U'\'')) return true;
            if (i + 2 < line.size() && isStringPrefixChar(line[i + 1]) &&
                (line[i + 2] == U'"' || line[i + 2] == U'\'')) return true;
        }
        return false;
    }

    static bool isOperatorChar(char32_t c) {
        return c == U'+' || c == U'-' || c == U'*' || c == U'/' || c == U'%' ||
               c == U'=' || c == U'!' || c == U'<' || c == U'>' || c == U'&' ||
               c == U'|' || c == U'^' || c == U'~' || c == U':';
    }

    static void highlightFStringBraces(const std::u32string& line, size_t start, size_t end,
                                       std::vector<glm::vec4>& colors, const glm::vec4& braceColor) {
        for (size_t k = start; k < end; ++k) {
            if (line[k] == U'{' || line[k] == U'}') {
                colors[k] = braceColor;
            }
        }
    }

    static LexState analyzeLinePrefix(const std::u32string& line, size_t col,
                                      const std::vector<std::u32string>& allLines, size_t row) {
        bool inTriple = false;
        char32_t tripleQ = 0;
        bool inF = false;
        const size_t startRow = (row > 150) ? (row - 150) : 0;

        for (size_t r = startRow; r < row; ++r) {
            const auto& l = allLines[r];
            for (size_t j = 0; j < l.size(); ++j) {
                if (inTriple) {
                    if (l[j] == U'\\' && j + 1 < l.size()) { ++j; continue; }
                    if (j + 2 < l.size() && l[j] == tripleQ && l[j + 1] == tripleQ && l[j + 2] == tripleQ) {
                        inTriple = false;
                        inF = false;
                        j += 2;
                    }
                    continue;
                }
                if (l[j] == U'#') break;
                if (l[j] == U'"' || l[j] == U'\'') {
                    const char32_t q = l[j];
                    const bool fPref = (j > 0 && (l[j - 1] == U'f' || l[j - 1] == U'F'));
                    if (j + 2 < l.size() && l[j + 1] == q && l[j + 2] == q) {
                        inTriple = true;
                        tripleQ = q;
                        inF = fPref;
                        j += 2;
                    } else {
                        ++j;
                        while (j < l.size()) {
                            if (l[j] == U'\\' && j + 1 < l.size()) { j += 2; continue; }
                            if (l[j] == q) break;
                            ++j;
                        }
                    }
                }
            }
        }

        LexState st{};
        st.inString = inTriple;
        st.inFString = inTriple && inF;

        char32_t singleQ = 0;
        bool inSingle = false;
        bool singleF = false;

        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inTriple) {
                if (line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (j + 2 < line.size() && line[j] == tripleQ &&
                    line[j + 1] == tripleQ && line[j + 2] == tripleQ) {
                    inTriple = false;
                    inF = false;
                    j += 2;
                }
                continue;
            }
            if (inSingle) {
                if (line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (line[j] == singleQ) {
                    inSingle = false;
                    singleF = false;
                }
                continue;
            }
            if (line[j] == U'#') {
                st.inComment = true;
                break;
            }
            if (line[j] == U'"' || line[j] == U'\'') {
                const char32_t q = line[j];
                const bool fPref = (j > 0 && (line[j - 1] == U'f' || line[j - 1] == U'F'));
                if (j + 2 < line.size() && line[j + 1] == q && line[j + 2] == q) {
                    inTriple = true;
                    tripleQ = q;
                    inF = fPref;
                    j += 2;
                } else {
                    inSingle = true;
                    singleQ = q;
                    singleF = fPref;
                }
            }
        }

        st.inString = inTriple || inSingle;
        st.inFString = (inTriple && inF) || (inSingle && singleF);
        return st;
    }

    void updateImportSymbolsIfNeeded(const std::vector<std::u32string>& lines) {
        std::vector<std::string> modules;
        std::string sig;
        const size_t limit = std::min<size_t>(lines.size(), 120);

        for (size_t r = 0; r < limit; ++r) {
            const std::string s = LangUtils::toAscii(lines[r]);
            size_t ws = 0;
            while (ws < s.size() && (s[ws] == ' ' || s[ws] == '\t')) ++ws;
            if (s.compare(ws, 5, "from ") == 0) {
                size_t mStart = ws + 5;
                while (mStart < s.size() && s[mStart] == ' ') ++mStart;
                size_t mEnd = mStart;
                while (mEnd < s.size() && (LangUtils::isIdentChar(static_cast<char32_t>(s[mEnd])) || s[mEnd] == '.')) ++mEnd;
                if (mEnd > mStart) {
                    std::string mod = s.substr(mStart, mEnd - mStart);
                    sig += mod + ";";
                    modules.push_back(std::move(mod));
                }
            } else if (s.compare(ws, 7, "import ") == 0) {
                size_t mStart = ws + 7;
                while (mStart < s.size() && s[mStart] == ' ') ++mStart;
                size_t mEnd = mStart;
                while (mEnd < s.size() && (LangUtils::isIdentChar(static_cast<char32_t>(s[mEnd])) || s[mEnd] == '.')) ++mEnd;
                if (mEnd > mStart) {
                    std::string mod = s.substr(mStart, mEnd - mStart);
                    sig += mod + ";";
                    modules.push_back(std::move(mod));
                }
            }
        }

        if (sig == lastImportSig_) return;
        lastImportSig_ = sig;
        importedTypes_.clear();
        importedFuncs_.clear();
        importedConsts_.clear();

        for (const std::string& mod : modules) {
            std::string relPath = mod;
            for (char& c : relPath) {
                if (c == '.') c = '/';
            }
            relPath += ".py";
            const auto resolved = resolveModulePath(relPath);
            if (!resolved.empty()) {
                loadModuleCached(resolved);
            }
        }
    }

    std::filesystem::path resolveModulePath(const std::string& relPath) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!currentFilePath_.empty()) {
            const fs::path local = currentFilePath_.parent_path() / TextEncoding::utf8ToPath(relPath);
            if (fs::is_regular_file(local, ec)) return fs::weakly_canonical(local, ec);
        }
        for (const auto& dir : searchDirs_) {
            const fs::path p = dir / TextEncoding::utf8ToPath(relPath);
            if (fs::is_regular_file(p, ec)) return fs::weakly_canonical(p, ec);
        }
        return {};
    }

    void loadModuleCached(const std::filesystem::path& path) {
        std::error_code ec;
        const auto mtime = std::filesystem::last_write_time(path, ec);
        if (ec) return;
        const std::string key = TextEncoding::pathToUtf8(path);

        {
            std::lock_guard<std::mutex> lock(cacheMutex());
            auto it = moduleCache().find(key);
            if (it != moduleCache().end() && it->second.mtime == mtime) {
                importedTypes_.insert(it->second.types.begin(), it->second.types.end());
                importedFuncs_.insert(it->second.funcs.begin(), it->second.funcs.end());
                importedConsts_.insert(it->second.consts.begin(), it->second.consts.end());
                return;
            }
        }

        std::ifstream in(path, std::ios::binary);
        if (!in) return;
        std::vector<std::u32string> mLines;
        std::string line;
        while (std::getline(in, line) && mLines.size() < 4000) {
            mLines.push_back(TextEncoding::utf8ToUtf32(line));
        }

        CachedModule parsed{};
        parsed.mtime = mtime;
        scanLocalSymbols(mLines, parsed.types, parsed.funcs, parsed.consts);

        importedTypes_.insert(parsed.types.begin(), parsed.types.end());
        importedFuncs_.insert(parsed.funcs.begin(), parsed.funcs.end());
        importedConsts_.insert(parsed.consts.begin(), parsed.consts.end());

        std::lock_guard<std::mutex> lock(cacheMutex());
        moduleCache()[key] = std::move(parsed);
    }

    static void scanLocalSymbols(const std::vector<std::u32string>& lines,
                                 std::unordered_set<std::string>& outTypes,
                                 std::unordered_set<std::string>& outFuncs,
                                 std::unordered_set<std::string>& outConsts) {
        for (const auto& u32 : lines) {
            const std::string s = LangUtils::toAscii(u32);
            size_t ws = 0;
            while (ws < s.size() && (s[ws] == ' ' || s[ws] == '\t')) ++ws;
            if (ws >= s.size() || s[ws] == '#') continue;

            if (s.compare(ws, 6, "class ") == 0) {
                size_t t = ws + 6;
                while (t < s.size() && s[t] == ' ') ++t;
                size_t te = t;
                while (te < s.size() && LangUtils::isIdentChar(static_cast<char32_t>(s[te]))) ++te;
                if (te > t) outTypes.insert(s.substr(t, te - t));
            } else if (s.compare(ws, 4, "def ") == 0 || s.compare(ws, 10, "async def ") == 0) {
                size_t t = ws + (s[ws] == 'a' ? 10 : 4);
                while (t < s.size() && s[t] == ' ') ++t;
                size_t te = t;
                while (te < s.size() && LangUtils::isIdentChar(static_cast<char32_t>(s[te]))) ++te;
                if (te > t) outFuncs.insert(s.substr(t, te - t));
            } else {
                const size_t eq = s.find('=', ws);
                if (eq != std::string::npos) {
                    size_t ce = ws;
                    while (ce < eq && LangUtils::isIdentChar(static_cast<char32_t>(s[ce]))) ++ce;
                    if (ce > ws) {
                        const std::string name = s.substr(ws, ce - ws);
                        if (LangUtils::isAllUpperMacro(name)) outConsts.insert(name);
                    }
                }
            }
        }
    }

    static const std::unordered_set<std::string>& keywords() {
        static const std::unordered_set<std::string> k = {
            "False", "None", "True", "and", "as", "assert", "async", "await", "break",
            "class", "continue", "def", "del", "elif", "else", "except", "finally",
            "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
            "not", "or", "pass", "raise", "return", "try", "while", "with", "yield",
            "match", "case"
        };
        return k;
    }

    static const std::unordered_set<std::string>& builtinTypes() {
        static const std::unordered_set<std::string> k = {
            "int", "float", "str", "bool", "list", "dict", "set", "tuple", "frozenset",
            "bytes", "bytearray", "memoryview", "complex", "object", "type", "self", "cls",
            "Exception", "ValueError", "TypeError", "KeyError", "IndexError", "RuntimeError"
        };
        return k;
    }

    static const std::unordered_set<std::string>& builtinFuncs() {
        static const std::unordered_set<std::string> k = {
            "abs", "all", "any", "bin", "callable", "chr", "classmethod", "dir",
            "divmod", "enumerate", "eval", "exec", "filter", "format", "getattr",
            "hasattr", "hash", "hex", "id", "input", "isinstance", "issubclass",
            "iter", "len", "map", "max", "min", "next", "oct", "open", "ord",
            "pow", "print", "property", "range", "repr", "reversed", "round",
            "setattr", "slice", "sorted", "staticmethod", "sum", "super", "vars", "zip"
        };
        return k;
    }
};
