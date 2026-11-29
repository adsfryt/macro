#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef APIENTRY
#undef APIENTRY
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

enum class FileEncoding {
    Utf8,
    Utf8Bom,
    Win1251,
    Cp866,
    Utf16Le,
    Utf16Be
};

enum class LineEnding {
    Lf,
    Crlf
};

namespace FileEncodingUtils {

inline const char* encodingLabel(FileEncoding enc) {
    switch (enc) {
    case FileEncoding::Utf8: return "UTF-8";
    case FileEncoding::Utf8Bom: return "UTF-8 BOM";
    case FileEncoding::Win1251: return "Win-1251";
    case FileEncoding::Cp866: return "CP866";
    case FileEncoding::Utf16Le: return "UTF-16 LE";
    case FileEncoding::Utf16Be: return "UTF-16 BE";
    }
    return "UTF-8";
}

inline const char* lineEndingLabel(LineEnding le) {
    return (le == LineEnding::Crlf) ? "CRLF" : "LF";
}

inline bool isValidUtf8Bytes(std::string_view s) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        size_t extra = 0;
        if (c < 0x80) extra = 0;
        else if ((c & 0xE0) == 0xC0) { if ((c & 0x1E) == 0) return false; extra = 1; }
        else if ((c & 0xF0) == 0xE0) extra = 2;
        else if ((c & 0xF8) == 0xF0 && c <= 0xF4) extra = 3;
        else return false;
        if (i + extra >= n) return false;
        for (size_t j = 1; j <= extra; ++j) {
            if ((static_cast<uint8_t>(s[i + j]) & 0xC0) != 0x80) return false;
        }
        i += 1 + extra;
    }
    return true;
}

inline std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::wstring utf8ToWide(std::string_view u8) {
    if (u8.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, u8.data(), static_cast<int>(u8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u8.data(), static_cast<int>(u8.size()), out.data(), len);
    return out;
}

inline std::string codepageToUtf8(std::string_view raw, UINT cp) {
    if (raw.empty()) return {};
    const int wLen = MultiByteToWideChar(cp, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (wLen <= 0) return std::string(raw);
    std::wstring wide(static_cast<size_t>(wLen), L'\0');
    MultiByteToWideChar(cp, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wLen);
    return wideToUtf8(wide);
}

inline std::string utf8ToCodepage(std::string_view u8, UINT cp) {
    if (u8.empty()) return {};
    const std::wstring wide = utf8ToWide(u8);
    if (wide.empty()) return {};
    const int len = WideCharToMultiByte(cp, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(cp, 0, wide.data(), static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
    return out;
}

struct DecodedFile {
    std::string utf8Text;
    FileEncoding encoding = FileEncoding::Utf8;
    LineEnding lineEnding = LineEnding::Lf;
};

inline DecodedFile decodeFileBytes(const std::string& raw) {
    DecodedFile res{};
    if (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xFF && static_cast<uint8_t>(raw[1]) == 0xFE) {
        res.encoding = FileEncoding::Utf16Le;
        const size_t wcharCount = (raw.size() - 2) / 2;
        std::wstring w(wcharCount, L'\0');
        for (size_t i = 0; i < wcharCount; ++i) {
            const uint16_t lo = static_cast<uint8_t>(raw[2 + i * 2]);
            const uint16_t hi = static_cast<uint8_t>(raw[2 + i * 2 + 1]);
            w[i] = static_cast<wchar_t>(lo | (hi << 8));
        }
        res.utf8Text = wideToUtf8(w);
    } else if (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xFE && static_cast<uint8_t>(raw[1]) == 0xFF) {
        res.encoding = FileEncoding::Utf16Be;
        const size_t wcharCount = (raw.size() - 2) / 2;
        std::wstring w(wcharCount, L'\0');
        for (size_t i = 0; i < wcharCount; ++i) {
            const uint16_t hi = static_cast<uint8_t>(raw[2 + i * 2]);
            const uint16_t lo = static_cast<uint8_t>(raw[2 + i * 2 + 1]);
            w[i] = static_cast<wchar_t>(lo | (hi << 8));
        }
        res.utf8Text = wideToUtf8(w);
    } else if (raw.size() >= 3 &&
               static_cast<uint8_t>(raw[0]) == 0xEF &&
               static_cast<uint8_t>(raw[1]) == 0xBB &&
               static_cast<uint8_t>(raw[2]) == 0xBF) {
        res.encoding = FileEncoding::Utf8Bom;
        res.utf8Text = raw.substr(3);
    } else if (isValidUtf8Bytes(raw)) {
        res.encoding = FileEncoding::Utf8;
        res.utf8Text = raw;
    } else {
        res.encoding = FileEncoding::Win1251;
        res.utf8Text = codepageToUtf8(raw, 1251);
    }

    res.lineEnding = (res.utf8Text.find("\r\n") != std::string::npos) ? LineEnding::Crlf : LineEnding::Lf;
    return res;
}

inline std::string applyLineEnding(std::string_view utf8LfText, LineEnding le) {
    if (le == LineEnding::Lf) {
        std::string out;
        out.reserve(utf8LfText.size());
        for (char c : utf8LfText) {
            if (c != '\r') out.push_back(c);
        }
        return out;
    }
    std::string out;
    out.reserve(utf8LfText.size() + 64);
    for (size_t i = 0; i < utf8LfText.size(); ++i) {
        if (utf8LfText[i] == '\r') continue;
        if (utf8LfText[i] == '\n') {
            out.push_back('\r');
            out.push_back('\n');
        } else {
            out.push_back(utf8LfText[i]);
        }
    }
    return out;
}

inline std::string encodeFileBytes(std::string_view utf8Text, FileEncoding enc, LineEnding le) {
    const std::string normalized = applyLineEnding(utf8Text, le);
    switch (enc) {
    case FileEncoding::Utf8:
        return normalized;
    case FileEncoding::Utf8Bom:
        return std::string("\xEF\xBB\xBF") + normalized;
    case FileEncoding::Win1251:
        return utf8ToCodepage(normalized, 1251);
    case FileEncoding::Cp866:
        return utf8ToCodepage(normalized, 866);
    case FileEncoding::Utf16Le: {
        const std::wstring w = utf8ToWide(normalized);
        std::string out;
        out.reserve(2 + w.size() * 2);
        out.push_back('\xFF');
        out.push_back('\xFE');
        for (wchar_t ch : w) {
            const uint16_t u = static_cast<uint16_t>(ch);
            out.push_back(static_cast<char>(u & 0xFF));
            out.push_back(static_cast<char>((u >> 8) & 0xFF));
        }
        return out;
    }
    case FileEncoding::Utf16Be: {
        const std::wstring w = utf8ToWide(normalized);
        std::string out;
        out.reserve(2 + w.size() * 2);
        out.push_back('\xFE');
        out.push_back('\xFF');
        for (wchar_t ch : w) {
            const uint16_t u = static_cast<uint16_t>(ch);
            out.push_back(static_cast<char>((u >> 8) & 0xFF));
            out.push_back(static_cast<char>(u & 0xFF));
        }
        return out;
    }
    }
    return normalized;
}

} // namespace FileEncodingUtils
