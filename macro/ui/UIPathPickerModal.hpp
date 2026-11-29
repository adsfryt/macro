#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/FontAtlas.hpp"
#include "core/VulkanUIEngine.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class UIPathPickerModal {
public:
    enum class Mode { PickFolder, PickFile };
    using ConfirmCallback = std::function<void(const std::filesystem::path&)>;

    void open(Mode mode, const std::filesystem::path& startPath, ConfirmCallback onConfirm) {
        mode_ = mode;
        onConfirm_ = std::move(onConfirm);
        std::error_code ec;
        std::filesystem::path dir = startPath.empty() ? std::filesystem::current_path(ec) : startPath;
        if (std::filesystem::is_regular_file(dir, ec)) {
            selectedPath_ = dir;
            dir = dir.parent_path();
        } else {
            selectedPath_.clear();
        }
        if (!std::filesystem::is_directory(dir, ec)) {
            dir = std::filesystem::current_path(ec);
        }
        currentDir_ = dir.lexically_normal();
        if (mode_ == Mode::PickFolder && selectedPath_.empty()) {
            selectedPath_ = currentDir_;
        }
        scrollY_ = 0.0f;
        hoveredIdx_ = -1;
        open_ = true;
        rebuildList();
    }

    void close() {
        open_ = false;
    }

    bool isOpen() const { return open_; }

    void updateLayout(int winW, int winH) {
        winW_ = static_cast<float>(winW);
        winH_ = static_cast<float>(winH);
        w_ = std::round(std::max(420.0f, winW_ * 0.42f));
        h_ = std::round(std::max(340.0f, winH_ * 0.58f));
        x_ = std::round((winW_ - w_) * 0.5f);
        y_ = std::round((winH_ - h_) * 0.5f);
    }

    void onMouseMove(double mx, double my, const FontAtlas& atlas) {
        if (!open_) return;
        mouseX_ = mx;
        mouseY_ = my;
        const float top = listTopY(atlas);
        const float bot = listBottomY(atlas);
        if (mx >= x_ + 12.0f && mx <= x_ + w_ - 12.0f && my >= top && my <= bot) {
            const int idx = static_cast<int>(std::floor((static_cast<float>(my) - top + scrollY_) / rowHeight(atlas)));
            hoveredIdx_ = (idx >= 0 && idx < static_cast<int>(entries_.size())) ? idx : -1;
        } else {
            hoveredIdx_ = -1;
        }
    }

    bool onMouseButton(int button, int action, double mx, double my, const FontAtlas& atlas, double now) {
        if (!open_) return false;
        mouseX_ = mx;
        mouseY_ = my;
        if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return true;

        if (!pointInRect(mx, my, x_, y_, w_, h_)) {
            close();
            return true;
        }

        // [..] Up button
        float ux, uy, uw, uh;
        upButtonBounds(atlas, ux, uy, uw, uh);
        if (pointInRect(mx, my, ux, uy, uw, uh)) {
            navigateUp();
            return true;
        }

        // [select] button
        float sx, sy, sw, sh;
        selectButtonBounds(atlas, sx, sy, sw, sh);
        if (pointInRect(mx, my, sx, sy, sw, sh)) {
            confirmSelection();
            return true;
        }

        // [cancel] button
        float cx, cy, cw, ch;
        cancelButtonBounds(atlas, cx, cy, cw, ch);
        if (pointInRect(mx, my, cx, cy, cw, ch)) {
            close();
            return true;
        }

        // List items
        const float top = listTopY(atlas);
        const float bot = listBottomY(atlas);
        if (mx >= x_ + 12.0f && mx <= x_ + w_ - 12.0f && my >= top && my <= bot) {
            const int idx = static_cast<int>(std::floor((static_cast<float>(my) - top + scrollY_) / rowHeight(atlas)));
            if (idx >= 0 && idx < static_cast<int>(entries_.size())) {
                const auto& ent = entries_[static_cast<size_t>(idx)];
                const bool isDouble = (idx == lastClickIdx_) && ((now - lastClickTime_) < 0.35);
                lastClickIdx_ = idx;
                lastClickTime_ = now;

                if (ent.isDir) {
                    if (isDouble) {
                        currentDir_ = ent.path;
                        selectedPath_ = (mode_ == Mode::PickFolder) ? currentDir_ : std::filesystem::path{};
                        scrollY_ = 0.0f;
                        rebuildList();
                    } else {
                        selectedPath_ = ent.path;
                    }
                } else {
                    selectedPath_ = ent.path;
                    if (isDouble && mode_ == Mode::PickFile) {
                        confirmSelection();
                    }
                }
                return true;
            }
        }
        return true;
    }

    bool onKey(int key, int action) {
        if (!open_) return false;
        if (action == GLFW_PRESS) {
            if (key == GLFW_KEY_ESCAPE) {
                close();
                return true;
            }
            if (key == GLFW_KEY_ENTER) {
                confirmSelection();
                return true;
            }
            if (key == GLFW_KEY_BACKSPACE) {
                navigateUp();
                return true;
            }
        }
        return true;
    }

    bool onScroll(double yoffset, const FontAtlas& atlas) {
        if (!open_) return false;
        const float viewH = std::max(0.0f, listBottomY(atlas) - listTopY(atlas));
        const float contentH = static_cast<float>(entries_.size()) * rowHeight(atlas);
        const float maxScroll = std::max(0.0f, contentH - viewH);
        scrollY_ = std::clamp(scrollY_ - static_cast<float>(yoffset) * rowHeight(atlas) * 2.0f, 0.0f, maxScroll);
        return true;
    }

    void render(UIRenderer& renderer) const {
        if (!open_) return;
        const FontAtlas& atlas = renderer.atlas();
        const float lineH = atlas.lineHeight();
        const float charW = atlas.charAdvance();

        renderer.drawRect(0.0f, 0.0f, winW_, winH_, glm::vec4(0.0f, 0.0f, 0.0f, 0.45f));
        renderer.drawRect(x_, y_, w_, h_, hexColor(0x2E0922));
        renderer.drawRectOutline(x_ + 6.0f, y_ + 6.0f, w_ - 12.0f, h_ - 12.0f, 2.0f, hexColor(0xFF79C6));

        const char* title = (mode_ == Mode::PickFolder) ? "Select Folder" : "Select File";
        renderer.drawText(TextEncoding::utf8ToUtf32(title), x_ + 16.0f, y_ + 14.0f + atlas.ascent(), hexColor(0xF1FA8C));

        // [..] Up button + current path
        float ux, uy, uw, uh;
        upButtonBounds(atlas, ux, uy, uw, uh);
        const bool upHov = pointInRect(mouseX_, mouseY_, ux, uy, uw, uh);
        renderer.drawRect(ux, uy, uw, uh, upHov ? hexColor(0x4A1438) : hexColor(0x23071A));
        renderer.drawRectOutline(ux, uy, uw, uh, 1.0f, hexColor(0x52183F));
        renderer.drawText(U"[..]", ux + 6.0f, uy + 4.0f + atlas.ascent(), hexColor(0x8BE9FD));

        const float pathX = ux + uw + 8.0f;
        const float pathW = std::max(40.0f, x_ + w_ - 16.0f - pathX);
        std::string dirStr = TextEncoding::pathToUtf8(currentDir_);
        const size_t maxChars = static_cast<size_t>(std::max(8.0f, pathW / charW));
        if (dirStr.size() > maxChars) {
            dirStr = "..." + dirStr.substr(dirStr.size() - (maxChars - 3));
        }
        renderer.drawText(TextEncoding::utf8ToUtf32(dirStr), pathX, uy + 4.0f + atlas.ascent(), hexColor(0xD8BFD0));

        // List area
        const float lTop = listTopY(atlas);
        const float lBot = listBottomY(atlas);
        const float lH = std::max(0.0f, lBot - lTop);
        renderer.drawRect(x_ + 12.0f, lTop, w_ - 24.0f, lH, hexColor(0x23071A));
        renderer.drawRectOutline(x_ + 12.0f, lTop, w_ - 24.0f, lH, 1.0f, hexColor(0x52183F));

        renderer.setScissor(static_cast<int32_t>(x_ + 13.0f), static_cast<int32_t>(lTop + 1.0f),
                            static_cast<uint32_t>(std::max(0.0f, w_ - 26.0f)), static_cast<uint32_t>(std::max(0.0f, lH - 2.0f)));

        const float rh = rowHeight(atlas);
        for (size_t i = 0; i < entries_.size(); ++i) {
            const float ry = std::round(lTop + static_cast<float>(i) * rh - scrollY_);
            if (ry + rh < lTop || ry > lBot) continue;
            const auto& ent = entries_[i];
            const bool isSel = (!selectedPath_.empty() && ent.path == selectedPath_);
            const bool isHov = (static_cast<int>(i) == hoveredIdx_);
            if (isSel) {
                renderer.drawRect(x_ + 13.0f, ry, w_ - 26.0f, rh, hexColor(0x5A1A48));
                renderer.drawRect(x_ + 13.0f, ry, 3.0f, rh, hexColor(0xFF79C6));
            } else if (isHov) {
                renderer.drawRect(x_ + 13.0f, ry, w_ - 26.0f, rh, hexColor(0x3D102E));
            }
            const std::string lbl = ent.isDir ? ("[DIR] " + ent.label) : ("      " + ent.label);
            const glm::vec4 col = ent.isDir ? hexColor(0x8BE9FD) : hexColor(0xFFFFFF);
            renderer.drawText(TextEncoding::utf8ToUtf32(lbl), x_ + 22.0f, ry + 3.0f + atlas.ascent(), col);
        }
        renderer.resetScissor();

        // Bottom buttons: [cancel] [select]
        float sx, sy, sw, sh, cx, cy, cw, ch;
        selectButtonBounds(atlas, sx, sy, sw, sh);
        cancelButtonBounds(atlas, cx, cy, cw, ch);

        const bool selHov = pointInRect(mouseX_, mouseY_, sx, sy, sw, sh);
        renderer.drawRect(sx, sy, sw, sh, selHov ? hexColor(0x5A1A48) : hexColor(0x3D102E));
        renderer.drawText(U"[select]", sx + 8.0f, sy + 4.0f + atlas.ascent(), hexColor(0x50FA7B));

        const bool canHov = pointInRect(mouseX_, mouseY_, cx, cy, cw, ch);
        renderer.drawRect(cx, cy, cw, ch, canHov ? hexColor(0x4A1438) : hexColor(0x23071A));
        renderer.drawText(U"[cancel]", cx + 8.0f, cy + 4.0f + atlas.ascent(), hexColor(0xD8BFD0));
    }

