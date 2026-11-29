#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/ClipboardFiles.hpp"
#include "core/FontAtlas.hpp"
#include "core/ProjectConfig.hpp"
#include "core/VulkanUIEngine.hpp"
#include "ui/UIConsoleTextBox.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <set>
#include <string>
#include <vector>

class UIProjectModal {
public:
    enum class Mode { NewProject, OpenProject };
    using ConfirmCallback = std::function<void(const std::filesystem::path&, Mode)>;

    UIProjectModal() {
        inlineBox_.setSingleLineMode(true);
        inlineBox_.setBackgroundColor(hexColor(0x4A1438));
        inlineBox_.setFocused(false);
        inlineBox_.setOnSubmit([this](const std::string&) { commitInline(); });
        inlineBox_.setOnHotkey([this](int key, int /*mods*/) -> bool {
            if (key == GLFW_KEY_ESCAPE) { cancelInline(); return true; }
            return false;
        });
    }

    void open(Mode mode, const std::filesystem::path& startDir, ConfirmCallback onConfirm) {
        mode_ = mode;
        onConfirm_ = std::move(onConfirm);
        rootPath_ = startDir.empty() ? std::filesystem::current_path() : startDir;
        selectedPath_ = rootPath_;
        expanded_.clear();
        cutPaths_.clear();
        scrollY_ = 0.0f;
        menuOpen_ = false;
        inlineMode_ = InlineMode::None;
        open_ = true;
        rebuildTree();
    }

    void close() {
        open_ = false;
        menuOpen_ = false;
        inlineMode_ = InlineMode::None;
        inlineBox_.setFocused(false);
    }

    bool isOpen() const { return open_; }

    void updateLayout(int winW, int winH) {
        winW_ = static_cast<float>(winW);
        winH_ = static_cast<float>(winH);
        w_ = std::round(std::max(320.0f, winW_ * 0.30f));
        h_ = std::round(std::max(280.0f, winH_ * 0.50f));
        x_ = std::round((winW_ - w_) * 0.5f);
        y_ = std::round((winH_ - h_) * 0.5f);
    }

    void onMouseMove(double mx, double my, const FontAtlas& atlas, double now) {
        if (!open_) return;
        mouseX_ = mx;
        mouseY_ = my;

        if (inlineMode_ != InlineMode::None) {
            inlineBox_.onMouseMove(mx, my, atlas, now);
            return;
        }
        if (menuOpen_) {
            hoveredMenu_ = pointInRect(mx, my, menuX_, menuY_, menuW_, menuH_) ? menuItemAt(my, atlas) : -1;
            return;
        }
        if (dragCandidate_ >= 0 && !dragging_ && (std::abs(mx - dragStartX_) > 5.0 || std::abs(my - dragStartY_) > 5.0)) {
            dragging_ = true;
        }
        if (dragging_) {
            updateDropRow(my, atlas);
            return;
        }

        const float listTop = listTopY(atlas);
        const float listBot = listBottomY(atlas);
        if (mx >= x_ + 10.0f && mx <= x_ + w_ - 10.0f && my >= listTop && my <= listBot) {
            const int idx = static_cast<int>(std::floor((static_cast<float>(my) - listTop + scrollY_) / rowHeight(atlas)));
            hoveredIdx_ = (idx >= 0 && idx < static_cast<int>(entries_.size())) ? idx : -1;
        } else {
            hoveredIdx_ = -1;
        }
    }

    bool onMouseButton(GLFWwindow* win, int button, int action, double mx, double my,
                       const FontAtlas& atlas, double now) {
        if (!open_) return false;
        mouseX_ = mx;
        mouseY_ = my;

        if (inlineMode_ != InlineMode::None) {
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
                if (inlineBox_.hitTest(mx, my)) {
                    inlineBox_.onMouseButton(win, button, action, mx, my, atlas, now);
                } else {
                    commitInline();
                }
            }
            return true;
        }

