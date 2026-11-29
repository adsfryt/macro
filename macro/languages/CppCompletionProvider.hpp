#pragma once

#include "languages/ICompletionProvider.hpp"
#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class CppCompletionProvider final : public ICompletionProvider {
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
        lastIncludeSig_.clear();
    }

    std::vector<CompletionItem> getCompletions(const std::vector<std::u32string>& lines,
                                               size_t row,
                                               size_t col,
                                               bool explicitTrigger,
                                               std::string& outPrefix) override {
        outPrefix.clear();
        if (row >= lines.size()) return {};
        const auto& line = lines[row];
        const size_t c = std::min(col, line.size());

        if (isInsideCommentOrString(line, c, lines, row)) {
            return {};
        }

        // Extract identifier prefix before caret
        size_t pStart = c;
        while (pStart > 0 && LangUtils::isIdentChar(line[pStart - 1])) --pStart;
        outPrefix = LangUtils::toAscii(line.substr(pStart, c - pStart));

        // Detect member access ('.' or '->') or scope ('::')
        bool isMemberAccess = false;
        bool isScopeAccess = false;
        std::string ownerIdent;

        if (pStart > 0 && line[pStart - 1] == U'.') {
            isMemberAccess = true;
            ownerIdent = extractIdentBefore(line, pStart - 1);
        } else if (pStart >= 2 && line[pStart - 2] == U'-' && line[pStart - 1] == U'>') {
            isMemberAccess = true;
            ownerIdent = extractIdentBefore(line, pStart - 2);
        } else if (pStart >= 2 && line[pStart - 2] == U':' && line[pStart - 1] == U':') {
            isScopeAccess = true;
            ownerIdent = extractIdentBefore(line, pStart - 2);
        }

        if (!explicitTrigger && outPrefix.empty() && !isMemberAccess && !isScopeAccess) {
            return {};
        }

        updateIncludeSymbols(lines);
        SymbolTable localSyms;
        scanDocumentSymbols(lines, row, localSyms);

        std::vector<CompletionItem> candidates;
        std::unordered_set<std::string> seenLabels;
        auto addCand = [&](const std::string& label, const std::string& insertText,
                           const std::string& detail, CompletionKind kind) {
            if (label.empty()) return;
            const std::string key = label + "#" + std::to_string(static_cast<int>(kind));
            if (seenLabels.count(key)) return;
            seenLabels.insert(key);
            candidates.push_back({ label, insertText, detail, kind });
        };

        if (isMemberAccess) {
            std::string ownerType;
            auto vtIt = localSyms.varTypes.find(ownerIdent);
            if (vtIt != localSyms.varTypes.end()) {
                ownerType = vtIt->second;
            }
            if (!ownerType.empty()) {
                auto addMembersFrom = [&](const SymbolTable& st) {
                    auto it = st.classMembers.find(ownerType);
                    if (it != st.classMembers.end()) {
                        for (const auto& m : it->second) {
                            addCand(m.name, m.isMethod ? (m.name + "($0)") : m.name,
                                    m.isMethod ? (ownerType + "::method") : (ownerType + "::field"),
                                    m.isMethod ? CompletionKind::Method : CompletionKind::Variable);
                        }
                    }
                };
                addMembersFrom(localSyms);
                addMembersFrom(headerSyms_);
            }
            // Also offer all known methods/fields if type wasn't resolved
            if (candidates.empty()) {
                auto addAllMembers = [&](const SymbolTable& st) {
                    for (const auto& [cls, members] : st.classMembers) {
                        for (const auto& m : members) {
                            addCand(m.name, m.isMethod ? (m.name + "($0)") : m.name,
                                    cls, m.isMethod ? CompletionKind::Method : CompletionKind::Variable);
                        }
                    }
                };
                addAllMembers(localSyms);
                addAllMembers(headerSyms_);
                for (const char* stlM : { "size", "empty", "clear", "push_back", "emplace_back", "pop_back",
                                          "begin", "end", "find", "substr", "c_str", "data", "at", "insert", "erase" }) {
                    addCand(stlM, std::string(stlM) + "($0)", "std", CompletionKind::Method);
                }
            }
        } else if (isScopeAccess) {
            if (ownerIdent == "std") {
                for (const char* t : stdTypes()) addCand(t, t, "std", CompletionKind::Type);
                for (const char* f : stdFuncs()) addCand(f, std::string(f) + "($0)", "std", CompletionKind::Function);
            } else {
                auto addScopeFrom = [&](const SymbolTable& st) {
                    auto it = st.classMembers.find(ownerIdent);
                    if (it != st.classMembers.end()) {
                        for (const auto& m : it->second) {
                            addCand(m.name, m.isMethod ? (m.name + "($0)") : m.name,
                                    ownerIdent, m.isMethod ? CompletionKind::Method : CompletionKind::Variable);
                        }
                    }
                };
                addScopeFrom(localSyms);
                addScopeFrom(headerSyms_);
            }
        } else {
            // Variables
            for (const auto& [vName, vType] : localSyms.varTypes) {
                addCand(vName, vName, vType.empty() ? "var" : vType, CompletionKind::Variable);
            }
            // Local + Header Functions
            for (const auto& f : localSyms.funcs) addCand(f, f + "($0)", "func", CompletionKind::Function);
            for (const auto& f : headerSyms_.funcs) addCand(f, f + "($0)", "include", CompletionKind::Function);
            // Local + Header Types
            for (const auto& t : localSyms.types) addCand(t, t, "type", CompletionKind::Type);
            for (const auto& t : headerSyms_.types) addCand(t, t, "include", CompletionKind::Type);
            // Macros
            for (const auto& m : localSyms.macros) addCand(m, m, "macro", CompletionKind::Macro);
            for (const auto& m : headerSyms_.macros) addCand(m, m, "include", CompletionKind::Macro);
            // Snippets (built-in + custom user project snippets)
            for (const auto& s : customSnippets_) {
                addCand(s.label, s.insertText, s.detail.empty() ? "snippet" : s.detail, CompletionKind::Snippet);
            }
            for (const auto& s : builtinSnippets()) {
                addCand(s.label, s.insertText, s.detail, CompletionKind::Snippet);
            }
            // Built-in & std:: types
            for (const char* t : builtinTypes()) addCand(t, t, "type", CompletionKind::Type);
            for (const char* t : stdTypes()) addCand(t, std::string("std::") + t, "std", CompletionKind::Type);
            // Keywords
            for (const char* kw : keywords()) addCand(kw, kw, "keyword", CompletionKind::Keyword);
        }

        // Filter & rank by outPrefix
        const std::string lowerPref = LangUtils::toLowerAscii(outPrefix);
        std::vector<CompletionItem> exactPrefix;
        std::vector<CompletionItem> subMatch;

        for (auto& item : candidates) {
            if (lowerPref.empty()) {
                exactPrefix.push_back(std::move(item));
                continue;
            }
            const std::string lowerLbl = LangUtils::toLowerAscii(item.label);
            if (lowerLbl.rfind(lowerPref, 0) == 0) {
                exactPrefix.push_back(std::move(item));
            } else if (lowerLbl.find(lowerPref) != std::string::npos) {
                subMatch.push_back(std::move(item));
            }
        }

        exactPrefix.insert(exactPrefix.end(),
                           std::make_move_iterator(subMatch.begin()),
                           std::make_move_iterator(subMatch.end()));
        if (exactPrefix.size() > 64) exactPrefix.resize(64);
        return exactPrefix;
    }

