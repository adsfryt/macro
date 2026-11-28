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

class JsLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "JavaScript / Node.js"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".js", ".mjs", ".cjs", ".jsx", ".ts", ".tsx"
        };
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
        const glm::vec4 colConst = hexColor(0xFFB86C);
        const glm::vec4 colOperator = hexColor(0xFF79C6);

        bool inBlockComment = false;
        bool inTemplate = false;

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

                if (inTemplate) {
                    const size_t start = i;
                    while (i < n) {
                        if (line[i] == U'\\' && i + 1 < n) { i += 2; continue; }
                        if (line[i] == U'`') { ++i; inTemplate = false; break; }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    highlightTemplateInterp(line, start, i, colors, colKeyword);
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

                // Template literal `...`
                if (c == U'`') {
                    inTemplate = true;
                    const size_t start = i++;
                    while (i < n) {
                        if (line[i] == U'\\' && i + 1 < n) { i += 2; continue; }
                        if (line[i] == U'`') { ++i; inTemplate = false; break; }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    highlightTemplateInterp(line, start, i, colors, colKeyword);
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

                if (LangUtils::isIdentStart(c) || c == U'$') {
                    const size_t start = i++;
                    while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'$')) ++i;
                    const std::string ident = LangUtils::toAscii(line.substr(start, i - start));

                    size_t afterWs = i;
                    while (afterWs < n && (line[afterWs] == U' ' || line[afterWs] == U'\t')) ++afterWs;
                    const bool followedByParen = (afterWs < n && line[afterWs] == U'(');

                    glm::vec4 tokColor = defaultColor;
                    if (keywords().count(ident)) {
                        tokColor = colKeyword;
                    } else if (nodeAndJsBuiltins().count(ident) || localTypes.count(ident) || importedTypes_.count(ident)) {
                        tokColor = colBuiltin;
                    } else if (followedByParen || localFuncs.count(ident) || importedFuncs_.count(ident)) {
                        tokColor = colFunc;
                    } else if (localConsts.count(ident) || importedConsts_.count(ident) || LangUtils::isAllUpperMacro(ident)) {
                        tokColor = colConst;
                    } else if (!ident.empty() && ident[0] >= 'A' && ident[0] <= 'Z' && ident.size() > 1) {
                        tokColor = colBuiltin;
                    }

                    LangUtils::fillRange(colors, start, i, tokColor);
                    continue;
                }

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
        if ((ch == U')' || ch == U']' || ch == U'}' || ch == U'>' || ch == U'"' || ch == U'\'' || ch == U'`') &&
            col < line.size() && line[col] == ch) {
            return { true, {}, 1, false };
        }

        const LexState lex = analyzeLinePrefix(line, col, allLines, row);
        if (lex.inComment) return {};

        if (ch == U'"' || ch == U'\'' || ch == U'`') {
            if (lex.inString) return {};
            if (col > 0 && line[col - 1] == U'\\') return {};
            if (col < line.size() && LangUtils::isIdentChar(line[col])) return {};
            return { true, std::u32string{ ch, ch }, 1, false };
        }

        if (ch == U'{' && lex.inTemplate && col > 0 && line[col - 1] == U'$') {
            return { true, U"{}", 1, false };
        }
        if (lex.inString) return {};

        if (ch == U'(' || ch == U'[' || ch == U'{') {
            if (col < line.size() && LangUtils::isIdentChar(line[col])) return {};
            const char32_t close = (ch == U'(') ? U')' : ((ch == U'[') ? U']' : U'}');
            return { true, std::u32string{ ch, close }, 1, false };
        }

        // JSX/TSX <tag> or TypeScript generic Foo<T>
        if (ch == U'<' && shouldAutoCloseAngle(line, col)) {
            return { true, U"<>", 1, false };
        }

        return {};
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        if (col == 0 || col >= line.size()) return false;
        return LangUtils::isEmptyPair(line[col - 1], line[col], true, true);
    }

    CommentStyle commentStyle() const override { return { "//", "/*", "*/" }; }
    bool supportsAutoIndent() const override { return true; }
    bool shouldIncreaseIndent(const std::u32string& before) const override {
        return LangUtils::endsWithBraceOrParen(before);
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
        bool inTemplate = false;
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

    static bool isOperatorChar(char32_t c) {
        return c == U'+' || c == U'-' || c == U'*' || c == U'/' || c == U'%' ||
               c == U'=' || c == U'!' || c == U'<' || c == U'>' || c == U'&' ||
               c == U'|' || c == U'^' || c == U'~' || c == U'?' || c == U':';
    }

    static void highlightTemplateInterp(const std::u32string& line, size_t start, size_t end,
                                        std::vector<glm::vec4>& colors, const glm::vec4& interpColor) {
        for (size_t k = start; k + 1 < end; ++k) {
            if (line[k] == U'$' && line[k + 1] == U'{') {
                colors[k] = interpColor;
                colors[k + 1] = interpColor;
            } else if (line[k] == U'}') {
                colors[k] = interpColor;
            }
        }
    }

    static bool shouldAutoCloseAngle(const std::u32string& line, size_t col) {
        if (col > 0 && line[col - 1] == U'<') return false;
        if (col < line.size() && (line[col] == U'=' || line[col] == U'<')) return false;
        if (col > 0 && LangUtils::isIdentChar(line[col - 1])) {
            size_t s = col;
            while (s > 0 && LangUtils::isIdentChar(line[s - 1])) --s;
            const std::string ident = LangUtils::toAscii(line.substr(s, col - s));
            if (!ident.empty() && ident[0] >= 'A' && ident[0] <= 'Z') return true; // Generic Foo<T>
        }
        return false;
    }

    static LexState analyzeLinePrefix(const std::u32string& line, size_t col,
                                      const std::vector<std::u32string>& allLines, size_t row) {
        bool inBlock = false;
        bool inTmpl = false;
        const size_t startRow = (row > 150) ? (row - 150) : 0;

        for (size_t r = startRow; r < row; ++r) {
            const auto& l = allLines[r];
            for (size_t j = 0; j < l.size(); ++j) {
                if (inBlock) {
                    if (l[j] == U'*' && j + 1 < l.size() && l[j + 1] == U'/') { inBlock = false; ++j; }
                    continue;
                }
                if (inTmpl) {
                    if (l[j] == U'\\' && j + 1 < l.size()) { ++j; continue; }
                    if (l[j] == U'`') inTmpl = false;
                    continue;
                }
                if (l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'/') break;
                if (l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'*') { inBlock = true; ++j; continue; }
                if (l[j] == U'`') { inTmpl = true; continue; }
                if (l[j] == U'"' || l[j] == U'\'') {
                    const char32_t q = l[j++];
                    while (j < l.size()) {
                        if (l[j] == U'\\' && j + 1 < l.size()) { j += 2; continue; }
                        if (l[j] == q) break;
                        ++j;
                    }
                }
            }
        }

        LexState st{};
        bool inStr = false;
        char32_t q = 0;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inBlock) {
                if (line[j] == U'*' && j + 1 < line.size() && line[j + 1] == U'/') { inBlock = false; ++j; }
                continue;
            }
            if (inTmpl) {
                if (line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (line[j] == U'`') inTmpl = false;
                continue;
            }
            if (inStr) {
                if (line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (line[j] == q) inStr = false;
                continue;
            }
            if (line[j] == U'/' && j + 1 < line.size() && line[j + 1] == U'/') { st.inComment = true; break; }
            if (line[j] == U'/' && j + 1 < line.size() && line[j + 1] == U'*') { inBlock = true; ++j; continue; }
            if (line[j] == U'`') { inTmpl = true; continue; }
            if (line[j] == U'"' || line[j] == U'\'') { inStr = true; q = line[j]; }
        }
        st.inComment = st.inComment || inBlock;
        st.inTemplate = inTmpl;
        st.inString = inTmpl || inStr;
        return st;
    }

    void updateImportSymbolsIfNeeded(const std::vector<std::u32string>& lines) {
        std::vector<std::string> imports;
        std::string sig;
        const size_t limit = std::min<size_t>(lines.size(), 120);
        for (size_t r = 0; r < limit; ++r) {
            const std::string s = LangUtils::toAscii(lines[r]);
            for (const char* marker : { "require(", "from " }) {
                const size_t pos = s.find(marker);
                if (pos != std::string::npos) {
                    const size_t q1 = s.find_first_of("'\"", pos);
                    if (q1 != std::string::npos) {
                        const size_t q2 = s.find(s[q1], q1 + 1);
                        if (q2 != std::string::npos && q2 > q1 + 1) {
                            std::string mod = s.substr(q1 + 1, q2 - q1 - 1);
                            if (!mod.empty() && mod[0] == '.') {
                                sig += mod + ";";
                                imports.push_back(std::move(mod));
                            }
                        }
                    }
                }
            }
        }

        if (sig == lastImportSig_) return;
        lastImportSig_ = sig;
        importedTypes_.clear();
        importedFuncs_.clear();
        importedConsts_.clear();

        for (const std::string& mod : imports) {
            const auto resolved = resolveJsPath(mod);
            if (!resolved.empty()) loadModuleCached(resolved);
        }
    }

    std::filesystem::path resolveJsPath(const std::string& mod) const {
        namespace fs = std::filesystem;
        if (currentFilePath_.empty()) return {};
        const fs::path base = currentFilePath_.parent_path() / TextEncoding::utf8ToPath(mod);
        std::error_code ec;
        for (const char* suffix : { "", ".js", ".mjs", ".cjs", ".ts", "/index.js", "/index.ts" }) {
            fs::path cand(base.native() + TextEncoding::utf8ToPath(suffix).native());
            if (fs::is_regular_file(cand, ec)) return fs::weakly_canonical(cand, ec);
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
            if (ws >= s.size()) continue;

            for (const char* kw : { "class ", "interface ", "type ", "enum " }) {
                const size_t pos = s.find(kw, ws);
                if (pos != std::string::npos) {
                    size_t t = pos + std::strlen(kw);
                    while (t < s.size() && s[t] == ' ') ++t;
                    size_t te = t;
                    while (te < s.size() && LangUtils::isIdentChar(static_cast<char32_t>(s[te]))) ++te;
                    if (te > t) outTypes.insert(s.substr(t, te - t));
                }
            }
            const size_t fnPos = s.find("function ", ws);
            if (fnPos != std::string::npos) {
                size_t t = fnPos + 9;
                while (t < s.size() && s[t] == ' ') ++t;
                size_t te = t;
                while (te < s.size() && LangUtils::isIdentChar(static_cast<char32_t>(s[te]))) ++te;
                if (te > t) outFuncs.insert(s.substr(t, te - t));
            }
        }
    }

    static const std::unordered_set<std::string>& keywords() {
        static const std::unordered_set<std::string> k = {
            "as", "async", "await", "break", "case", "catch", "class", "const", "continue",
            "debugger", "default", "delete", "do", "else", "enum", "export", "extends",
            "false", "finally", "for", "from", "function", "if", "implements", "import",
            "in", "instanceof", "interface", "let", "new", "null", "of", "private",
            "protected", "public", "readonly", "return", "static", "super", "switch",
            "this", "throw", "true", "try", "type", "typeof", "undefined", "var",
            "void", "while", "with", "yield", "NaN", "Infinity"
        };
        return k;
    }

    static const std::unordered_set<std::string>& nodeAndJsBuiltins() {
        static const std::unordered_set<std::string> k = {
            // JS Built-ins
            "Array", "Boolean", "Date", "Error", "Function", "Intl", "JSON", "Map",
            "Math", "Number", "Object", "Promise", "Proxy", "Reflect", "RegExp",
            "Set", "String", "Symbol", "TypeError", "WeakMap", "WeakSet", "BigInt",
            // Node.js Globals & Core Modules
            "process", "Buffer", "global", "globalThis", "__dirname", "__filename",
            "module", "exports", "require", "console", "setTimeout", "setInterval",
            "clearTimeout", "clearInterval", "setImmediate", "clearImmediate",
            "fetch", "URL", "URLSearchParams", "EventEmitter",
            "fs", "path", "http", "https", "os", "crypto", "child_process",
            "stream", "util", "events", "assert", "net", "url", "zlib"
        };
        return k;
    }
};