        if (menuOpen_) {
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
                if (pointInRect(mx, my, menuX_, menuY_, menuW_, menuH_)) {
                    const int item = menuItemAt(my, atlas);
                    menuOpen_ = false;
                    executeMenu(item, atlas);
                    return true;
                }
                menuOpen_ = false;
            }
            return true;
        }

        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
            if (dragging_) {
                finishDragDrop();
                dragging_ = false;
                dragCandidate_ = -1;
                dropRowIdx_ = -1;
            } else {
                dragCandidate_ = -1;
            }
            return true;
        }

        if (action != GLFW_PRESS) return true;

        // Click outside modal -> close
        if (!pointInRect(mx, my, x_, y_, w_, h_)) {
            close();
            return true;
        }

        // Bottom buttons: [cancel] and [new]/[open]
        float ax, ay, aw, ah, cx, cy, cw, ch;
        actionButtonBounds(atlas, ax, ay, aw, ah);
        cancelButtonBounds(atlas, cx, cy, cw, ch);

        if (button == GLFW_MOUSE_BUTTON_LEFT && pointInRect(mx, my, cx, cy, cw, ch)) {
            close();
            return true;
        }
        if (button == GLFW_MOUSE_BUTTON_LEFT && pointInRect(mx, my, ax, ay, aw, ah)) {
            if (canConfirmSelection()) {
                const auto target = selectedPath_.empty() ? rootPath_ : selectedPath_;
                const Mode m = mode_;
                close();
                if (onConfirm_) onConfirm_(target, m);
            }
            return true;
        }

        // Up button [..]
        float ux, uy, uw, uh;
        upButtonBounds(atlas, ux, uy, uw, uh);
        if (button == GLFW_MOUSE_BUTTON_LEFT && pointInRect(mx, my, ux, uy, uw, uh)) {
            if (rootPath_.has_parent_path() && rootPath_.parent_path() != rootPath_) {
                rootPath_ = rootPath_.parent_path();
                selectedPath_ = rootPath_;
                expanded_.clear();
                scrollY_ = 0.0f;
                rebuildTree();
            }
            return true;
        }

        onMouseMove(mx, my, atlas, now);

        if (button == GLFW_MOUSE_BUTTON_RIGHT) {
            if (hoveredIdx_ >= 0 && hoveredIdx_ < static_cast<int>(entries_.size())) {
                selectedPath_ = entries_[static_cast<size_t>(hoveredIdx_)].path;
            } else {
                selectedPath_ = rootPath_;
            }
            openMenu(mx, my, atlas);
            return true;
        }

        if (button == GLFW_MOUSE_BUTTON_LEFT) {
            if (hoveredIdx_ >= 0 && hoveredIdx_ < static_cast<int>(entries_.size())) {
                const Entry e = entries_[static_cast<size_t>(hoveredIdx_)];
                selectedPath_ = e.path;
                dragCandidate_ = hoveredIdx_;
                dragStartX_ = mx;
                dragStartY_ = my;
                dropRowIdx_ = hoveredIdx_;
                if (expanded_.count(e.path)) expanded_.erase(e.path);
                else expanded_.insert(e.path);
                rebuildTree();
            } else {
                selectedPath_ = rootPath_;
            }
        }
        return true;
    }

    bool onKey(GLFWwindow* win, int key, int action, int mods, const FontAtlas& atlas, double now) {
        if (!open_) return false;
        if (inlineMode_ != InlineMode::None) {
            inlineBox_.onKey(win, key, action, mods, atlas, now);
            return true;
        }
        if (action != GLFW_PRESS) return true;

        if (key == GLFW_KEY_ESCAPE) {
            if (menuOpen_) menuOpen_ = false;
            else close();
            return true;
        }
        if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
            if (canConfirmSelection()) {
                const auto target = selectedPath_.empty() ? rootPath_ : selectedPath_;
                const Mode m = mode_;
                close();
                if (onConfirm_) onConfirm_(target, m);
            }
            return true;
        }

        const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
        if (ctrl && key == GLFW_KEY_C) copySelected(false);
        else if (ctrl && key == GLFW_KEY_X) copySelected(true);
        else if (ctrl && key == GLFW_KEY_V) pasteFolder();
        else if (ctrl && key == GLFW_KEY_N) beginCreateFolder();
        else if (key == GLFW_KEY_DELETE) deleteSelected();
        else if (key == GLFW_KEY_F2) beginRename(atlas);
        return true;
    }

    bool onChar(unsigned int codepoint, const FontAtlas& atlas, double now) {
        if (!open_) return false;
        if (inlineMode_ != InlineMode::None) {
            inlineBox_.onChar(codepoint, atlas, now);
        }
        return true;
    }

    bool onScroll(double yoffset, const FontAtlas& atlas) {
        if (!open_) return false;
        const float viewH = std::max(0.0f, listBottomY(atlas) - listTopY(atlas));
        const float contentH = static_cast<float>(entries_.size()) * rowHeight(atlas);
        const float maxScroll = std::max(0.0f, contentH - viewH);
        scrollY_ = std::clamp(scrollY_ - static_cast<float>(yoffset) * rowHeight(atlas) * 3.0f, 0.0f, maxScroll);
        return true;
    }

    void render(UIRenderer& renderer, double now) {
        if (!open_) return;
        const FontAtlas& atlas = renderer.atlas();
        const float charW = atlas.charAdvance();
        const float lineH = atlas.lineHeight();
        const float rowH = rowHeight(atlas);

        // Dim background
        renderer.drawRect(0.0f, 0.0f, winW_, winH_, glm::vec4(0.0f, 0.0f, 0.0f, 0.58f));

        // Modal container with outer padding + 2px border
        renderer.drawRect(x_, y_, w_, h_, hexColor(0x2E0922));
        renderer.drawRectOutline(x_ + 5.0f, y_ + 5.0f, w_ - 10.0f, h_ - 10.0f, 2.0f, hexColor(0x8C3270));

        // Title + [..] up button
        const char* title = (mode_ == Mode::NewProject) ? "New Project (Folders)" : "Open Project";
        renderer.drawText(TextEncoding::utf8ToUtf32(title), x_ + 16.0f, y_ + 14.0f + atlas.ascent(), hexColor(0xF1FA8C));

        float ux, uy, uw, uh;
        upButtonBounds(atlas, ux, uy, uw, uh);
        const bool upHov = pointInRect(mouseX_, mouseY_, ux, uy, uw, uh);
        renderer.drawRect(ux, uy, uw, uh, upHov ? hexColor(0x4A1438) : hexColor(0x23071A));
        renderer.drawText(U"[..]", ux + 4.0f, uy + 2.0f + atlas.ascent(), hexColor(0x8BE9FD));

        // Current path subtitle
        const float pathY = y_ + 16.0f + lineH;
        renderer.setScissor(static_cast<int32_t>(x_ + 14.0f), static_cast<int32_t>(pathY),
                            static_cast<uint32_t>(std::max(0.0f, w_ - 28.0f)), static_cast<uint32_t>(lineH + 4.0f));
        renderer.drawText(TextEncoding::utf8ToUtf32(TextEncoding::pathToUtf8(rootPath_)),
                          x_ + 16.0f, pathY + atlas.ascent(), hexColor(0xB898AD));
        renderer.resetScissor();

        // Folder tree area
        const float lTop = listTopY(atlas);
        const float lBot = listBottomY(atlas);
        const float lH = std::max(0.0f, lBot - lTop);
        renderer.drawRect(x_ + 12.0f, lTop, w_ - 24.0f, lH, hexColor(0x23071A));
        renderer.drawRectOutline(x_ + 12.0f, lTop, w_ - 24.0f, lH, 1.0f, hexColor(0x52183F));

        renderer.setScissor(static_cast<int32_t>(x_ + 13.0f), static_cast<int32_t>(lTop + 1.0f),
                            static_cast<uint32_t>(std::max(0.0f, w_ - 26.0f)), static_cast<uint32_t>(std::max(0.0f, lH - 2.0f)));

        size_t slot = 0;
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (dragging_ && static_cast<int>(i) == dragCandidate_) continue;
            if (dragging_ && static_cast<int>(slot) == dropRowIdx_) {
                const float gy = std::floor(lTop + static_cast<float>(slot) * rowH - scrollY_);
                renderer.drawRect(x_ + 14.0f, gy, w_ - 28.0f, rowH, hexColor(0x3D102E));
                ++slot;
            }

            const Entry& e = entries_[i];
            const float ry = std::floor(lTop + static_cast<float>(slot) * rowH - scrollY_);
            ++slot;
            if (ry + rowH < lTop || ry > lBot) continue;

            const bool isSel = (!selectedPath_.empty() && e.path == selectedPath_);
            if (isSel) {
                renderer.drawRect(x_ + 13.0f, ry, w_ - 26.0f, rowH, hexColor(0x5A1A48));
            } else if (static_cast<int>(i) == hoveredIdx_) {
                renderer.drawRect(x_ + 13.0f, ry, w_ - 26.0f, rowH, hexColor(0x3D102E));
            }

            const float baseY = ry + 2.0f + atlas.ascent();
            const float px = x_ + 18.0f;
            renderer.drawText(TextEncoding::utf8ToUtf32(e.prefix), px, baseY, hexColor(0x8C587A));

            const float nameX = px + static_cast<float>(e.prefixCols) * charW;
            const bool editing = (inlineMode_ == InlineMode::Rename && e.path == inlineTarget_) ||
                                 (inlineMode_ == InlineMode::CreateFolder && e.isPlaceholder);
            if (editing) {
                inlineBox_.setBounds(nameX, ry, std::max(40.0f, x_ + w_ - 20.0f - nameX), rowH);
                inlineBox_.render(renderer, now);
                continue;
            }

            glm::vec4 col = e.isProject ? hexColor(0x50FA7B) : hexColor(0x8BE9FD);
            if (cutPaths_.count(e.path)) col.a = 0.42f;
            std::string label = e.displayName + (e.isProject ? " [project]" : "");
            renderer.drawText(TextEncoding::utf8ToUtf32(label), nameX, baseY, col);
        }
        renderer.resetScissor();

        // Bottom buttons: [cancel] and [new] / [open]
        float ax, ay, aw, ah, cx, cy, cw, ch;
        actionButtonBounds(atlas, ax, ay, aw, ah);
        cancelButtonBounds(atlas, cx, cy, cw, ch);

        const bool cancelHov = pointInRect(mouseX_, mouseY_, cx, cy, cw, ch);
        renderer.drawRect(cx, cy, cw, ch, cancelHov ? hexColor(0x4A1438) : hexColor(0x2B0920));
        renderer.drawText(U"[cancel]", cx + 6.0f, cy + 4.0f + atlas.ascent(), hexColor(0xD8BFD0));

        const bool enabled = canConfirmSelection();
        const bool actHov = enabled && pointInRect(mouseX_, mouseY_, ax, ay, aw, ah);
        const glm::vec4 actBg = !enabled ? hexColor(0x24081B) : (actHov ? hexColor(0x5A1A48) : hexColor(0x3D102E));
        const glm::vec4 actFg = !enabled ? hexColor(0x6E6E78) : hexColor(0x50FA7B);
        renderer.drawRect(ax, ay, aw, ah, actBg);
        const char* actLbl = (mode_ == Mode::NewProject) ? "[new]" : "[open]";
        renderer.drawText(TextEncoding::utf8ToUtf32(actLbl), ax + 6.0f, ay + 4.0f + atlas.ascent(), actFg);

        // Context menu
        if (menuOpen_) {
            const std::vector<const char*> items = { "Copy", "Cut", "New Folder", "Rename", "Delete", "Paste" };
            const bool canPaste = ClipboardFiles::hasClipboardFiles();
            const float rh = rowHeight(atlas);
            renderer.drawRect(menuX_, menuY_, menuW_, menuH_, hexColor(0x3A0D2B));
            renderer.drawRectOutline(menuX_ + 4.0f, menuY_ + 4.0f, menuW_ - 8.0f, menuH_ - 8.0f, 1.0f, hexColor(0x8C3270));
            for (size_t i = 0; i < items.size(); ++i) {
                const float iy = menuY_ + 8.0f + static_cast<float>(i) * rh;
                const bool disabled = (!canPaste && i == 5);
                if (static_cast<int>(i) == hoveredMenu_ && !disabled) {
                    renderer.drawRect(menuX_ + 6.0f, iy, menuW_ - 12.0f, rh, hexColor(0x5A1A48));
                }
                renderer.drawText(TextEncoding::utf8ToUtf32(items[i]), menuX_ + 12.0f, iy + 2.0f + atlas.ascent(),
                                  disabled ? hexColor(0x7A556E) : hexColor(0xFFFFFF));
            }
        }
    }

