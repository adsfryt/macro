#pragma once

#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ShaderLanguageSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "GLSL / HLSL"; }

    bool supportsExtension(std::string_view extLower) const override {
        static const std::unordered_set<std::string_view> kExts = {
            ".glsl", ".vert", ".frag", ".comp", ".geom", ".tesc", ".tese",
            ".hlsl", ".hlsli", ".fx", ".fxh"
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

        const glm::vec4 colKeyword = hexColor(0xFF79C6);
        const glm::vec4 colType = hexColor(0x8BE9FD);
        const glm::vec4 colFunc = hexColor(0x50FA7B);
        const glm::vec4 colString = hexColor(0xF1FA8C);
        const glm::vec4 colNumber = hexColor(0xBD93F9);
        const glm::vec4 colComment = hexColor(0x6272A4);
        const glm::vec4 colSemantic = hexColor(0xFFB86C);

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
                            i += 2; inBlockComment = false; break;
                        }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colComment);
                    continue;
                }

                if (c == U'#') {
                    const size_t start = i++;
                    while (i < n && (line[i] == U' ' || line[i] == U'\t')) ++i;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    LangUtils::fillRange(colors, start, i, colKeyword);
                    continue;
                }

                if (c == U'"') {
                    const size_t start = i++;
                    while (i < n) {
                        if (line[i] == U'\\' && i + 1 < n) { i += 2; continue; }
                        if (line[i] == U'"') { ++i; break; }
                        ++i;
                    }
                    LangUtils::fillRange(colors, start, i, colString);
                    continue;
                }

                if (LangUtils::isDigit(c) || (c == U'.' && i + 1 < n && LangUtils::isDigit(line[i + 1]))) {
                    const size_t start = i;
                    while (i < n && (LangUtils::isIdentChar(line[i]) || line[i] == U'.')) ++i;
                    LangUtils::fillRange(colors, start, i, colNumber);
                    continue;
                }

                if (LangUtils::isIdentStart(c)) {
                    const size_t start = i++;
                    while (i < n && LangUtils::isIdentChar(line[i])) ++i;
                    const std::string ident = LangUtils::toAscii(line.substr(start, i - start));

                    size_t ws = i;
                    while (ws < n && line[ws] == U' ') ++ws;
                    const bool isCall = (ws < n && line[ws] == U'(');

                    glm::vec4 col = defaultColor;
                    if (keywords().count(ident)) col = colKeyword;
                    else if (types().count(ident)) col = colType;
                    else if (builtins().count(ident) || isCall) col = colFunc;
                    else if (LangUtils::isAllUpperMacro(ident) || ident.rfind("gl_", 0) == 0 || ident.rfind("SV_", 0) == 0) col = colSemantic;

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
        for (size_t j = 0; j < col && j < line.size(); ++j) {
            if (inStr) {
                if (line[j] == U'\\' && j + 1 < line.size()) { ++j; continue; }
                if (line[j] == U'"') inStr = false;
                continue;
            }
            if (line[j] == U'/' && j + 1 < line.size() && line[j + 1] == U'/') { inStrOrComment = true; break; }
            if (line[j] == U'"') inStr = true;
        }
        return LangUtils::simpleBracketQuotePair(ch, line, col, inStrOrComment || inStr, false);
    }

    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col]);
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
    static const std::unordered_set<std::string>& keywords() {
        static const std::unordered_set<std::string> k = {
            "in", "out", "inout", "uniform", "layout", "location", "binding", "set",
            "const", "struct", "cbuffer", "tbuffer", "register", "packoffset",
            "if", "else", "for", "while", "do", "switch", "case", "default",
            "break", "continue", "return", "discard", "true", "false", "static",
            "groupshared", "shared", "flat", "noperspective", "smooth", "centroid"
        };
        return k;
    }

    static const std::unordered_set<std::string>& types() {
        static const std::unordered_set<std::string> k = {
            "void", "bool", "int", "uint", "float", "double", "half",
            "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4", "uvec2", "uvec3", "uvec4",
            "mat2", "mat3", "mat4", "sampler2D", "sampler3D", "samplerCube", "texture2D",
            "float2", "float3", "float4", "int2", "int3", "int4", "uint2", "uint3", "uint4",
            "float2x2", "float3x3", "float4x4", "Texture2D", "SamplerState", "RWTexture2D"
        };
        return k;
    }

    static const std::unordered_set<std::string>& builtins() {
        static const std::unordered_set<std::string> k = {
            "texture", "texelFetch", "normalize", "length", "dot", "cross", "reflect",
            "refract", "mix", "lerp", "clamp", "saturate", "smoothstep", "step",
            "min", "max", "abs", "sign", "floor", "ceil", "fract", "mod", "fmod",
            "pow", "exp", "log", "sqrt", "inversesqrt", "rsqrt", "sin", "cos", "tan",
            "asin", "acos", "atan", "ddx", "ddy", "dFdx", "dFdy", "mul"
        };
        return k;
    }
};
