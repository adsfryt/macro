#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/FontAtlas.hpp"
#include "core/VulkanUIEngine.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class UITabBar {
public:
    static constexpr float kMaxTabWidth = 250.0f;

    using SelectCallback = std::function<void(size_t index)>;
    using CloseCallback = std::function<void(size_t index)>;
    using ReorderCallback = std::function<void(size_t fromIndex, size_t toIndex)>;

    void setBounds(float x, float y, float width, float height) {
        x_ = x;
        y_ = y;
        width_ = width;
        height_ = height;
    }

    void setCallbacks(SelectCallback onSelect, CloseCallback onClose, ReorderCallback onReorder = nullptr) {
        onSelect_ = std::move(onSelect);
        onClose_ = std::move(onClose);
        onReorder_ = std::move(onReorder);
    }

    void setTabs(const std::vector<std::filesystem::path>& paths,
                 const std::vector<bool>& modifiedFlags,
                 int activeIndex,
                 const FontAtlas& atlas) {
        paths_ = paths;
        modified_ = modifiedFlags;
        activeIndex_ = activeIndex;
        rebuildLayout(atlas);
    }

    bool hitTest(double mx, double my) const {
        return mx >= x_ && mx <= x_ + width_ && my >= y_ && my <= y_ + height_;
    }

    void onMouseMove(double mx, double my) {
        dragMouseX_ = static_cast<float>(mx);
        if (dragCandidate_ >= 0 && !draggingTab_) {
            if (std::abs(dragMouseX_ - dragStartX_) > 5.0f) {
                draggingTab_ = true;
            }
        }
        if (draggingTab_) {
            updateDropTarget();
            return;
        }

        hoveredTab_ = -1;
        hoveredClose_ = -1;
        if (!hitTest(mx, my)) return;

        for (size_t i = 0; i < tabs_.size(); ++i) {
            const auto& t = tabs_[i];
            const float tx = t.x - scrollX_;
            if (mx >= tx && mx <= tx + t.w && my >= y_ && my <= y_ + height_) {
                hoveredTab_ = static_cast<int>(i);
                const float cx = tx + t.w - closeAreaWidth();
                if (mx >= cx && mx <= tx + t.w) {
                    hoveredClose_ = static_cast<int>(i);
                }
                break;
            }
        }
    }

    bool onMouseButton(int button, int action, double mx, double my) {
        if (button != GLFW_MOUSE_BUTTON_LEFT) return false;

        if (action == GLFW_RELEASE) {
            if (draggingTab_) {
                const int from = dragCandidate_;
                const int to = dropTarget_;
                draggingTab_ = false;
                dragCandidate_ = -1;
                dropTarget_ = -1;
                if (from >= 0 && to >= 0 && from != to && onReorder_) {
                    onReorder_(static_cast<size_t>(from), static_cast<size_t>(to));
                }
                return true;
            }
            dragCandidate_ = -1;
            return false;
        }

        if (action != GLFW_PRESS || !hitTest(mx, my)) return false;

        onMouseMove(mx, my);
        if (hoveredClose_ >= 0) {
            if (onClose_) onClose_(static_cast<size_t>(hoveredClose_));
            return true;
        }
        if (hoveredTab_ >= 0) {
            dragCandidate_ = hoveredTab_;
            dragStartX_ = static_cast<float>(mx);
            dragMouseX_ = dragStartX_;
            dragOffsetInTab_ = dragStartX_ - (tabs_[static_cast<size_t>(hoveredTab_)].x - scrollX_);
            dropTarget_ = hoveredTab_;
            if (onSelect_) onSelect_(static_cast<size_t>(hoveredTab_));
            return true;
        }
        return true;
    }

    void onScroll(double xoffset, double yoffset, const FontAtlas& atlas) {
        const float delta = (xoffset != 0.0) ? static_cast<float>(xoffset) : static_cast<float>(yoffset);
        const float step = atlas.charAdvance() * 4.0f;
        const float maxSX = std::max(0.0f, totalWidth_ - width_);
        scrollX_ = std::clamp(scrollX_ - delta * step, 0.0f, maxSX);
    }

    void updateDragScroll(float dt) {
        if (!draggingTab_) return;
        const float maxSX = std::max(0.0f, totalWidth_ - width_);
        constexpr float kEdgeZone = 32.0f;
        constexpr float kScrollSpeed = 280.0f;
        if (dragMouseX_ < x_ + kEdgeZone) {
            scrollX_ = std::max(0.0f, scrollX_ - kScrollSpeed * dt);
            updateDropTarget();
        } else if (dragMouseX_ > x_ + width_ - kEdgeZone) {
            scrollX_ = std::min(maxSX, scrollX_ + kScrollSpeed * dt);
            updateDropTarget();
        }
    }

    void ensureActiveVisible() {
        if (activeIndex_ < 0 || activeIndex_ >= static_cast<int>(tabs_.size())) return;
        const auto& t = tabs_[static_cast<size_t>(activeIndex_)];
        if (t.x < scrollX_) {
            scrollX_ = t.x;
        } else if (t.x + t.w > scrollX_ + width_) {
            scrollX_ = std::max(0.0f, t.x + t.w - width_);
        }
        const float maxSX = std::max(0.0f, totalWidth_ - width_);
        scrollX_ = std::clamp(scrollX_, 0.0f, maxSX);
    }

    void render(UIRenderer& renderer) const {
        const FontAtlas& atlas = renderer.atlas();
        const float charW = atlas.charAdvance();

        renderer.drawRect(x_, y_, width_, height_, hexColor(0x200517));
        renderer.drawRect(x_, y_ + height_ - 1.0f, width_, 1.0f, hexColor(0x52183F));

        if (tabs_.empty()) return;

        renderer.setScissor(
            static_cast<int32_t>(std::floor(x_)),
            static_cast<int32_t>(std::floor(y_)),
            static_cast<uint32_t>(std::ceil(std::max(0.0f, width_))),
            static_cast<uint32_t>(std::ceil(std::max(0.0f, height_)))
        );

        const float textY = std::round(y_ + (height_ - atlas.lineHeight()) * 0.5f + atlas.ascent());

        auto drawSingleTab = [&](size_t i, float tx) {
            const TabVisual& t = tabs_[i];
            if (tx + t.w < x_ || tx > x_ + width_) return;

            const bool isActive = (static_cast<int>(i) == activeIndex_);
            const bool isHovered = (static_cast<int>(i) == hoveredTab_) && !draggingTab_;

            const glm::vec4 bg = isActive
                ? hexColor(0x2E0922)
                : (isHovered ? hexColor(0x360C27) : hexColor(0x24061A));
            renderer.drawRect(tx, y_ + 1.0f, t.w, std::max(0.0f, height_ - 2.0f), bg);

            if (isActive) {
                renderer.drawRectOutline(tx, y_ + 1.0f, t.w, std::max(0.0f, height_ - 2.0f), 1.0f, hexColor(0xFF79C6));
            }

            const glm::vec4 labelColor = isActive ? hexColor(0xFFFFFF) : hexColor(0xB898AD);
            renderer.drawText(t.displayLabel, tx + kTabPadLeft, textY, labelColor);

            if (i < modified_.size() && modified_[i]) {
                const float starX = tx + kTabPadLeft + static_cast<float>(t.displayLabel.size()) * charW;
                renderer.drawChar(U'*', starX, textY, hexColor(0xFFB86C));
            }

            const bool closeHover = (static_cast<int>(i) == hoveredClose_) && !draggingTab_;
            const float closeX = std::round(tx + t.w - kTabPadRight - charW);
            const glm::vec4 closeColor = closeHover ? hexColor(0xFF5555) : (isActive ? hexColor(0xD8BFD0) : hexColor(0x8C587A));
            renderer.drawChar(U'x', closeX, textY, closeColor);
        };

        if (draggingTab_ && dragCandidate_ >= 0 && dragCandidate_ < static_cast<int>(tabs_.size())) {
            const float draggedW = tabs_[static_cast<size_t>(dragCandidate_)].w + 2.0f;
            float curX = x_ - scrollX_;
            int visualSlot = 0;
            for (size_t i = 0; i < tabs_.size(); ++i) {
                if (static_cast<int>(i) == dragCandidate_) continue;
                if (visualSlot == dropTarget_) {
                    // Empty gap showing where the dragged tab will land
                    curX += draggedW;
                }
                drawSingleTab(i, std::round(curX));
                curX += tabs_[i].w + 2.0f;
                ++visualSlot;
            }
            // Draw dragged tab floating on top
            const float floatX = std::round(std::clamp(dragMouseX_ - dragOffsetInTab_, x_, x_ + width_ - tabs_[static_cast<size_t>(dragCandidate_)].w));
            drawSingleTab(static_cast<size_t>(dragCandidate_), floatX);
        } else {
            for (size_t i = 0; i < tabs_.size(); ++i) {
                drawSingleTab(i, std::round(tabs_[i].x - scrollX_));
            }
        }

        renderer.resetScissor();
    }

