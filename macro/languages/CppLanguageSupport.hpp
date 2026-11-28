


#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CppLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "C++"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp"
        };
        return kExts.count(extLower) > 0;
    }

    void setFileContext(const std::filesystem::path& filePath,
                        const std::vector<std::filesystem::path>& includeDirs) override {
        currentFilePath_ = filePath;
        includeDirs_ = includeDirs;
        lastIncludeSignature_.clear();
    }

    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }

        updateIncludeSymbolsIfNeeded(lines);

        std::unordered_set<std::string> localTypes;
        std::unordered_set<std::string> localFuncs;
        std::unordered_set<std::string> localMacros;
        scanLocalSymbols(lines, localTypes, localFuncs, localMacros);

        const glm::vec4 colKeyword = hexColor(0xFF79C6);
        const glm::vec4 colType = hexColor(0x8BE9FD);
        const glm::vec4 colFunc = hexColor(0x50FA7B);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
        const glm::vec4 colComment = hexColor(0x6272A4);
        const glm::vec4 colMacro = hexColor(0xFFB86C);
        const glm::vec4 colOperator = hexColor(0xFF79C6);
        const glm::vec4 colMember = hexColor(0xFFB86C);

        bool inBlockComment = false;
        bool inRawString = false;
        std::u32string rawDelim;

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;

            bool isPreprocLine = false;
            bool isIncludeLine = false;
            if (!inBlockComment && !inRawString) {
                size_t ws = 0;
                while (ws < n && (line[ws] == U' ' || line[ws] == U'\t')) ++ws;
                if (ws < n && line[ws] == U'#') {
                    isPreprocLine = true;
                }
            }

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
                    fillRange(colors, start, i, colComment);
                    continue;
                }

                if (inRawString) {
                    const size_t start = i;
                    while (i < n) {
                        if (line[i] == U')') {
                            const size_t rem = n - (i + 1);
                            if (rem > rawDelim.size() &&
                                line.compare(i + 1, rawDelim.size(), rawDelim) == 0 &&
                                line[i + 1 + rawDelim.size()] == U'"') {
                                i += 2 + rawDelim.size();
                                inRawString = false;
                                rawDelim.clear();
                                break;
                            }
                        }
                        ++i;
                    }
                    fillRange(colors, start, i, colString);
                    continue;
                }

                const char32_t c = line[i];

                // Single-line comment
                if (c == U'/' && i + 1 < n && line[i + 1] == U'/') {
                    fillRange(colors, i, n, colComment);
                    break;
                }

                // Block comment start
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
                    fillRange(colors, start, i, colComment);
                    continue;
                }

                // Preprocessor directive
                if (isPreprocLine && c == U'#') {
                    const size_t start = i++;
                    while (i < n && (line[i] == U' ' || line[i] == U'\t')) ++i;
                    const size_t kwStart = i;
                    while (i < n && isIdentChar(line[i])) ++i;
                    const std::string dir = toAscii(line.substr(kwStart, i - kwStart));
                    fillRange(colors, start, i, colKeyword);
                    isPreprocLine = false;
                    if (dir == "include") {
                        isIncludeLine = true;
                    }
                    continue;
                }

                // #include <...>
                if (isIncludeLine && c == U'<') {
                    const size_t start = i++;
                    while (i < n && line[i] != U'>') ++i;
                    if (i < n) ++i;
                    fillRange(colors, start, i, colString);
                    isIncludeLine = false;
                    continue;
                }

                // Raw string literal R"delim(...)delim"
                if (c == U'R' && i + 1 < n && line[i + 1] == U'"') {
                    size_t dStart = i + 2;
                    size_t dEnd = dStart;
                    while (dEnd < n && line[dEnd] != U'(' && line[dEnd] != U' ' && dEnd - dStart <= 16) {
                        ++dEnd;
                    }
                    if (dEnd < n && line[dEnd] == U'(') {
                        rawDelim = line.substr(dStart, dEnd - dStart);
                        inRawString = true;
                        const size_t start = i;
                        i = dEnd + 1;
                        while (i < n) {
                            if (line[i] == U')') {
                                const size_t rem = n - (i + 1);
                                if (rem > rawDelim.size() &&
                                    line.compare(i + 1, rawDelim.size(), rawDelim) == 0 &&
                                    line[i + 1 + rawDelim.size()] == U'"') {
                                    i += 2 + rawDelim.size();
                                    inRawString = false;
                                    rawDelim.clear();
                                    break;
                                }
                            }
                            ++i;
                        }
                        fillRange(colors, start, i, colString);
                        continue;
                    }
                }

                // String / char literal
                if (c == U'"' || c == U'\'') {
                    const char32_t quote = c;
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
                    fillRange(colors, start, i, colString);
                    continue;
                }

                // Numbers
                if (isDigit(c) || (c == U'.' && i + 1 < n && isDigit(line[i + 1]))) {
                    const size_t start = i;
                    while (i < n && (isIdentChar(line[i]) || line[i] == U'.' || line[i] == U'\'')) {
                        if ((line[i] == U'e' || line[i] == U'E') && i + 1 < n &&
                            (line[i + 1] == U'+' || line[i + 1] == U'-')) {
                            i += 2;
                            continue;
                        }
                        ++i;
                    }
                    fillRange(colors, start, i, colNumber);
                    continue;
                }

                // Identifiers / Keywords / Types / Functions
                if (isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && isIdentChar(line[i])) ++i;
                    const std::string ident = toAscii(line.substr(start, i - start));

                    size_t afterWs = i;
                    while (afterWs < n && (line[afterWs] == U' ' || line[afterWs] == U'\t')) ++afterWs;
                    const bool followedByParen = (afterWs < n && line[afterWs] == U'(');
                    const bool followedByScope = (i + 1 < n && line[i] == U':' && line[i + 1] == U':');
                    const bool afterMemberAccess =
                        (start > 0 && line[start - 1] == U'.') ||
                        (start > 1 && line[start - 2] == U'-' && line[start - 1] == U'>');

                    glm::vec4 tokColor = defaultColor;
                    if (keywords().count(ident)) {
                        tokColor = colKeyword;
                    } else if (builtinTypes().count(ident) || stdTypes().count(ident) ||
                               localTypes.count(ident) || headerTypes_.count(ident)) {
                        tokColor = colType;
                    } else if (followedByScope) {
                        tokColor = colType;
                    } else if (followedByParen || localFuncs.count(ident) || headerFuncs_.count(ident)) {
                        tokColor = colFunc;
                    } else if (localMacros.count(ident) || headerMacros_.count(ident) || isAllUpperMacro(ident)) {
                        tokColor = colMacro;
                    } else if (afterMemberAccess) {
                        tokColor = colMember;
                    } else if (!ident.empty() && ident[0] >= 'A' && ident[0] <= 'Z' && ident.size() > 1) {
                        tokColor = colType;
                    }

                    fillRange(colors, start, i, tokColor);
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
        // Overtype closing delimiters / quotes
        if ((ch == U')' || ch == U']' || ch == U'}' || ch == U'>' || ch == U'"' || ch == U'\'') &&
            col < line.size() && line[col] == ch) {
            return { true, {}, 1, false };
        }

        const LexState lex = analyzeLinePrefix(line, col, allLines, row);
        if (lex.inComment) {
            return {};
        }

        // Quotes: " and '
        if (ch == U'"' || ch == U'\'') {
            if (lex.inString) {
                return {};
            }
            if (col > 0 && line[col - 1] == U'\\') {
                return {};
            }
            if (ch == U'\'' && col > 0 && (isDigit(line[col - 1]) || isIdentChar(line[col - 1]))) {
                return {}; // C++14 digit separator e.g. 1'000
            }
            if (col < line.size() && isIdentChar(line[col])) {
                return {};
            }
            return { true, std::u32string{ ch, ch }, 1, false };
        }

        if (lex.inString) {
            return {};
        }

        // Brackets: (), [], {}
        if (ch == U'(' || ch == U'[' || ch == U'{') {
            if (col < line.size() && isIdentChar(line[col])) {
                return {};
            }
            const char32_t close = (ch == U'(') ? U')' : ((ch == U'[') ? U']' : U'}');
            return { true, std::u32string{ ch, close }, 1, false };
        }

        // Contextual '<' -> '<>'
        if (ch == U'<') {
            if (shouldAutoCloseAngleBracket(line, col)) {
                return { true, U"<>", 1, false };
            }
            return {};
        }

        return {};
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        if (col == 0 || col >= line.size()) return false;
        const char32_t prev = line[col - 1];
        const char32_t next = line[col];
        return (prev == U'(' && next == U')') ||
               (prev == U'[' && next == U']') ||
               (prev == U'{' && next == U'}') ||
               (prev == U'"' && next == U'"') ||
               (prev == U'\'' && next == U'\'') ||
               (prev == U'<' && next == U'>');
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
    struct CachedHeader {
        std::filesystem::file_time_type mtime{};
        std::unordered_set<std::string> types;
        std::unordered_set<std::string> funcs;
        std::unordered_set<std::string> macros;
    };

    struct LexState {
        bool inComment = false;
        bool inString = false;
    };

    std::filesystem::path currentFilePath_;
    std::vector<std::filesystem::path> includeDirs_;
    std::string lastIncludeSignature_;
    std::unordered_set<std::string> headerTypes_;
    std::unordered_set<std::string> headerFuncs_;
    std::unordered_set<std::string> headerMacros_;

    static std::mutex& cacheMutex() {
        static std::mutex m;
        return m;
    }

    static std::unordered_map<std::string, CachedHeader>& headerCache() {
        static std::unordered_map<std::string, CachedHeader> c;
        return c;
    }

    static void fillRange(std::vector<glm::vec4>& colors, size_t start, size_t end, const glm::vec4& c) {
        const size_t clampedEnd = std::min(end, colors.size());
        for (size_t i = start; i < clampedEnd; ++i) {
            colors[i] = c;
        }
    }

    static bool isDigit(char32_t c) { return c >= U'0' && c <= U'9'; }
    static bool isIdentStart(char32_t c) {
        return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c == U'_';
    }
    static bool isIdentChar(char32_t c) { return isIdentStart(c) || isDigit(c); }
    static bool isOperatorChar(char32_t c) {
        return c == U'+' || c == U'-' || c == U'*' || c == U'/' || c == U'%' ||
               c == U'=' || c == U'!' || c == U'<' || c == U'>' || c == U'&' ||
               c == U'|' || c == U'^' || c == U'~' || c == U'?' || c == U':';
    }

    static std::string toAscii(const std::u32string& s) {
        std::string out;
        out.reserve(s.size());
        for (char32_t c : s) {
            out.push_back((c < 128) ? static_cast<char>(c) : '?');
        }
        return out;
    }

    static bool isAllUpperMacro(std::string_view s) {
        if (s.size() < 2) return false;
        bool hasAlpha = false;
        for (char c : s) {
            if (c >= 'a' && c <= 'z') return false;
            if (c >= 'A' && c <= 'Z') hasAlpha = true;
        }
        return hasAlpha;
    }

    static bool shouldAutoCloseAngleBracket(const std::u32string& line, size_t col) {
        if (col > 0 && line[col - 1] == U'<') return false; // <<
        if (col < line.size() && (line[col] == U'=' || line[col] == U'<')) return false;

        const std::u32string prefix = line.substr(0, col);
        const std::string ascii = toAscii(prefix);

        // 1. #include <
        {
            size_t ws = 0;
            while (ws < ascii.size() && (ascii[ws] == ' ' || ascii[ws] == '\t')) ++ws;
            if (ws < ascii.size() && ascii[ws] == '#') {
                if (ascii.find("include", ws + 1) != std::string::npos) {
                    return true;
                }
                return false;
            }
        }

        // 2. template< or template <
        {
            size_t end = ascii.size();
            while (end > 0 && (ascii[end - 1] == ' ' || ascii[end - 1] == '\t')) --end;
            if (end >= 8 && ascii.compare(end - 8, 8, "template") == 0) {
                if (end == 8 || !isIdentChar(static_cast<char32_t>(ascii[end - 9]))) {
                    return true;
                }
            }
        }

        // 3. Attached to identifier (e.g. vector<, static_cast<, MyClass<) without space before '<'
        if (col > 0 && isIdentChar(line[col - 1])) {
            size_t tokStart = col;
            while (tokStart > 0 && isIdentChar(line[tokStart - 1])) --tokStart;
            const std::string ident = toAscii(line.substr(tokStart, col - tokStart));
            if (ident == "operator") return false;
            if (ident.size() >= 5 && ident.compare(ident.size() - 5, 5, "_cast") == 0) return true;
            if (stdTypes().count(ident) || templateNames().count(ident)) return true;
            if (!ident.empty() && ident[0] >= 'A' && ident[0] <= 'Z') return true;
            if (tokStart >= 2 && line[tokStart - 1] == U':' && line[tokStart - 2] == U':') return true;
        }

        return false;
    }

    static LexState analyzeLinePrefix(const std::u32string& line, size_t col,
                                      const std::vector<std::u32string>& allLines, size_t row) {
        bool inBlock = false;
        const size_t scanStartRow = (row > 200) ? (row - 200) : 0;
        for (size_t r = scanStartRow; r < row; ++r) {
            const auto& l = allLines[r];
            for (size_t j = 0; j < l.size(); ++j) {
                if (!inBlock && l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'/') break;
                if (!inBlock && l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'*') {
                    inBlock = true;
                    ++j;
                } else if (inBlock && l[j] == U'*' && j + 1 < l.size() && l[j + 1] == U'/') {
                    inBlock = false;
                    ++j;
                }
            }
        }

        LexState st{};
        st.inComment = inBlock;
        bool inStr = false;
        char32_t quote = 0;

        for (size_t j = 0; j < col && j < line.size(); ++j) {
            const char32_t c = line[j];
            if (st.inComment) {
                if (c == U'*' && j + 1 < line.size() && line[j + 1] == U'/') {
                    st.inComment = false;
                    ++j;
                }
                continue;
            }
            if (inStr) {
                if (c == U'\\' && j + 1 < line.size()) {
                    ++j;
                } else if (c == quote) {
                    inStr = false;
                }
                continue;
            }
            if (c == U'/' && j + 1 < line.size() && line[j + 1] == U'/') {
                st.inComment = true;
                break;
            }
            if (c == U'/' && j + 1 < line.size() && line[j + 1] == U'*') {
                st.inComment = true;
                ++j;
                continue;
            }
            if (c == U'"' || c == U'\'') {
                inStr = true;
                quote = c;
            }
        }
        st.inString = inStr;
        return st;
    }

    void updateIncludeSymbolsIfNeeded(const std::vector<std::u32string>& lines) {
        std::vector<std::string> includes;
        std::string sig;
        const size_t limit = std::min<size_t>(lines.size(), 150);
        for (size_t r = 0; r < limit; ++r) {
            const std::string ascii = toAscii(lines[r]);
            size_t ws = 0;
            while (ws < ascii.size() && (ascii[ws] == ' ' || ascii[ws] == '\t')) ++ws;
            if (ws < ascii.size() && ascii[ws] == '#') {
                const size_t inc = ascii.find("include", ws + 1);
                if (inc != std::string::npos) {
                    const size_t q1 = ascii.find_first_of("\"<", inc + 7);
                    if (q1 != std::string::npos) {
                        const char close = (ascii[q1] == '"') ? '"' : '>';
                        const size_t q2 = ascii.find(close, q1 + 1);
                        if (q2 != std::string::npos && q2 > q1 + 1) {
                            std::string incPath = ascii.substr(q1 + 1, q2 - q1 - 1);
                            sig += incPath;
                            sig += ';';
                            includes.push_back(std::move(incPath));
                        }
                    }
                }
            }
        }

        if (sig == lastIncludeSignature_) return;
        lastIncludeSignature_ = sig;
        headerTypes_.clear();
        headerFuncs_.clear();
        headerMacros_.clear();

        for (const std::string& inc : includes) {
            const std::filesystem::path resolved = resolveIncludePath(inc);
            if (resolved.empty()) continue;
            loadHeaderSymbolsCached(resolved);
        }
    }

    std::filesystem::path resolveIncludePath(const std::string& inc) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!currentFilePath_.empty()) {
            const fs::path local = currentFilePath_.parent_path() / TextEncoding::utf8ToPath(inc);
            if (fs::is_regular_file(local, ec)) return fs::weakly_canonical(local, ec);
        }
        for (const auto& dir : includeDirs_) {
            const fs::path p = dir / TextEncoding::utf8ToPath(inc);
            if (fs::is_regular_file(p, ec)) return fs::weakly_canonical(p, ec);
        }
        return {};
    }

    void loadHeaderSymbolsCached(const std::filesystem::path& path) {
        std::error_code ec;
        const auto mtime = std::filesystem::last_write_time(path, ec);
        if (ec) return;
        const std::string key = TextEncoding::pathToUtf8(path);

        {
            std::lock_guard<std::mutex> lock(cacheMutex());
            auto it = headerCache().find(key);
            if (it != headerCache().end() && it->second.mtime == mtime) {
                headerTypes_.insert(it->second.types.begin(), it->second.types.end());
                headerFuncs_.insert(it->second.funcs.begin(), it->second.funcs.end());
                headerMacros_.insert(it->second.macros.begin(), it->second.macros.end());
                return;
            }
        }

        std::ifstream in(path, std::ios::binary);
        if (!in) return;
        std::vector<std::u32string> hLines;
        std::string line;
        while (std::getline(in, line) && hLines.size() < 6000) {
            hLines.push_back(TextEncoding::utf8ToUtf32(line));
        }

        CachedHeader parsed{};
        parsed.mtime = mtime;
        scanLocalSymbols(hLines, parsed.types, parsed.funcs, parsed.macros);

        headerTypes_.insert(parsed.types.begin(), parsed.types.end());
        headerFuncs_.insert(parsed.funcs.begin(), parsed.funcs.end());
        headerMacros_.insert(parsed.macros.begin(), parsed.macros.end());

        std::lock_guard<std::mutex> lock(cacheMutex());
        headerCache()[key] = std::move(parsed);
    }

    static void scanLocalSymbols(const std::vector<std::u32string>& lines,
                                 std::unordered_set<std::string>& outTypes,
                                 std::unordered_set<std::string>& outFuncs,
                                 std::unordered_set<std::string>& outMacros) {
        for (const auto& u32 : lines) {
            const std::string s = toAscii(u32);
            size_t ws = 0;
            while (ws < s.size() && (s[ws] == ' ' || s[ws] == '\t')) ++ws;
            if (ws >= s.size()) continue;

            if (s[ws] == '#') {
                const size_t def = s.find("define", ws + 1);
                if (def != std::string::npos) {
                    size_t m = def + 6;
                    while (m < s.size() && (s[m] == ' ' || s[m] == '\t')) ++m;
                    size_t me = m;
                    while (me < s.size() && isIdentChar(static_cast<char32_t>(s[me]))) ++me;
                    if (me > m) outMacros.insert(s.substr(m, me - m));
                }
                continue;
            }

            // class / struct / enum / using Name
            for (const char* kw : { "class ", "struct ", "enum class ", "enum ", "using " }) {
                const size_t kwLen = std::strlen(kw);
                const size_t pos = s.find(kw, ws);
                if (pos == ws || (pos != std::string::npos && pos > 0 && s[pos - 1] == ' ')) {
                    size_t t = pos + kwLen;
                    while (t < s.size() && (s[t] == ' ' || s[t] == '\t')) ++t;
                    if (t < s.size() && s.compare(t, 6, "final ") == 0) t += 6;
                    size_t te = t;
                    while (te < s.size() && isIdentChar(static_cast<char32_t>(s[te]))) ++te;
                    if (te > t) {
                        const std::string name = s.substr(t, te - t);
                        if (!keywords().count(name) && name != "namespace") {
                            outTypes.insert(name);
                        }
                    }
                }
            }

            // Function declarations/definitions: ident(...)
            const size_t paren = s.find('(');
            if (paren != std::string::npos && paren > 0) {
                size_t fe = paren;
                while (fe > 0 && (s[fe - 1] == ' ' || s[fe - 1] == '\t')) --fe;
                size_t fs = fe;
                while (fs > 0 && isIdentChar(static_cast<char32_t>(s[fs - 1]))) --fs;
                if (fe > fs) {
                    const std::string fn = s.substr(fs, fe - fs);
                    if (!keywords().count(fn) && !builtinTypes().count(fn)) {
                        outFuncs.insert(fn);
                    }
                }
            }
        }
    }

    static const std::unordered_set<std::string>& keywords() {
        static const std::unordered_set<std::string> k = {
            "alignas", "alignof", "and", "and_eq", "asm", "bitand", "bitor", "break",
            "case", "catch", "class", "compl", "concept", "const", "consteval", "constexpr",
            "constinit", "const_cast", "continue", "co_await", "co_return", "co_yield",
            "decltype", "default", "delete", "do", "dynamic_cast", "else", "enum",
            "explicit", "export", "extern", "false", "final", "for", "friend", "goto",
            "if", "import", "inline", "module", "mutable", "namespace", "new", "noexcept",
            "not", "not_eq", "nullptr", "operator", "or", "or_eq", "override", "private",
            "protected", "public", "register", "reinterpret_cast", "requires", "return",
            "sizeof", "static", "static_assert", "static_cast", "struct", "switch",
            "template", "this", "thread_local", "throw", "true", "try", "typedef",
            "typeid", "typename", "union", "using", "virtual", "volatile", "while", "xor", "xor_eq"
        };
        return k;
    }

    static const std::unordered_set<std::string>& builtinTypes() {
        static const std::unordered_set<std::string> k = {
            "auto", "bool", "char", "char8_t", "char16_t", "char32_t", "double", "float",
            "int", "long", "short", "signed", "unsigned", "void", "wchar_t",
            "size_t", "ptrdiff_t", "int8_t", "uint8_t", "int16_t", "uint16_t",
            "int32_t", "uint32_t", "int64_t", "uint64_t", "intptr_t", "uintptr_t"
        };
        return k;
    }

    static const std::unordered_set<std::string>& stdTypes() {
        static const std::unordered_set<std::string> k = {
            "std", "string", "string_view", "u32string", "u32string_view", "wstring",
            "vector", "array", "deque", "list", "map", "unordered_map", "set", "unordered_set",
            "pair", "tuple", "optional", "variant", "any", "span", "function",
            "unique_ptr", "shared_ptr", "weak_ptr", "filesystem", "path", "error_code",
            "ifstream", "ofstream", "fstream", "stringstream", "thread", "mutex",
            "lock_guard", "unique_lock", "atomic", "cout", "cerr", "cin", "endl",
            "glm", "vec2", "vec3", "vec4", "mat4"
        };
        return k;
    }

    static const std::unordered_set<std::string>& templateNames() {
        static const std::unordered_set<std::string> k = {
            "vector", "array", "map", "unordered_map", "set", "unordered_set",
            "unique_ptr", "shared_ptr", "weak_ptr", "optional", "variant", "tuple",
            "pair", "function", "span", "atomic", "lock_guard", "unique_lock",
            "basic_string", "numeric_limits", "enable_if", "is_same"
        };
        return k;
    }
};