private:
    struct Entry {
        std::filesystem::path path;
        std::string label;
        bool isDir = false;
    };

    bool open_ = false;
    Mode mode_ = Mode::PickFolder;
    ConfirmCallback onConfirm_;
    std::filesystem::path currentDir_;
    std::filesystem::path selectedPath_;
    std::vector<Entry> entries_;

    float winW_ = 1280.0f, winH_ = 800.0f;
    float x_ = 0, y_ = 0, w_ = 520.0f, h_ = 420.0f;
    double mouseX_ = 0, mouseY_ = 0;
    float scrollY_ = 0.0f;
    int hoveredIdx_ = -1;
    int lastClickIdx_ = -1;
    double lastClickTime_ = -10.0;

    static bool pointInRect(double px, double py, float x, float y, float w, float h) {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }

    static float rowHeight(const FontAtlas& atlas) { return atlas.lineHeight() + 6.0f; }
    float listTopY(const FontAtlas& atlas) const { return y_ + 18.0f + atlas.lineHeight() * 2.0f + 22.0f; }
    float listBottomY(const FontAtlas& atlas) const { return y_ + h_ - atlas.lineHeight() - 28.0f; }

    void upButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        bx = x_ + 14.0f;
        by = y_ + 16.0f + atlas.lineHeight() + 6.0f;
        bw = std::round(4.0f * atlas.charAdvance() + 12.0f);
        bh = std::round(atlas.lineHeight() + 8.0f);
    }

    void selectButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        bw = std::round(8.0f * atlas.charAdvance() + 16.0f);
        bh = std::round(atlas.lineHeight() + 8.0f);
        bx = x_ + w_ - bw - 14.0f;
        by = y_ + h_ - bh - 12.0f;
    }

    void cancelButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        float sx, sy, sw, sh;
        selectButtonBounds(atlas, sx, sy, sw, sh);
        bw = std::round(8.0f * atlas.charAdvance() + 16.0f);
        bh = sh;
        bx = sx - bw - 8.0f;
        by = sy;
    }

    void navigateUp() {
        if (currentDir_.has_parent_path() && currentDir_.parent_path() != currentDir_) {
            currentDir_ = currentDir_.parent_path();
            selectedPath_ = (mode_ == Mode::PickFolder) ? currentDir_ : std::filesystem::path{};
            scrollY_ = 0.0f;
            rebuildList();
        }
    }

    void confirmSelection() {
        std::filesystem::path result = selectedPath_;
        if (mode_ == Mode::PickFolder && result.empty()) {
            result = currentDir_;
        }
        if (mode_ == Mode::PickFile) {
            std::error_code ec;
            if (result.empty() || std::filesystem::is_directory(result, ec)) {
                if (!result.empty() && std::filesystem::is_directory(result, ec)) {
                    currentDir_ = result;
                    selectedPath_.clear();
                    scrollY_ = 0.0f;
                    rebuildList();
                }
                return;
            }
        }
        auto cb = onConfirm_;
        close();
        if (cb && !result.empty()) cb(result);
    }

    void rebuildList() {
        entries_.clear();
        std::error_code ec;
        std::vector<Entry> dirs, files;
        for (auto it = std::filesystem::directory_iterator(currentDir_, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (ec) break;
            const bool isDir = it->is_directory(ec);
            if (!isDir && mode_ == Mode::PickFolder) continue;
            Entry e;
            e.path = it->path();
            e.label = TextEncoding::pathToUtf8(it->path().filename());
            e.isDir = isDir;
            if (isDir) dirs.push_back(std::move(e));
            else files.push_back(std::move(e));
        }
        auto cmp = [](const Entry& a, const Entry& b) {
            std::string la = a.label, lb = b.label;
            for (char& c : la) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : lb) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return la < lb;
        };
        std::sort(dirs.begin(), dirs.end(), cmp);
        std::sort(files.begin(), files.end(), cmp);
        entries_.insert(entries_.end(), std::make_move_iterator(dirs.begin()), std::make_move_iterator(dirs.end()));
        entries_.insert(entries_.end(), std::make_move_iterator(files.begin()), std::make_move_iterator(files.end()));
    }
};