private:
    struct TabVisual {
        std::u32string displayLabel;
        float x = 0.0f;
        float w = 0.0f;
    };

    static constexpr float kTabPadLeft = 10.0f;
    static constexpr float kTabPadRight = 10.0f;
    static constexpr float kLabelCloseGap = 10.0f;

    float x_ = 0.0f;
    float y_ = 0.0f;
    float width_ = 800.0f;
    float height_ = 36.0f;
    float scrollX_ = 0.0f;
    float totalWidth_ = 0.0f;

    std::vector<std::filesystem::path> paths_;
    std::vector<bool> modified_;
    std::vector<TabVisual> tabs_;
    int activeIndex_ = -1;
    int hoveredTab_ = -1;
    int hoveredClose_ = -1;

    SelectCallback onSelect_;
    CloseCallback onClose_;
    ReorderCallback onReorder_;

    int dragCandidate_ = -1;
    bool draggingTab_ = false;
    float dragStartX_ = 0.0f;
    float dragMouseX_ = 0.0f;
    float dragOffsetInTab_ = 0.0f;
    int dropTarget_ = -1;

    void updateDropTarget() {
        if (tabs_.empty()) return;
        const float centerX = dragMouseX_ - dragOffsetInTab_ + tabs_[static_cast<size_t>(dragCandidate_)].w * 0.5f + scrollX_;
        int slot = 0;
        for (size_t i = 0; i < tabs_.size(); ++i) {
            if (static_cast<int>(i) == dragCandidate_) continue;
            const float mid = tabs_[i].x + tabs_[i].w * 0.5f;
            if (centerX < mid) {
                dropTarget_ = slot;
                return;
            }
            ++slot;
        }
        dropTarget_ = slot;
    }

    static float closeAreaWidth() {
        return kTabPadRight + 16.0f;
    }

    static std::vector<std::string> splitParentComponents(const std::filesystem::path& p) {
        std::vector<std::string> parts;
        std::filesystem::path cur = p.parent_path();
        while (!cur.empty()) {
            std::string name = TextEncoding::pathToUtf8(cur.filename());
            if (name.empty()) break;
            parts.push_back(std::move(name));
            if (cur == cur.parent_path()) break;
            cur = cur.parent_path();
        }
        return parts; // nearest parent first: [parent, grandparent, ...]
    }

    void rebuildLayout(const FontAtlas& atlas) {
        tabs_.clear();
        totalWidth_ = 0.0f;
        if (paths_.empty()) {
            scrollX_ = 0.0f;
            return;
        }

        const float charW = atlas.charAdvance();
        const float overhead = kTabPadLeft + kLabelCloseGap + charW * 2.0f + kTabPadRight;
        const float maxTextW = std::max(charW * 3.0f, kMaxTabWidth - overhead);
        const size_t maxChars = static_cast<size_t>(std::floor(maxTextW / charW));

        const size_t n = paths_.size();
        std::vector<std::string> baseNames(n);
        std::vector<std::vector<std::string>> parents(n);
        std::vector<std::string> labels(n);
        std::vector<size_t> depths(n, 0);

        for (size_t i = 0; i < n; ++i) {
            baseNames[i] = TextEncoding::pathToUtf8(paths_[i].filename());
            if (baseNames[i].empty()) baseNames[i] = TextEncoding::pathToUtf8(paths_[i]);
            parents[i] = splitParentComponents(paths_[i]);
            labels[i] = baseNames[i];
        }

        auto buildAtDepth = [&](size_t idx, size_t d) {
            std::string s = baseNames[idx];
            for (size_t k = 0; k < d && k < parents[idx].size(); ++k) {
                s = parents[idx][k] + "/" + s;
            }
            return s;
        };

        // Disambiguate duplicate filenames by prepending parent folders until unique or exceeding kMaxTabWidth
        bool changed = true;
        while (changed) {
            changed = false;
            for (size_t i = 0; i < n; ++i) {
                bool hasDup = false;
                for (size_t j = 0; j < n; ++j) {
                    if (i != j && labels[i] == labels[j]) {
                        hasDup = true;
                        break;
                    }
                }
                if (hasDup && depths[i] < parents[i].size()) {
                    const std::string candidate = buildAtDepth(i, depths[i] + 1);
                    const std::u32string candU32 = TextEncoding::utf8ToUtf32(candidate);
                    if (candU32.size() <= maxChars) {
                        ++depths[i];
                        labels[i] = candidate;
                        changed = true;
                    }
                }
            }
        }

        float curX = x_;
        for (size_t i = 0; i < n; ++i) {
            std::u32string u32 = TextEncoding::utf8ToUtf32(labels[i]);
            if (u32.size() > maxChars) {
                if (maxChars > 3) {
                    u32.resize(maxChars - 3);
                    u32 += U"...";
                } else {
                    u32.resize(maxChars);
                }
            }

            const float tabW = std::min(
                kMaxTabWidth,
                std::round(overhead + static_cast<float>(u32.size()) * charW)
            );
            tabs_.push_back({ std::move(u32), curX, tabW });
            curX += tabW + 2.0f;
        }

        totalWidth_ = (curX > x_) ? (curX - x_ - 2.0f) : 0.0f;
        const float maxSX = std::max(0.0f, totalWidth_ - width_);
        scrollX_ = std::clamp(scrollX_, 0.0f, maxSX);
    }
};
