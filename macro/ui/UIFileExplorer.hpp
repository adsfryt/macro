#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/ClipboardFiles.hpp"
#include "core/FontAtlas.hpp"
#include "core/VulkanUIEngine.hpp"
#include "ui/UIConsoleTextBox.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

class UIFileExplorer {
public:
    using OpenFileCallback = std::function<void(const std::filesystem::path&)>;
    using RenameCallback = std::function<void(const std::filesystem::path&, const std::filesystem::path&)>;
    using DeleteCallback = std::function<void(const std::filesystem::path&)>;

    UIFileExplorer() {
        inlineEditBox_.setSingleLineMode(true);
        inlineEditBox_.setBackgroundColor(hexColor(0x4A1438));
        inlineEditBox_.setFocused(false);
        inlineEditBox_.setOnSubmit([this](const std::string&) {
            commitInlineEdit();
        });
        inlineEditBox_.setOnHotkey([this](int key, int /*mods*/) -> bool {
            if (key == GLFW_KEY_ESCAPE) {
                cancelInlineEdit();
                return true;
            }
            return false;
        });
    }

    void setBounds(float x, float y, float width, float height) {
        x_ = x;
        y_ = y;
        width_ = width;
        height_ = height;
    }

    void setWindowSize(int w, int h) {
        windowW_ = static_cast<float>(w);
        windowH_ = static_cast<float>(h);
    }

    void setRootPath(const std::filesystem::path& path) {
        if (rootPath_ != path) {
            rootPath_ = path;
            expanded_.clear();
            scrollY_ = 0.0f;
            rebuildTree();
        }
    }

    void refresh() {
        rebuildTree();
    }

    void setFocused(bool f) {
        if (!f && inlineEditMode_ != InlineEditMode::None) {
            commitInlineEdit();
        }
        focused_ = f;
        if (!f) {
            menuOpen_ = false;
            createSubmenuOpen_ = false;
        }
    }

    bool isFocused() const { return focused_; }
    bool isInlineEditing() const { return inlineEditMode_ != InlineEditMode::None; }
    bool isMenuOpen() const { return menuOpen_; }

    void setSelectedPath(const std::filesystem::path& path) {
        selectedPath_ = path;
    }

    void clearSelection() {
        selectedPath_.clear();
    }

    void setCallbacks(OpenFileCallback onOpen, RenameCallback onRename = nullptr, DeleteCallback onDelete = nullptr) {
        onOpenFile_ = std::move(onOpen);
        onFileRenamed_ = std::move(onRename);
        onFileDeleted_ = std::move(onDelete);
    }

    void setOnOpenFile(OpenFileCallback cb) {
        onOpenFile_ = std::move(cb);
    }

    bool hitTest(double mx, double my) const {
        return mx >= x_ && mx <= x_ + width_ && my >= y_ && my <= y_ + height_;
    }

    bool hitTestMenu(double mx, double my) const {
        if (!menuOpen_) return false;
        if (pointInRect(mx, my, menuX_, menuY_, menuW_, menuH_)) return true;
        if (createSubmenuOpen_ && pointInRect(mx, my, subX_, subY_, subW_, subH_)) return true;
        return false;
    }

    void onMouseMove(double mx, double my, const FontAtlas& atlas, double now = 0.0) {
        mouseX_ = mx;
        mouseY_ = my;

        if (inlineEditMode_ != InlineEditMode::None) {
            inlineEditBox_.onMouseMove(mx, my, atlas, now);
            return;
        }

        if (menuOpen_) {
            updateMenuHover(mx, my, atlas);
            return;
        }

        if (dragCandidate_ >= 0 && !draggingEntry_) {
            if (std::abs(mx - dragStartX_) > 5.0 || std::abs(my - dragStartY_) > 5.0) {
                draggingEntry_ = true;
            }
        }
        if (draggingEntry_) {
            updateDropRow(my, atlas);
            return;
        }

        if (!hitTest(mx, my)) {
            hoveredIndex_ = -1;
            return;
        }
        const float listTop = y_ + headerHeight(atlas) + 4.0f;
        if (my < listTop) {
            hoveredIndex_ = -1;
            return;
        }
        const int idx = static_cast<int>(std::floor((static_cast<float>(my) - listTop + scrollY_) / rowHeight(atlas)));
        hoveredIndex_ = (idx >= 0 && idx < static_cast<int>(entries_.size())) ? idx : -1;
    }

