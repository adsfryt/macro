#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class AsmLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "Assembler"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".asm", ".s", ".inc", ".nasm", ".masm"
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

        const glm::vec4 colInstr = hexColor(0xFF79C6);
        const glm::vec4 colReg = hexColor(0x8BE9FD);
        const glm::vec4 colLabel = hexColor(0x50FA7B);
        const glm::vec4 colDir = hexColor(0xFFB86C);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
        const glm::vec4 colComment = hexColor(0x6272A4);

        for (size_t row = 0; row < lines.size(); ++row) {
            const std::u32string& line = lines[row];
            auto& colors = outColors[row];
            const size_t n = line.size();
            size_t i = 0;

            while (i < n) {
                const char32_t c = line[i];

                if (c == U';' || c == U'#') {
                    LangUtils::fillRange(colors, i, n, colComment);
                    break;
                }

                if (c == U'"' || c == U'\'') {
                    const char32_t q = c;
                    const size_t start = i++;
                    while (i < n && line[i] != q) ++i;
                    if (i < n) ++i;
                    LangUtils::fillRange(colors, start, i, colString);
                    continue;
                }

                if (LangUtils::isDigit(c)) {
                    const size_t start = i;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    LangUtils::fillRange(colors, start, i, colNumber);
                    continue;
                }

                if (LangUtils::isIdentStart(c) || c == U'.') {
                    const size_t start = i++;
                    while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'.')) ++i;

                    if (i < n && line[i] == U':') {
                        ++i;
                        LangUtils::fillRange(colors, start, i, colLabel);
                        continue;
                    }

                    const std::string word = LangUtils::toLowerAscii(LangUtils::toAscii(line.substr(start, i - start)));
                    glm::vec4 col = defaultColor;
                    if (word[0] == '.' || directives().count(word)) col = colDir;
                    else if (registers().count(word)) col = colReg;
                    else if (instructions().count(word)) col = colInstr;

                    LangUtils::fillRange(colors, start, i, col);
                    continue;
                }

                ++i;
            }
        }
    }

    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& /*allLines*/, size_t /*row*/) const override {
        bool inStrOrComment = false;
        bool inStr = false;
        char32_t q = 0;
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inStr) { if (line[j] == q) inStr = false; continue; }
            if (line[j] == U';' || line[j] == U'#') { inStrOrComment = true; break; }
            if (line[j] == U'"' || line[j] == U'\'') { inStr = true; q = line[j]; }
        }
        return LangUtils::simpleBracketQuotePair(ch, line, col, inStrOrComment || inStr, false);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col]);
    }

    CommentStyle commentStyle() const override { return { ";", "", "" }; }

private:
    static const std::unordered_set<std::string>& instructions() {
        static const std::unordered_set<std::string> k = {
            "mov", "lea", "push", "pop", "add", "sub", "mul", "imul", "div", "idiv",
            "inc", "dec", "and", "or", "xor", "not", "neg", "shl", "shr", "sar",
            "cmp", "test", "jmp", "je", "jne", "jz", "jnz", "jg", "jge", "jl", "jle",
            "call", "ret", "syscall", "int", "nop", "hlt", "loop", "xchg", "movzx", "movsx"
        };
        return k;
    }

    static const std::unordered_set<std::string>& registers() {
        static const std::unordered_set<std::string> k = {
            "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp",
            "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15",
            "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp",
            "ax", "bx", "cx", "dx", "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh",
            "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7"
        };
        return k;
    }

    static const std::unordered_set<std::string>& directives() {
        static const std::unordered_set<std::string> k = {
            "section", "segment", "global", "extern", "bits", "db", "dw", "dd", "dq",
            "resb", "resw", "resd", "resq", "equ", "proc", "endp", "byte", "word", "dword", "qword", "ptr"
        };
        return k;
    }
};