private:
    struct MemberInfo {
        std::string name;
        bool isMethod = false;
    };

    struct SymbolTable {
        std::unordered_set<std::string> types;
        std::unordered_set<std::string> funcs;
        std::unordered_set<std::string> macros;
        std::unordered_map<std::string, std::string> varTypes;
        std::unordered_map<std::string, std::vector<MemberInfo>> classMembers;
    };

    struct CachedHeader {
        std::filesystem::file_time_type mtime{};
        SymbolTable syms;
        std::vector<std::string> subIncludes;
    };

    std::filesystem::path currentFilePath_;
    std::vector<std::filesystem::path> includeDirs_;
    std::string lastIncludeSig_;
    SymbolTable headerSyms_;

    static std::mutex& cacheMutex() {
        static std::mutex m;
        return m;
    }

    static std::unordered_map<std::string, CachedHeader>& headerCache() {
        static std::unordered_map<std::string, CachedHeader> c;
        return c;
    }

    static std::string extractIdentBefore(const std::u32string& line, size_t endPos) {
        size_t i = endPos;
        while (i > 0 && (line[i - 1] == U' ' || line[i - 1] == U'\t')) --i;
        size_t s = i;
        while (s > 0 && LangUtils::isIdentChar(line[s - 1])) --s;
        return LangUtils::toAscii(line.substr(s, i - s));
    }

    static bool isInsideCommentOrString(const std::u32string& line, size_t col,
                                        const std::vector<std::u32string>& allLines, size_t row) {
        bool inBlock = false;
        const size_t startRow = (row > 150) ? (row - 150) : 0;
        for (size_t r = startRow; r < row; ++r) {
            const auto& l = allLines[r];
            for (size_t j = 0; j < l.size(); ++j) {
                if (!inBlock && l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'/') break;
                if (!inBlock && l[j] == U'/' && j + 1 < l.size() && l[j + 1] == U'*') { inBlock = true; ++j; }
                else if (inBlock && l[j] == U'*' && j + 1 < l.size() && l[j + 1] == U'/') { inBlock = false; ++j; }
            }
        }
        bool inStr = false;
        char32_t q = 0;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inBlock) {
                if (line[j] == U'*' && j + 1 < line.size() && line[j + 1] == U'/') { inBlock = false; ++j; }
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

    static std::vector<std::string> extractIncludes(const std::vector<std::u32string>& lines) {
        std::vector<std::string> out;
        const size_t limit = std::min<size_t>(lines.size(), 150);
        for (size_t r = 0; r < limit; ++r) {
            const std::string ascii = LangUtils::toAscii(lines[r]);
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
                            out.push_back(ascii.substr(q1 + 1, q2 - q1 - 1));
                        }
                    }
                }
            }
        }
        return out;
    }

    void updateIncludeSymbols(const std::vector<std::u32string>& lines) {
        const auto includes = extractIncludes(lines);
        std::string sig;
        for (const auto& inc : includes) sig += inc + ";";
        if (sig == lastIncludeSig_) return;
        lastIncludeSig_ = sig;
        headerSyms_ = SymbolTable{};

        std::unordered_set<std::string> visited;
        for (const auto& inc : includes) {
            loadHeaderRecursive(inc, currentFilePath_, 0, visited);
        }
    }

    std::filesystem::path resolveIncludePath(const std::string& inc, const std::filesystem::path& fromFile) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fromFile.empty()) {
            const fs::path local = fromFile.parent_path() / TextEncoding::utf8ToPath(inc);
            if (fs::is_regular_file(local, ec)) return fs::weakly_canonical(local, ec);
        }
        for (const auto& dir : includeDirs_) {
            const fs::path p = dir / TextEncoding::utf8ToPath(inc);
            if (fs::is_regular_file(p, ec)) return fs::weakly_canonical(p, ec);
        }
        return {};
    }

    void loadHeaderRecursive(const std::string& inc, const std::filesystem::path& fromFile,
                             int depth, std::unordered_set<std::string>& visited) {
        if (depth > 2) return;
        const auto path = resolveIncludePath(inc, fromFile);
        if (path.empty()) return;
        const std::string key = TextEncoding::pathToUtf8(path);
        if (visited.count(key)) return;
        visited.insert(key);

        std::error_code ec;
        const auto mtime = std::filesystem::last_write_time(path, ec);
        if (ec) return;

        CachedHeader parsed;
        bool cacheHit = false;
        {
            std::lock_guard<std::mutex> lock(cacheMutex());
            auto it = headerCache().find(key);
            if (it != headerCache().end() && it->second.mtime == mtime) {
                parsed = it->second;
                cacheHit = true;
            }
        }

        if (!cacheHit) {
            std::ifstream in(path, std::ios::binary);
            if (!in) return;
            std::vector<std::u32string> hLines;
            std::string line;
            while (std::getline(in, line) && hLines.size() < 6000) {
                hLines.push_back(TextEncoding::utf8ToUtf32(line));
            }
            parsed.mtime = mtime;
            parsed.subIncludes = extractIncludes(hLines);
            scanDocumentSymbols(hLines, hLines.size(), parsed.syms);

            std::lock_guard<std::mutex> lock(cacheMutex());
            headerCache()[key] = parsed;
        }

        headerSyms_.types.insert(parsed.syms.types.begin(), parsed.syms.types.end());
        headerSyms_.funcs.insert(parsed.syms.funcs.begin(), parsed.syms.funcs.end());
        headerSyms_.macros.insert(parsed.syms.macros.begin(), parsed.syms.macros.end());
        for (const auto& [cls, members] : parsed.syms.classMembers) {
            auto& dst = headerSyms_.classMembers[cls];
            dst.insert(dst.end(), members.begin(), members.end());
        }

        for (const auto& sub : parsed.subIncludes) {
            loadHeaderRecursive(sub, path, depth + 1, visited);
        }
    }

    static void scanDocumentSymbols(const std::vector<std::u32string>& lines, size_t maxRow, SymbolTable& out) {
        std::string currentClass;
        int braceDepth = 0;
        int classBraceDepth = -1;

        for (size_t r = 0; r < lines.size(); ++r) {
            const std::string s = LangUtils::toAscii(lines[r]);
            size_t ws = 0;
            while (ws < s.size() && (s[ws] == ' ' || s[ws] == '\t')) ++ws;
            if (ws >= s.size()) continue;

            if (s[ws] == '#') {
                const size_t def = s.find("define", ws + 1);
                if (def != std::string::npos) {
                    size_t m = def + 6;
                    while (m < s.size() && (s[m] == ' ' || s[m] == '\t')) ++m;
                    size_t me = m;
                    while (me < s.size() && LangUtils::isIdentChar(static_cast<char32_t>(s[me]))) ++me;
                    if (me > m) out.macros.insert(s.substr(m, me - m));
                }
                continue;
            }

            if (s.compare(ws, 2, "//") == 0) continue;

            // Detect class / struct / enum / using
            for (const char* kw : { "class ", "struct ", "enum class ", "enum ", "using " }) {
                const size_t kwLen = std::strlen(kw);
                const size_t pos = s.find(kw, ws);
                if (pos == ws || (pos != std::string::npos && pos > 0 && s[pos - 1] == ' ')) {
                    size_t t = pos + kwLen;
                    while (t < s.size() && (s[t] == ' ' || s[t] == '\t')) ++t;
                    if (t < s.size() && s.compare(t, 6, "final ") == 0) t += 6;
                    size_t te = t;
                    while (te < s.size() && LangUtils::isIdentChar(static_cast<char32_t>(s[te]))) ++te;
                    if (te > t) {
                        const std::string name = s.substr(t, te - t);
                        if (name != "namespace") {
                            out.types.insert(name);
                            if ((std::string_view(kw) == "class " || std::string_view(kw) == "struct ") &&
                                s.find(';', te) == std::string::npos) {
                                currentClass = name;
                                classBraceDepth = braceDepth;
                            }
                        }
                    }
                }
            }

            // Function / method declaration or definition
            const size_t paren = s.find('(');
            if (paren != std::string::npos && paren > 0) {
                size_t fe = paren;
                while (fe > 0 && (s[fe - 1] == ' ' || s[fe - 1] == '\t')) --fe;
                size_t fs = fe;
                while (fs > 0 && LangUtils::isIdentChar(static_cast<char32_t>(s[fs - 1]))) --fs;
                if (fe > fs) {
                    const std::string fn = s.substr(fs, fe - fs);
                    if (!isKeyword(fn)) {
                        if (!currentClass.empty() && braceDepth > classBraceDepth) {
                            out.classMembers[currentClass].push_back({ fn, true });
                        } else {
                            out.funcs.insert(fn);
                        }
                    }
                }
            }

            // Simple variable / field declarations up to maxRow (for variable completions)
            if (r <= maxRow) {
                extractVarDecls(s, ws, currentClass, braceDepth > classBraceDepth, out);
            }

            for (char ch : s) {
                if (ch == '{') ++braceDepth;
                else if (ch == '}') {
                    --braceDepth;
                    if (!currentClass.empty() && braceDepth <= classBraceDepth) {
                        currentClass.clear();
                        classBraceDepth = -1;
                    }
                }
            }
        }
    }

    static void extractVarDecls(const std::string& s, size_t ws,
                                const std::string& currentClass, bool insideClass, SymbolTable& out) {
        if (s.find("return ") == ws || s.find("if") == ws || s.find("while") == ws || s.find("else") == ws) return;
        const size_t eq = s.find('=');
        const size_t semi = s.find(';');
        const size_t endLimit = (eq != std::string::npos) ? eq : semi;
        if (endLimit == std::string::npos || endLimit <= ws) return;
        if (s.find('(') < endLimit) return; // skip function calls/prototypes

        // Walk backwards from endLimit to get varName, then typeName before it
        size_t ve = endLimit;
        while (ve > ws && (s[ve - 1] == ' ' || s[ve - 1] == '\t')) --ve;
        size_t vs = ve;
        while (vs > ws && LangUtils::isIdentChar(static_cast<char32_t>(s[vs - 1]))) --vs;
        if (ve == vs) return;
        const std::string varName = s.substr(vs, ve - vs);
        if (isKeyword(varName)) return;

        size_t te = vs;
        while (te > ws && (s[te - 1] == ' ' || s[te - 1] == '\t' || s[te - 1] == '*' || s[te - 1] == '&' || s[te - 1] == '>')) {
            if (s[te - 1] == '>') {
                while (te > ws && s[te - 1] != '<') --te;
                if (te > ws) --te;
                break;
            }
            --te;
        }
        size_t ts = te;
        while (ts > ws && LangUtils::isIdentChar(static_cast<char32_t>(s[ts - 1]))) --ts;
        const std::string typeName = (te > ts) ? s.substr(ts, te - ts) : "";

        if (insideClass && !currentClass.empty()) {
            out.classMembers[currentClass].push_back({ varName, false });
        } else if (!typeName.empty() && typeName != "return" && typeName != "using") {
            out.varTypes[varName] = typeName;
        }
    }

    static bool isKeyword(const std::string& w) {
        for (const char* kw : keywords()) {
            if (w == kw) return true;
        }
        return false;
    }

    static const std::vector<CompletionItem>& builtinSnippets() {
        static const std::vector<CompletionItem> k = {
            { "for", "for (size_t i = 0; i < $0; ++i) {\n    \n}", "snippet", CompletionKind::Snippet },
            { "forr", "for (const auto& item : $0) {\n    \n}", "range-for", CompletionKind::Snippet },
            { "while", "while ($0) {\n    \n}", "snippet", CompletionKind::Snippet },
            { "if", "if ($0) {\n    \n}", "snippet", CompletionKind::Snippet },
            { "ifelse", "if ($0) {\n    \n} else {\n    \n}", "snippet", CompletionKind::Snippet },
            { "switch", "switch ($0) {\n    case 0:\n        break;\n    default:\n        break;\n}", "snippet", CompletionKind::Snippet },
            { "class", "class $0 {\npublic:\n    \nprivate:\n    \n};", "snippet", CompletionKind::Snippet },
            { "struct", "struct $0 {\n    \n};", "snippet", CompletionKind::Snippet },
            { "try", "try {\n    $0\n} catch (const std::exception& e) {\n    \n}", "snippet", CompletionKind::Snippet },
            { "main", "int main() {\n    $0\n    return 0;\n}", "snippet", CompletionKind::Snippet }
        };
        return k;
    }

    static const std::vector<const char*>& keywords() {
        static const std::vector<const char*> k = {
            "auto", "bool", "break", "case", "catch", "class", "const", "constexpr",
            "const_cast", "continue", "default", "delete", "do", "dynamic_cast",
            "else", "enum", "explicit", "export", "extern", "false", "final",
            "for", "friend", "goto", "if", "inline", "mutable", "namespace",
            "new", "noexcept", "nullptr", "operator", "override", "private",
            "protected", "public", "reinterpret_cast", "requires", "return",
            "sizeof", "static", "static_assert", "static_cast", "struct",
            "switch", "template", "this", "throw", "true", "try", "typedef",
            "typename", "union", "using", "virtual", "volatile", "while"
        };
        return k;
    }

    static const std::vector<const char*>& builtinTypes() {
        static const std::vector<const char*> k = {
            "void", "int", "size_t", "float", "double", "char", "char32_t",
            "uint8_t", "uint16_t", "uint32_t", "uint64_t",
            "int8_t", "int16_t", "int32_t", "int64_t"
        };
        return k;
    }

    static const std::vector<const char*>& stdTypes() {
        static const std::vector<const char*> k = {
            "string", "string_view", "u32string", "vector", "array", "map",
            "unordered_map", "set", "unordered_set", "pair", "tuple",
            "unique_ptr", "shared_ptr", "optional", "variant", "function",
            "filesystem", "ifstream", "ofstream", "thread", "mutex", "cout", "cerr", "endl"
        };
        return k;
    }

    static const std::vector<const char*>& stdFuncs() {
        static const std::vector<const char*> k = {
            "make_unique", "make_shared", "move", "forward", "min", "max", "clamp", "sort", "find"
        };
        return k;
    }
};
