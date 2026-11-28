#pragma once

#include <glm/glm.hpp>
#include "stb_truetype.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

inline glm::vec4 hexColor(uint32_t rgb, float alpha = 1.0f) {
    return glm::vec4(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        alpha
    );
}

namespace TextEncoding {

inline std::u32string utf8ToUtf32(std::string_view utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    size_t i = 0;
    const size_t n = utf8.size();
    while (i < n) {
        uint8_t c = static_cast<uint8_t>(utf8[i]);
        char32_t cp = 0;
        size_t extra = 0;
        if (c < 0x80) {
            cp = c;
            extra = 0;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        if (i + extra >= n) {
            break;
        }
        bool valid = true;
        for (size_t j = 1; j <= extra; ++j) {
            uint8_t cont = static_cast<uint8_t>(utf8[i + j]);
            if ((cont & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (cont & 0x3F);
        }
        if (valid) {
            if (cp != 0xFEFF) {
                out.push_back(cp);
            }
            i += 1 + extra;
        } else {
            ++i;
        }
    }
    return out;
}

inline std::string utf32ToUtf8(std::u32string_view utf32) {
    std::string out;
    out.reserve(utf32.size());
    for (char32_t cp : utf32) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

inline std::string pathToUtf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

inline std::filesystem::path utf8ToPath(std::string_view utf8) {
    return std::filesystem::path(std::u8string(
        reinterpret_cast<const char8_t*>(utf8.data()),
        utf8.size()
    ));
}

} // namespace TextEncoding

struct GlyphInfo {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
    float xadvance = 0.0f;
};

class FontAtlas {
public:
    bool loadFromFile(const std::string& relativePath, float pixelHeight) {
        namespace fs = std::filesystem;
        const std::vector<fs::path> candidates = {
            fs::path(relativePath),
            fs::path("macro") / relativePath,
            fs::path("..") / "macro" / relativePath,
            fs::path("..") / ".." / "macro" / relativePath
        };

        fs::path resolved;
        for (const auto& p : candidates) {
            if (fs::exists(p)) {
                resolved = p;
                break;
            }
        }
        if (resolved.empty()) {
            return false;
        }

        std::ifstream file(resolved, std::ios::binary | std::ios::ate);
        if (!file) {
            return false;
        }
        const std::streamsize size = file.tellg();
        file.seekg(0, std::ios::beg);
        std::vector<uint8_t> ttfData(static_cast<size_t>(size));
        if (!file.read(reinterpret_cast<char*>(ttfData.data()), size)) {
            return false;
        }

        stbtt_fontinfo fontInfo{};
        if (!stbtt_InitFont(&fontInfo, ttfData.data(), stbtt_GetFontOffsetForIndex(ttfData.data(), 0))) {
            return false;
        }

        const float scale = stbtt_ScaleForPixelHeight(&fontInfo, pixelHeight);
        int rawAscent = 0, rawDescent = 0, rawLineGap = 0;
        stbtt_GetFontVMetrics(&fontInfo, &rawAscent, &rawDescent, &rawLineGap);
        ascent_ = static_cast<float>(rawAscent) * scale;
        descent_ = static_cast<float>(rawDescent) * scale;
        lineHeight_ = static_cast<float>(rawAscent - rawDescent + rawLineGap) * scale;
        pixelHeight_ = pixelHeight;

        width_ = 1024;
        height_ = 1024;
        constexpr int kReservedTopRows = 4;
        pixels_.assign(static_cast<size_t>(width_) * height_, 0);

        // Reserve top-left 4x4 texels as solid white for solid UI rectangles.
        for (int y = 0; y < kReservedTopRows; ++y) {
            for (int x = 0; x < 4; ++x) {
                pixels_[static_cast<size_t>(y) * width_ + x] = 255;
            }
        }

        constexpr int kAsciiStart = 0x0020;
        constexpr int kAsciiCount = 0x007E - 0x0020 + 1;
        constexpr int kCyrillicStart = 0x0400;
        constexpr int kCyrillicCount = 0x04FF - 0x0400 + 1;
        constexpr int kPunctStart = 0x2013;
        constexpr int kPunctCount = 0x2026 - 0x2013 + 1;
        constexpr int kBoxStart = 0x2500;
        constexpr int kBoxCount = 0x257F - 0x2500 + 1;

        std::vector<stbtt_packedchar> asciiChars(kAsciiCount);
        std::vector<stbtt_packedchar> cyrillicChars(kCyrillicCount);
        std::vector<stbtt_packedchar> punctChars(kPunctCount);
        std::vector<stbtt_packedchar> boxChars(kBoxCount);

        stbtt_pack_range ranges[4]{};
        ranges[0].font_size = pixelHeight;
        ranges[0].first_unicode_codepoint_in_range = kAsciiStart;
        ranges[0].num_chars = kAsciiCount;
        ranges[0].chardata_for_range = asciiChars.data();

        ranges[1].font_size = pixelHeight;
        ranges[1].first_unicode_codepoint_in_range = kCyrillicStart;
        ranges[1].num_chars = kCyrillicCount;
        ranges[1].chardata_for_range = cyrillicChars.data();

        ranges[2].font_size = pixelHeight;
        ranges[2].first_unicode_codepoint_in_range = kPunctStart;
        ranges[2].num_chars = kPunctCount;
        ranges[2].chardata_for_range = punctChars.data();

        ranges[3].font_size = pixelHeight;
        ranges[3].first_unicode_codepoint_in_range = kBoxStart;
        ranges[3].num_chars = kBoxCount;
        ranges[3].chardata_for_range = boxChars.data();

        stbtt_pack_context packCtx{};
        uint8_t* packStart = pixels_.data() + static_cast<size_t>(kReservedTopRows) * width_;
        if (!stbtt_PackBegin(&packCtx, packStart, width_, height_ - kReservedTopRows, width_, 1, nullptr)) {
            return false;
        }
        stbtt_PackSetOversampling(&packCtx, 2, 2);
        stbtt_PackFontRanges(&packCtx, ttfData.data(), 0, ranges, 4);
        stbtt_PackEnd(&packCtx);

        glyphs_.clear();
        auto storeRange = [&](int firstCp, int count, const std::vector<stbtt_packedchar>& data) {
            for (int i = 0; i < count; ++i) {
                const stbtt_packedchar& pc = data[static_cast<size_t>(i)];
                GlyphInfo g{};
                g.x0 = pc.xoff;
                g.y0 = pc.yoff;
                g.x1 = pc.xoff2;
                g.y1 = pc.yoff2;
                g.u0 = static_cast<float>(pc.x0) / static_cast<float>(width_);
                g.v0 = static_cast<float>(pc.y0 + kReservedTopRows) / static_cast<float>(height_);
                g.u1 = static_cast<float>(pc.x1) / static_cast<float>(width_);
                g.v1 = static_cast<float>(pc.y1 + kReservedTopRows) / static_cast<float>(height_);
                g.xadvance = pc.xadvance;
                glyphs_[static_cast<uint32_t>(firstCp + i)] = g;
            }
        };

        storeRange(kAsciiStart, kAsciiCount, asciiChars);
        storeRange(kCyrillicStart, kCyrillicCount, cyrillicChars);
        storeRange(kPunctStart, kPunctCount, punctChars);
        storeRange(kBoxStart, kBoxCount, boxChars);

        if (const GlyphInfo* space = getGlyph(' ')) {
            charAdvance_ = space->xadvance;
        } else {
            charAdvance_ = pixelHeight * 0.6f;
        }
        return true;
    }

    const GlyphInfo* getGlyph(uint32_t codepoint) const {
        auto it = glyphs_.find(codepoint);
        if (it != glyphs_.end()) {
            return &it->second;
        }
        auto fallback = glyphs_.find('?');
        return (fallback != glyphs_.end()) ? &fallback->second : nullptr;
    }

    glm::vec2 whiteUV() const {
        return glm::vec2(2.0f / static_cast<float>(width_), 2.0f / static_cast<float>(height_));
    }

    int width() const { return width_; }
    int height() const { return height_; }
    float pixelHeight() const { return pixelHeight_; }
    float ascent() const { return ascent_; }
    float descent() const { return descent_; }
    float lineHeight() const { return lineHeight_; }
    float charAdvance() const { return charAdvance_; }
    const std::vector<uint8_t>& pixels() const { return pixels_; }

private:
    int width_ = 0;
    int height_ = 0;
    float pixelHeight_ = 0.0f;
    float ascent_ = 0.0f;
    float descent_ = 0.0f;
    float lineHeight_ = 0.0f;
    float charAdvance_ = 0.0f;
    std::vector<uint8_t> pixels_;
    std::unordered_map<uint32_t, GlyphInfo> glyphs_;
};