    bool onMouseButton(GLFWwindow* win, int button, int action, double mx, double my,
                       const FontAtlas& atlas, double now) {
        mouseX_ = mx;
        mouseY_ = my;

        // Handle inline edit clicks
        if (inlineEditMode_ != InlineEditMode::None) {
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
                if (inlineEditBox_.hitTest(mx, my)) {
                    inlineEditBox_.onMouseButton(win, button, action, mx, my, atlas, now);
                    return true;
                }
                commitInlineEdit();
                return false;
            }
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
                inlineEditBox_.onMouseButton(win, button, action, mx, my, atlas, now);
                return true;
            }
        }

        // Handle context menu clicks
        if (menuOpen_) {
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
                if (createSubmenuOpen_ && pointInRect(mx, my, subX_, subY_, subW_, subH_)) {
                    const int subIdx = submenuItemAt(my, atlas);
                    menuOpen_ = false;
                    createSubmenuOpen_ = false;
                    if (subIdx == 0) beginCreate(false, atlas);
                    else if (subIdx == 1) beginCreate(true, atlas);
                    return true;
                }
                if (pointInRect(mx, my, menuX_, menuY_, menuW_, menuH_)) {
                    const int itemIdx = menuItemAt(my, atlas);
                    if (itemIdx == 2) {
                        createSubmenuOpen_ = true;
                        return true;
                    }
                    menuOpen_ = false;
                    createSubmenuOpen_ = false;
                    executeMenuAction(itemIdx, atlas);
                    return true;
                }
                menuOpen_ = false;
                createSubmenuOpen_ = false;
            }
        }

        // Release drag & drop
        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
            if (draggingEntry_) {
                finishDragDrop();
                draggingEntry_ = false;
                dragCandidate_ = -1;
                dropRowIdx_ = -1;
                return true;
            }
            dragCandidate_ = -1;
            return false;
        }

        if (!hitTest(mx, my)) return false;
        focused_ = true;

        if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
            onMouseMove(mx, my, atlas, now);
            if (hoveredIndex_ >= 0 && hoveredIndex_ < static_cast<int>(entries_.size())) {
                const Entry& e = entries_[static_cast<size_t>(hoveredIndex_)];
                contextTargetPath_ = e.path;
                contextTargetIsDir_ = e.isDir;
                selectedPath_ = e.path;
            } else {
                contextTargetPath_ = rootPath_;
                contextTargetIsDir_ = true;
            }
            openContextMenu(mx, my, atlas);
            return true;
        }

        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
            onMouseMove(mx, my, atlas, now);
            if (hoveredIndex_ < 0 || hoveredIndex_ >= static_cast<int>(entries_.size())) {
                return true;
            }
            dragCandidate_ = hoveredIndex_;
            dragStartX_ = mx;
            dragStartY_ = my;
            dropRowIdx_ = hoveredIndex_;

            const Entry entry = entries_[static_cast<size_t>(hoveredIndex_)];
            contextTargetPath_ = entry.path;
            contextTargetIsDir_ = entry.isDir;
            selectedPath_ = entry.path;

            if (entry.isDir) {
                if (expanded_.count(entry.path)) expanded_.erase(entry.path);
                else expanded_.insert(entry.path);
                rebuildTree();
            } else {
                if (onOpenFile_) onOpenFile_(entry.path);
            }
            return true;
        }

        return false;
    }

    void onKey(GLFWwindow* win, int key, int action, int mods, const FontAtlas& atlas, double now) {
        if (!focused_) return;
        if (inlineEditMode_ != InlineEditMode::None) {
            inlineEditBox_.onKey(win, key, action, mods, atlas, now);
            return;
        }
        if (action != GLFW_PRESS) return;

        if (key == GLFW_KEY_ESCAPE && menuOpen_) {
            menuOpen_ = false;
            createSubmenuOpen_ = false;
            return;
        }

        const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
        if (ctrl && key == GLFW_KEY_C) {
            copyTargetToClipboard(false);
        } else if (ctrl && key == GLFW_KEY_X) {
            copyTargetToClipboard(true);
        } else if (ctrl && key == GLFW_KEY_V) {
            pasteFromClipboard();
        } else if (ctrl && key == GLFW_KEY_N) {
            beginCreate(false, atlas);
        } else if (key == GLFW_KEY_DELETE) {
            deleteTarget();
        } else if (key == GLFW_KEY_F2) {
            beginRename(atlas);
        }
    }

    void onChar(unsigned int codepoint, const FontAtlas& atlas, double now) {
        if (!focused_ || inlineEditMode_ == InlineEditMode::None) return;
        inlineEditBox_.onChar(codepoint, atlas, now);
    }

    void onScroll(double yoffset, const FontAtlas& atlas) {
        const float stepY = rowHeight(atlas) * 3.0f;
        const float viewH = std::max(0.0f, height_ - headerHeight(atlas) - padding_);
        const float contentH = static_cast<float>(entries_.size()) * rowHeight(atlas);
        const float maxScroll = std::max(0.0f, contentH - viewH);
        scrollY_ = std::clamp(scrollY_ - static_cast<float>(yoffset) * stepY, 0.0f, maxScroll);
    }

    void updateDragScroll(float dt, const FontAtlas& atlas) {
        if (!draggingEntry_) return;
        const float listTop = y_ + headerHeight(atlas) + 4.0f;
        const float listBottom = y_ + height_ - padding_;
        const float viewH = std::max(0.0f, listBottom - listTop);
        const float contentH = static_cast<float>(entries_.size()) * rowHeight(atlas);
        const float maxScroll = std::max(0.0f, contentH - viewH);
        constexpr float kEdgeZone = 28.0f;
        constexpr float kScrollSpeed = 240.0f;

        if (mouseY_ < listTop + kEdgeZone) {
            scrollY_ = std::max(0.0f, scrollY_ - kScrollSpeed * dt);
            updateDropRow(mouseY_, atlas);
        } else if (mouseY_ > listBottom - kEdgeZone) {
            scrollY_ = std::min(maxScroll, scrollY_ + kScrollSpeed * dt);
            updateDropRow(mouseY_, atlas);
        }
    }

    void render(UIRenderer& renderer, double now) {
        const FontAtlas& atlas = renderer.atlas();
        const float charW = atlas.charAdvance();
        const float rowH = rowHeight(atlas);
        const float hdrH = headerHeight(atlas);

        renderer.drawRect(x_, y_, width_, height_, bgColor_);
        renderer.drawRectOutline(x_, y_, width_, height_, 1.0f,
                                 focused_ ? hexColor(0x8C3270) : borderColor_);

        // Header
        renderer.drawRect(x_, y_, width_, hdrH, headerBgColor_);
        renderer.drawRect(x_, y_ + hdrH - 1.0f, width_, 1.0f, borderColor_);

        std::string title = TextEncoding::pathToUtf8(rootPath_.filename());
        if (title.empty()) title = TextEncoding::pathToUtf8(rootPath_);
        title = "EXPLORER: " + title;

        renderer.setScissor(
            static_cast<int32_t>(x_ + 6.0f),
            static_cast<int32_t>(y_),
            static_cast<uint32_t>(std::max(0.0f, width_ - 12.0f)),
            static_cast<uint32_t>(hdrH)
        );
        renderer.drawText(
            TextEncoding::utf8ToUtf32(title),
            x_ + 10.0f,
            y_ + 8.0f + atlas.ascent(),
            hexColor(0xF1FA8C)
        );
        renderer.resetScissor();

        const float listX = x_ + padding_;
        const float listY = y_ + hdrH + 4.0f;
        const float listH = std::max(0.0f, height_ - hdrH - 4.0f - padding_);

        renderer.setScissor(
            static_cast<int32_t>(std::floor(x_ + 1.0f)),
            static_cast<int32_t>(std::floor(listY)),
            static_cast<uint32_t>(std::ceil(std::max(0.0f, width_ - 2.0f))),
            static_cast<uint32_t>(std::ceil(listH))
        );

        size_t visualSlot = 0;
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (draggingEntry_ && static_cast<int>(i) == dragCandidate_) continue;
            if (draggingEntry_ && static_cast<int>(visualSlot) == dropRowIdx_) {
                // Empty gap showing where the dragged file/folder will land
                const float gapY = std::floor(listY + static_cast<float>(visualSlot) * rowH - scrollY_);
                renderer.drawRect(x_ + 2.0f, gapY, width_ - 4.0f, rowH, hexColor(0x3D102E));
                ++visualSlot;
            }

            const Entry& e = entries_[i];
            const float ry = std::floor(listY + static_cast<float>(visualSlot) * rowH - scrollY_);
            ++visualSlot;
            if (ry + rowH < listY || ry > listY + listH) continue;

            const float baselineY = ry + 2.0f + atlas.ascent();

            const bool isSelected = (!selectedPath_.empty() && e.path == selectedPath_);
            if (isSelected) {
                renderer.drawRect(x_ + 1.0f, ry, width_ - 2.0f, rowH, selectedBgColor_);
                renderer.drawRect(x_ + 1.0f, ry, 3.0f, rowH, hexColor(0xFF79C6));
            } else if (static_cast<int>(i) == hoveredIndex_ && !draggingEntry_) {
                renderer.drawRect(x_ + 1.0f, ry, width_ - 2.0f, rowH, hoverBgColor_);
            }

            renderer.drawText(TextEncoding::utf8ToUtf32(e.prefix), listX, baselineY, treeLineColor_);

            const float nameX = listX + static_cast<float>(e.prefixCols) * charW;
            const bool isEditingThis =
                (inlineEditMode_ == InlineEditMode::Rename && e.path == inlineTargetPath_) ||
                ((inlineEditMode_ == InlineEditMode::CreateFile || inlineEditMode_ == InlineEditMode::CreateFolder) && e.isPlaceholder);

            if (isEditingThis) {
                inlineEditBox_.setBounds(nameX, ry, std::max(40.0f, x_ + width_ - padding_ - nameX), rowH);
                inlineEditBox_.render(renderer, now);
                continue;
            }

            const bool isCut = (cutPaths_.count(e.path) > 0);
            glm::vec4 nameColor = e.isDir ? dirColor_ : fileColor_;
            if (isCut) nameColor.a = 0.42f;
            const std::u32string nameU32 = TextEncoding::utf8ToUtf32(e.displayName);

            const float rightReserve = e.isDir ? (charW * 2.5f) : 4.0f;
            const float maxNameW = std::max(0.0f, (x_ + width_ - padding_ - rightReserve) - nameX);
            const size_t maxChars = static_cast<size_t>(std::max(0.0f, std::floor(maxNameW / charW)));

            std::u32string clippedName = nameU32;
            if (clippedName.size() > maxChars && maxChars > 1) {
                clippedName.resize(maxChars - 1);
                clippedName.push_back(U'~');
            } else if (clippedName.size() > maxChars) {
                clippedName.resize(maxChars);
            }
            renderer.drawText(clippedName, nameX, baselineY, nameColor);

            if (e.isDir) {
                const char32_t marker = e.isExpanded ? U'v' : U'>';
                const float markerX = x_ + width_ - padding_ - charW;
                renderer.drawChar(static_cast<uint32_t>(marker), markerX, baselineY, hexColor(0xFF79C6));
            }
        }

        if (draggingEntry_ && dragCandidate_ >= 0 && dragCandidate_ < static_cast<int>(entries_.size())) {
            const float fy = std::round(static_cast<float>(mouseY_) - rowH * 0.5f);
            renderer.drawRect(x_ + 4.0f, fy, width_ - 8.0f, rowH, hexColor(0x5A1A48));
            renderer.drawText(TextEncoding::utf8ToUtf32(entries_[static_cast<size_t>(dragCandidate_)].displayName),
                              listX + 8.0f, fy + 2.0f + atlas.ascent(), hexColor(0xFFFFFF));
        }

        renderer.resetScissor();
    }

    void renderOverlay(UIRenderer& renderer) const {
        if (!menuOpen_) return;
        const FontAtlas& atlas = renderer.atlas();
        const std::vector<const char*> items = {
            "Copy",
            "Cut",
            "New       >",
            "Rename",
            "Delete",
            "Paste"
        };
        const bool canPaste = ClipboardFiles::hasClipboardFiles();
        drawMenuBox(renderer, atlas, menuX_, menuY_, menuW_, menuH_, items, hoveredMenuItem_, canPaste ? -1 : 5);

        if (createSubmenuOpen_) {
            const std::vector<const char*> subItems = { "File", "Folder" };
            drawMenuBox(renderer, atlas, subX_, subY_, subW_, subH_, subItems, hoveredSubItem_, -1);
        }
    }

