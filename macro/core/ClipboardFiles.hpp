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
#include <shlobj.h>
#include <shellapi.h>

#include <cstring>
#include <filesystem>
#include <vector>

namespace ClipboardFiles {

struct DropPayload {
    std::vector<std::filesystem::path> paths;
    bool isMove = false;
};

inline bool setClipboardFiles(const std::vector<std::filesystem::path>& paths, bool isCut) {
    if (paths.empty()) return false;

    std::wstring multiNull;
    for (const auto& p : paths) {
        multiNull += p.wstring();
        multiNull.push_back(L'\0');
    }
    multiNull.push_back(L'\0');

    const size_t dropSize = sizeof(DROPFILES) + multiNull.size() * sizeof(wchar_t);
    HGLOBAL hDrop = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, dropSize);
    if (!hDrop) return false;

    void* ptr = GlobalLock(hDrop);
    if (!ptr) {
        GlobalFree(hDrop);
        return false;
    }
    auto* df = static_cast<DROPFILES*>(ptr);
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    std::memcpy(static_cast<char*>(ptr) + sizeof(DROPFILES), multiNull.data(), multiNull.size() * sizeof(wchar_t));
    GlobalUnlock(hDrop);

    const UINT cfDropEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    HGLOBAL hEffect = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
    if (hEffect) {
        void* ePtr = GlobalLock(hEffect);
        if (ePtr) {
            *static_cast<DWORD*>(ePtr) = isCut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            GlobalUnlock(hEffect);
        }
    }

    if (!OpenClipboard(nullptr)) {
        GlobalFree(hDrop);
        if (hEffect) GlobalFree(hEffect);
        return false;
    }

    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, hDrop)) {
        GlobalFree(hDrop);
        if (hEffect) GlobalFree(hEffect);
        CloseClipboard();
        return false;
    }
    if (hEffect) {
        if (!SetClipboardData(cfDropEffect, hEffect)) {
            GlobalFree(hEffect);
        }
    }
    CloseClipboard();
    return true;
}

inline bool hasClipboardFiles() {
    return IsClipboardFormatAvailable(CF_HDROP) != FALSE;
}

inline DropPayload getClipboardFiles() {
    DropPayload result;
    if (!IsClipboardFormatAvailable(CF_HDROP)) return result;
    if (!OpenClipboard(nullptr)) return result;

    HANDLE hData = GetClipboardData(CF_HDROP);
    if (hData) {
        HDROP hDrop = static_cast<HDROP>(hData);
        const UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
            if (len > 0) {
                std::wstring buf(len + 1, L'\0');
                DragQueryFileW(hDrop, i, buf.data(), len + 1);
                buf.resize(len);
                result.paths.emplace_back(buf);
            }
        }
    }

    const UINT cfDropEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    HANDLE hEffect = GetClipboardData(cfDropEffect);
    if (hEffect) {
        void* ePtr = GlobalLock(hEffect);
        if (ePtr) {
            const DWORD eff = *static_cast<const DWORD*>(ePtr);
            result.isMove = (eff & DROPEFFECT_MOVE) != 0;
            GlobalUnlock(hEffect);
        }
    }

    CloseClipboard();
    return result;
}

inline void clearClipboardIfFiles() {
    if (!IsClipboardFormatAvailable(CF_HDROP)) return;
    if (OpenClipboard(nullptr)) {
        EmptyClipboard();
        CloseClipboard();
    }
}

} // namespace ClipboardFiles