private:
    enum class InlineMode { None, Rename, CreateFolder };

    struct Entry {
        std::filesystem::path path;
        std::string prefix;
        size_t prefixCols = 0;
        std::string displayName;
        bool isProject = false;
        bool isPlaceholder = false;
    };

    bool open_ = false;
    Mode mode_ = Mode::NewProject;
    ConfirmCallback onConfirm_;

    float winW_ = 1280.0f, winH_ = 800.0f;
    float x_ = 0.0f, y_ = 0.0f, w_ = 384.0f, h_ = 400.0f;
    double mouseX_ = 0.0, mouseY_ = 0.0;

    std::filesystem::path rootPath_;
    std::filesystem::path selectedPath_;
    std::set<std::filesystem::path> expanded_;
    std::set<std::filesystem::path> cutPaths_;
    std::vector<Entry> entries_;
    int hoveredIdx_ = -1;
    float scrollY_ = 0.0f;

    bool menuOpen_ = false;
    float menuX_ = 0.0f, menuY_ = 0.0f, menuW_ = 150.0f, menuH_ = 150.0f;
    int hoveredMenu_ = -1;

    InlineMode inlineMode_ = InlineMode::None;
    std::filesystem::path inlineTarget_;
    std::filesystem::path inlineParent_;
    UIConsoleTextBox inlineBox_;

    int dragCandidate_ = -1;
    bool dragging_ = false;
    double dragStartX_ = 0.0, dragStartY_ = 0.0;
    int dropRowIdx_ = -1;

    static bool pointInRect(double px, double py, float x, float y, float w, float h) {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }

    static float rowHeight(const FontAtlas& atlas) { return atlas.lineHeight() + 4.0f; }

    float listTopY(const FontAtlas& atlas) const { return y_ + 24.0f + atlas.lineHeight() * 2.0f; }
    float listBottomY(const FontAtlas& atlas) const { return y_ + h_ - atlas.lineHeight() - 26.0f; }

    void upButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        bw = atlas.charAdvance() * 4.0f + 8.0f;
        bh = atlas.lineHeight() + 4.0f;
        bx = x_ + w_ - bw - 14.0f;
        by = y_ + 12.0f;
    }

    void actionButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        const float chars = (mode_ == Mode::NewProject) ? 5.0f : 6.0f;
        bw = std::round(chars * atlas.charAdvance() + 12.0f);
        bh = std::round(atlas.lineHeight() + 8.0f);
        bx = x_ + w_ - bw - 14.0f;
        by = y_ + h_ - bh - 12.0f;
    }

    void cancelButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        float ax, ay, aw, ah;
        actionButtonBounds(atlas, ax, ay, aw, ah);
        bw = std::round(8.0f * atlas.charAdvance() + 12.0f);
        bh = ah;
        bx = ax - bw - 8.0f;
        by = ay;
    }

    bool canConfirmSelection() const {
        const auto target = selectedPath_.empty() ? rootPath_ : selectedPath_;
        if (mode_ == Mode::NewProject) return !target.empty();
        return ProjectConfig::isProjectDir(target);
    }

    void openMenu(double mx, double my, const FontAtlas& atlas) {
        const float rh = rowHeight(atlas);
        menuW_ = std::round(15.0f * atlas.charAdvance());
        menuH_ = std::round(6.0f * rh + 16.0f);
        menuX_ = std::round(std::min(static_cast<float>(mx), winW_ - menuW_ - 8.0f));
        menuY_ = std::round(std::min(static_cast<float>(my), winH_ - menuH_ - 8.0f));
        menuOpen_ = true;
        hoveredMenu_ = -1;
    }

    int menuItemAt(double my, const FontAtlas& atlas) const {
        const int idx = static_cast<int>(std::floor((static_cast<float>(my) - (menuY_ + 8.0f)) / rowHeight(atlas)));
        return (idx >= 0 && idx < 6) ? idx : -1;
    }

    void executeMenu(int idx, const FontAtlas& atlas) {
        switch (idx) {
        case 0: copySelected(false); break;
        case 1: copySelected(true); break;
        case 2: beginCreateFolder(); break;
        case 3: beginRename(atlas); break;
        case 4: deleteSelected(); break;
        case 5: pasteFolder(); break;
        default: break;
        }
    }

    void copySelected(bool isCut) {
        if (selectedPath_.empty() || selectedPath_ == rootPath_) return;
        cutPaths_.clear();
        if (ClipboardFiles::setClipboardFiles({ selectedPath_ }, isCut) && isCut) {
            cutPaths_.insert(selectedPath_);
        }
    }

    void pasteFolder() {
        const auto payload = ClipboardFiles::getClipboardFiles();
        if (payload.paths.empty()) return;
        const auto destDir = selectedPath_.empty() ? rootPath_ : selectedPath_;
        std::error_code ec;
        for (const auto& src : payload.paths) {
            if (!std::filesystem::is_directory(src, ec)) continue;
            auto dest = destDir / src.filename();
            if (dest == src || std::filesystem::exists(dest, ec)) {
                dest = destDir / TextEncoding::utf8ToPath(TextEncoding::pathToUtf8(src.filename()) + "_copy");
            }
            if (payload.isMove) std::filesystem::rename(src, dest, ec);
            else std::filesystem::copy(src, dest, std::filesystem::copy_options::recursive, ec);
        }
        cutPaths_.clear();
        if (payload.isMove) ClipboardFiles::clearClipboardIfFiles();
        rebuildTree();
    }

    void deleteSelected() {
        if (selectedPath_.empty() || selectedPath_ == rootPath_) return;
        std::error_code ec;
        std::filesystem::remove_all(selectedPath_, ec);
        selectedPath_ = rootPath_;
        rebuildTree();
    }

    void beginCreateFolder() {
        inlineParent_ = selectedPath_.empty() ? rootPath_ : selectedPath_;
        if (inlineParent_ != rootPath_) expanded_.insert(inlineParent_);
        inlineMode_ = InlineMode::CreateFolder;
        inlineBox_.setText("");
        inlineBox_.setFocused(true);
        rebuildTree();
    }

    void beginRename(const FontAtlas& atlas) {
        if (selectedPath_.empty() || selectedPath_ == rootPath_) return;
        inlineTarget_ = selectedPath_;
        inlineMode_ = InlineMode::Rename;
        inlineBox_.setText(TextEncoding::pathToUtf8(inlineTarget_.filename()));
        inlineBox_.setFocused(true);
        inlineBox_.onKey(nullptr, GLFW_KEY_A, GLFW_PRESS, GLFW_MOD_CONTROL, atlas, 0.0);
    }

    void commitInline() {
        if (inlineMode_ == InlineMode::None) return;
        const std::string name = inlineBox_.getText();
        const InlineMode m = inlineMode_;
        inlineMode_ = InlineMode::None;
        inlineBox_.setFocused(false);

        if (!name.empty() && name.find('/') == std::string::npos && name.find('\\') == std::string::npos) {
            std::error_code ec;
            if (m == InlineMode::CreateFolder) {
                const auto p = inlineParent_ / TextEncoding::utf8ToPath(name);
                std::filesystem::create_directories(p, ec);
                if (!ec) selectedPath_ = p;
            } else if (m == InlineMode::Rename) {
                const auto p = inlineTarget_.parent_path() / TextEncoding::utf8ToPath(name);
                if (!std::filesystem::exists(p, ec)) {
                    std::filesystem::rename(inlineTarget_, p, ec);
                    if (!ec) selectedPath_ = p;
                }
            }
        }
        rebuildTree();
    }

    void cancelInline() {
        inlineMode_ = InlineMode::None;
        inlineBox_.setFocused(false);
        rebuildTree();
    }

    void updateDropRow(double my, const FontAtlas& atlas) {
        const float top = listTopY(atlas);
        const int total = std::max(1, static_cast<int>(entries_.size()));
        int slot = static_cast<int>(std::floor((static_cast<float>(my) - top + scrollY_) / rowHeight(atlas)));
        dropRowIdx_ = std::clamp(slot, 0, total - 1);
    }

    void finishDragDrop() {
        if (dragCandidate_ < 0 || dragCandidate_ >= static_cast<int>(entries_.size()) || dropRowIdx_ < 0) return;
        const auto srcPath = entries_[static_cast<size_t>(dragCandidate_)].path;
        std::filesystem::path destDir = rootPath_;
        int slot = 0;
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (static_cast<int>(i) == dragCandidate_) continue;
            if (slot == dropRowIdx_) { destDir = entries_[i].path; break; }
            ++slot;
        }
        if (destDir == srcPath.parent_path() || destDir == srcPath) return;
        std::error_code ec;
        const auto np = destDir / srcPath.filename();
        if (!std::filesystem::exists(np, ec)) {
            std::filesystem::rename(srcPath, np, ec);
            if (!ec) selectedPath_ = np;
        }
        rebuildTree();
    }

    void rebuildTree() {
        entries_.clear();
        if (rootPath_.empty()) return;
        std::vector<bool> anc;
        appendFolders(rootPath_, anc, 0);
        hoveredIdx_ = -1;
    }

    void appendFolders(const std::filesystem::path& dir, std::vector<bool>& anc, int depth) {
        if (depth > 6) return;
        std::error_code ec;
        std::vector<std::filesystem::path> dirs;
        for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
            if (de.is_directory(ec)) {
                const auto fn = TextEncoding::pathToUtf8(de.path().filename());
                if (fn != ".macro_project") dirs.push_back(de.path());
            }
        }
        if (ec) return;
        std::sort(dirs.begin(), dirs.end());

        if (inlineMode_ == InlineMode::CreateFolder && dir == inlineParent_) {
            std::string pref;
            for (bool h : anc) pref += h ? "|  " : "   ";
            pref += "|- ";
            entries_.push_back({ {}, pref, pref.size(), "", false, true });
        }

        for (size_t i = 0; i < dirs.size(); ++i) {
            const bool isLast = (i + 1 == dirs.size());
            const bool isExp = expanded_.count(dirs[i]) > 0;
            std::string pref;
            for (bool h : anc) pref += h ? "|  " : "   ";
            pref += "|- ";

            entries_.push_back({
                dirs[i],
                pref,
                pref.size(),
                TextEncoding::pathToUtf8(dirs[i].filename()) + "/",
                ProjectConfig::isProjectDir(dirs[i]),
                false
            });

            if (isExp) {
                anc.push_back(!isLast);
                appendFolders(dirs[i], anc, depth + 1);
                anc.pop_back();
            }
        }
    }
};