private:
    enum class InlineEditMode { None, Rename, CreateFile, CreateFolder };

    struct Entry {
        std::filesystem::path path;
        std::string prefix;
        size_t prefixCols = 0;
        std::string displayName;
        bool isDir = false;
        bool isExpanded = false;
        bool isPlaceholder = false;
    };

    float x_ = 50.0f;
    float y_ = 0.0f;
    float width_ = 250.0f;
    float height_ = 800.0f;
    float padding_ = 8.0f;
    float windowW_ = 1280.0f;
    float windowH_ = 800.0f;

    glm::vec4 bgColor_ = hexColor(0x2E0922);
    glm::vec4 headerBgColor_ = hexColor(0x210618);
    glm::vec4 borderColor_ = hexColor(0x52183F);
    glm::vec4 hoverBgColor_ = hexColor(0x451235);
    glm::vec4 selectedBgColor_ = hexColor(0x5A1A48);
    glm::vec4 treeLineColor_ = hexColor(0x8C587A);
    glm::vec4 dirColor_ = hexColor(0x8BE9FD);
    glm::vec4 fileColor_ = hexColor(0xFFFFFF);

    std::filesystem::path rootPath_;
    std::filesystem::path selectedPath_;
    std::filesystem::path contextTargetPath_;
    bool contextTargetIsDir_ = true;

    std::set<std::filesystem::path> expanded_;
    std::set<std::filesystem::path> cutPaths_;
    std::vector<Entry> entries_;
    int hoveredIndex_ = -1;
    float scrollY_ = 0.0f;
    bool focused_ = false;
    double mouseX_ = 0.0;
    double mouseY_ = 0.0;

    // Context menu
    bool menuOpen_ = false;
    bool createSubmenuOpen_ = false;
    float menuX_ = 0.0f, menuY_ = 0.0f, menuW_ = 210.0f, menuH_ = 170.0f;
    float subX_ = 0.0f, subY_ = 0.0f, subW_ = 130.0f, subH_ = 74.0f;
    int hoveredMenuItem_ = -1;
    int hoveredSubItem_ = -1;

    // Inline create/rename
    InlineEditMode inlineEditMode_ = InlineEditMode::None;
    std::filesystem::path inlineTargetPath_;
    std::filesystem::path inlineParentDir_;
    UIConsoleTextBox inlineEditBox_;

    // Drag & Drop
    int dragCandidate_ = -1;
    bool draggingEntry_ = false;
    double dragStartX_ = 0.0;
    double dragStartY_ = 0.0;
    int dropRowIdx_ = -1;

    OpenFileCallback onOpenFile_;
    RenameCallback onFileRenamed_;
    DeleteCallback onFileDeleted_;

    static bool pointInRect(double px, double py, float x, float y, float w, float h) {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }

    static float rowHeight(const FontAtlas& atlas) {
        return atlas.lineHeight() + 4.0f;
    }

    static float headerHeight(const FontAtlas& atlas) {
        return std::round(atlas.lineHeight() + 10.0f);
    }

    std::filesystem::path activeTargetPath() const {
        if (!contextTargetPath_.empty()) return contextTargetPath_;
        if (!selectedPath_.empty()) return selectedPath_;
        return rootPath_;
    }

    std::filesystem::path activeTargetParentDir() const {
        const auto p = activeTargetPath();
        std::error_code ec;
        if (std::filesystem::is_directory(p, ec)) return p;
        return p.parent_path();
    }

    void openContextMenu(double mx, double my, const FontAtlas& atlas) {
        const float charW = atlas.charAdvance();
        const float rh = rowHeight(atlas);
        menuW_ = std::round(16.0f * charW);
        menuH_ = std::round(6.0f * rh + 16.0f);
        menuX_ = std::round(std::min(static_cast<float>(mx), std::max(0.0f, windowW_ - menuW_ - 10.0f)));
        menuY_ = std::round(std::min(static_cast<float>(my), std::max(0.0f, windowH_ - menuH_ - 10.0f)));

        subW_ = std::round(11.0f * charW);
        subH_ = std::round(2.0f * rh + 16.0f);
        subX_ = std::round(menuX_ + menuW_ - 4.0f);
        subY_ = std::round(menuY_ + 8.0f + 2.0f * rh);

        menuOpen_ = true;
        createSubmenuOpen_ = false;
        hoveredMenuItem_ = -1;
        hoveredSubItem_ = -1;
    }

    int menuItemAt(double my, const FontAtlas& atlas) const {
        const float top = menuY_ + 8.0f;
        const int idx = static_cast<int>(std::floor((static_cast<float>(my) - top) / rowHeight(atlas)));
        return (idx >= 0 && idx < 6) ? idx : -1;
    }

    int submenuItemAt(double my, const FontAtlas& atlas) const {
        const float top = subY_ + 8.0f;
        const int idx = static_cast<int>(std::floor((static_cast<float>(my) - top) / rowHeight(atlas)));
        return (idx >= 0 && idx < 2) ? idx : -1;
    }

    void updateMenuHover(double mx, double my, const FontAtlas& atlas) {
        hoveredMenuItem_ = pointInRect(mx, my, menuX_, menuY_, menuW_, menuH_) ? menuItemAt(my, atlas) : -1;
        if (hoveredMenuItem_ == 2) createSubmenuOpen_ = true;
        else if (hoveredMenuItem_ >= 0) createSubmenuOpen_ = false;

        hoveredSubItem_ = (createSubmenuOpen_ && pointInRect(mx, my, subX_, subY_, subW_, subH_))
            ? submenuItemAt(my, atlas) : -1;
    }

    void executeMenuAction(int idx, const FontAtlas& atlas) {
        switch (idx) {
        case 0: copyTargetToClipboard(false); break;
        case 1: copyTargetToClipboard(true); break;
        case 3: beginRename(atlas); break;
        case 4: deleteTarget(); break;
        case 5: pasteFromClipboard(); break;
        default: break;
        }
    }

    void drawMenuBox(UIRenderer& renderer, const FontAtlas& atlas,
                     float bx, float by, float bw, float bh,
                     const std::vector<const char*>& items, int hoveredIdx, int disabledIdx) const {
        const float rh = rowHeight(atlas);
        constexpr float kOuterPad = 4.0f;
        constexpr float kInnerPad = 8.0f;

        renderer.drawRect(bx, by, bw, bh, hexColor(0x3A0D2B));
        renderer.drawRectOutline(bx + kOuterPad, by + kOuterPad,
                                 std::max(0.0f, bw - 2.0f * kOuterPad),
                                 std::max(0.0f, bh - 2.0f * kOuterPad),
                                 1.0f, hexColor(0x8C3270));

        const float hlX = bx + kOuterPad + 2.0f;
        const float hlW = std::max(0.0f, bw - 2.0f * (kOuterPad + 2.0f));

        for (size_t i = 0; i < items.size(); ++i) {
            const float iy = by + kInnerPad + static_cast<float>(i) * rh;
            if (static_cast<int>(i) == hoveredIdx && static_cast<int>(i) != disabledIdx) {
                renderer.drawRect(hlX, iy, hlW, rh, hexColor(0x5A1A48));
            }
            const glm::vec4 fg = (static_cast<int>(i) == disabledIdx) ? hexColor(0x7A556E) : hexColor(0xFFFFFF);
            renderer.drawText(TextEncoding::utf8ToUtf32(items[i]),
                              bx + kOuterPad + 8.0f, iy + 2.0f + atlas.ascent(), fg);
        }
    }

    void copyTargetToClipboard(bool isCut) {
        const auto target = activeTargetPath();
        if (target.empty() || target == rootPath_) return;
        cutPaths_.clear();
        if (ClipboardFiles::setClipboardFiles({ target }, isCut) && isCut) {
            cutPaths_.insert(target);
        }
    }

    void pasteFromClipboard() {
        const auto payload = ClipboardFiles::getClipboardFiles();
        if (payload.paths.empty()) return;
        const auto destDir = activeTargetParentDir();
        std::error_code ec;

        for (const auto& src : payload.paths) {
            if (!std::filesystem::exists(src, ec)) continue;
            auto dest = destDir / src.filename();
            if (dest == src || std::filesystem::exists(dest, ec)) {
                const std::string stem = TextEncoding::pathToUtf8(src.stem());
                const std::string ext = TextEncoding::pathToUtf8(src.extension());
                int n = 1;
                do {
                    dest = destDir / TextEncoding::utf8ToPath(stem + "_copy" + (n > 1 ? std::to_string(n) : "") + ext);
                    ++n;
                } while (std::filesystem::exists(dest, ec));
            }
            if (payload.isMove) {
                std::filesystem::rename(src, dest, ec);
                if (!ec && onFileRenamed_) onFileRenamed_(src, dest);
            } else {
                std::filesystem::copy(src, dest, std::filesystem::copy_options::recursive, ec);
            }
        }
        cutPaths_.clear();
        if (payload.isMove) ClipboardFiles::clearClipboardIfFiles();
        rebuildTree();
    }

    void deleteTarget() {
        const auto target = activeTargetPath();
        if (target.empty() || target == rootPath_) return;
        std::error_code ec;
        std::filesystem::remove_all(target, ec);
        if (!ec) {
            if (selectedPath_ == target) selectedPath_.clear();
            if (onFileDeleted_) onFileDeleted_(target);
            rebuildTree();
        }
    }

    void beginRename(const FontAtlas& atlas) {
        const auto target = activeTargetPath();
        if (target.empty() || target == rootPath_) return;
        inlineEditMode_ = InlineEditMode::Rename;
        inlineTargetPath_ = target;
        inlineEditBox_.setText(TextEncoding::pathToUtf8(target.filename()));
        inlineEditBox_.setFocused(true);
        // Select all text for fast rename
        inlineEditBox_.onKey(nullptr, GLFW_KEY_A, GLFW_PRESS, GLFW_MOD_CONTROL, atlas, 0.0);
    }

    void beginCreate(bool isFolder, const FontAtlas& atlas) {
        (void)atlas;
        inlineParentDir_ = activeTargetParentDir();
        if (inlineParentDir_ != rootPath_) {
            expanded_.insert(inlineParentDir_);
        }
        inlineEditMode_ = isFolder ? InlineEditMode::CreateFolder : InlineEditMode::CreateFile;
        inlineEditBox_.setText("");
        inlineEditBox_.setFocused(true);
        rebuildTree();
    }

    void commitInlineEdit() {
        if (inlineEditMode_ == InlineEditMode::None) return;
        const std::string name = inlineEditBox_.getText();
        const InlineEditMode mode = inlineEditMode_;
        inlineEditMode_ = InlineEditMode::None;
        inlineEditBox_.setFocused(false);

        if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
            rebuildTree();
            return;
        }

        std::error_code ec;
        if (mode == InlineEditMode::Rename) {
            const auto newPath = inlineTargetPath_.parent_path() / TextEncoding::utf8ToPath(name);
            if (newPath != inlineTargetPath_ && !std::filesystem::exists(newPath, ec)) {
                std::filesystem::rename(inlineTargetPath_, newPath, ec);
                if (!ec) {
                    selectedPath_ = newPath;
                    if (onFileRenamed_) onFileRenamed_(inlineTargetPath_, newPath);
                }
            }
        } else if (mode == InlineEditMode::CreateFile) {
            const auto newPath = inlineParentDir_ / TextEncoding::utf8ToPath(name);
            if (!std::filesystem::exists(newPath, ec)) {
                std::ofstream out(newPath, std::ios::binary);
            }
            selectedPath_ = newPath;
            rebuildTree();
            if (onOpenFile_) onOpenFile_(newPath);
            return;
        } else if (mode == InlineEditMode::CreateFolder) {
            const auto newPath = inlineParentDir_ / TextEncoding::utf8ToPath(name);
            std::filesystem::create_directories(newPath, ec);
            selectedPath_ = newPath;
        }
        rebuildTree();
    }

    void cancelInlineEdit() {
        inlineEditMode_ = InlineEditMode::None;
        inlineEditBox_.setFocused(false);
        rebuildTree();
    }

    void updateDropRow(double my, const FontAtlas& atlas) {
        const float listTop = y_ + headerHeight(atlas) + 4.0f;
        const int totalSlots = std::max(1, static_cast<int>(entries_.size()));
        int slot = static_cast<int>(std::floor((static_cast<float>(my) - listTop + scrollY_) / rowHeight(atlas)));
        dropRowIdx_ = std::clamp(slot, 0, totalSlots - 1);
    }

    void finishDragDrop() {
        if (dragCandidate_ < 0 || dragCandidate_ >= static_cast<int>(entries_.size()) || dropRowIdx_ < 0) return;
        const Entry& src = entries_[static_cast<size_t>(dragCandidate_)];

        // Find the target entry at dropRowIdx_ (skipping dragCandidate_)
        std::filesystem::path destDir = rootPath_;
        int slot = 0;
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (static_cast<int>(i) == dragCandidate_) continue;
            if (slot == dropRowIdx_) {
                const Entry& dst = entries_[i];
                destDir = dst.isDir ? dst.path : dst.path.parent_path();
                break;
            }
            ++slot;
        }

        if (destDir == src.path.parent_path() || destDir == src.path) return;
        // Prevent moving a folder into its own descendant
        const std::string srcStr = TextEncoding::pathToUtf8(src.path.lexically_normal());
        const std::string dstStr = TextEncoding::pathToUtf8(destDir.lexically_normal());
        if (src.isDir && dstStr.size() >= srcStr.size() && dstStr.compare(0, srcStr.size(), srcStr) == 0) {
            return;
        }

        std::error_code ec;
        const auto newPath = destDir / src.path.filename();
        if (!std::filesystem::exists(newPath, ec)) {
            std::filesystem::rename(src.path, newPath, ec);
            if (!ec) {
                selectedPath_ = newPath;
                if (onFileRenamed_) onFileRenamed_(src.path, newPath);
                rebuildTree();
            }
        }
    }

    void rebuildTree() {
        entries_.clear();
        if (rootPath_.empty()) return;
        std::vector<bool> ancestorHasMore;
        appendDir(rootPath_, ancestorHasMore, 0);
        hoveredIndex_ = -1;
    }

    void appendDir(const std::filesystem::path& dir, std::vector<bool>& ancestorHasMore, int depth) {
        if (depth > 8) return;
        std::error_code ec;
        std::vector<std::filesystem::directory_entry> items;
        for (const auto& de : std::filesystem::directory_iterator(dir, ec)) {
            items.push_back(de);
        }
        if (ec) return;

        std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
            std::error_code ec1, ec2;
            const bool da = a.is_directory(ec1);
            const bool db = b.is_directory(ec2);
            if (da != db) return da > db;
            return a.path().filename().wstring() < b.path().filename().wstring();
        });

        // Insert virtual placeholder row when creating inside this directory
        if ((inlineEditMode_ == InlineEditMode::CreateFile || inlineEditMode_ == InlineEditMode::CreateFolder) &&
            dir == inlineParentDir_) {
            std::string prefix;
            for (bool hasMore : ancestorHasMore) prefix += hasMore ? "|  " : "   ";
            prefix += "|- ";
            Entry ph{};
            ph.prefix = prefix;
            ph.prefixCols = prefix.size();
            ph.isDir = (inlineEditMode_ == InlineEditMode::CreateFolder);
            ph.isPlaceholder = true;
            entries_.push_back(std::move(ph));
        }

        for (size_t i = 0; i < items.size(); ++i) {
            const auto& de = items[i];
            const bool isLast = (i + 1 == items.size());
            std::error_code dirEc;
            const bool isDir = de.is_directory(dirEc);
            const bool isExp = isDir && (expanded_.count(de.path()) > 0);

            std::string prefix;
            for (bool hasMore : ancestorHasMore) {
                prefix += hasMore ? "|  " : "   ";
            }
            prefix += "|- ";

            Entry e{};
            e.path = de.path();
            e.prefix = prefix;
            e.prefixCols = prefix.size();
            e.displayName = TextEncoding::pathToUtf8(de.path().filename());
            if (isDir) e.displayName += "/";
            e.isDir = isDir;
            e.isExpanded = isExp;
            entries_.push_back(std::move(e));

            if (isExp) {
                ancestorHasMore.push_back(!isLast);
                appendDir(de.path(), ancestorHasMore, depth + 1);
                ancestorHasMore.pop_back();
            }
        }
    }
};
