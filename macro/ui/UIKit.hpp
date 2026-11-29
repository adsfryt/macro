#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/FontAtlas.hpp"
#include "core/VulkanUIEngine.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace uikit {

struct UIRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(double px, double py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

struct UIEdges {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    static UIEdges all(float v) { return { v, v, v, v }; }
    static UIEdges xy(float h, float v) { return { h, v, h, v }; }
};

enum class UILayoutMode {
    None,   // Uses child relX/relY (and optional fill/anchor relative to parent content box)
    VStack, // Stacks visible children vertically inside parent content box with gap
    HStack  // Stacks visible children horizontally inside parent content box with gap
};

enum class UIAnchor {
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight
};

struct UITheme {
    glm::vec4 panelBg       = hexColor(0x2E0922);
    glm::vec4 panelAltBg    = hexColor(0x23071A);
    glm::vec4 controlBg     = hexColor(0x1E0516);
    glm::vec4 controlHover  = hexColor(0x360C27);
    glm::vec4 controlActive = hexColor(0x5A1A48);
    glm::vec4 border        = hexColor(0x52183F);
    glm::vec4 borderAccent  = hexColor(0xFF79C6);
    glm::vec4 dropdownBg    = hexColor(0x3A0D2B);
    glm::vec4 dropdownBorder= hexColor(0x8C3270);
    glm::vec4 textPrimary   = hexColor(0xFFFFFF);
    glm::vec4 textMuted     = hexColor(0xB898AD);
    glm::vec4 textAccent    = hexColor(0x8BE9FD);
    glm::vec4 textSuccess   = hexColor(0x50FA7B);
    glm::vec4 textWarning   = hexColor(0xF1FA8C);
};

inline const UITheme& defaultTheme() {
    static const UITheme kTheme{};
    return kTheme;
}

// Shared dropdown menu overlay utility used across Macro UI & UIKit controls
struct DropdownEntry {
    std::string id;
    std::string label;
    bool enabled = true;
};

struct DropdownMenuLayout {
    UIRect bounds;
    float rowH = 20.0f;
    float pad = 8.0f;
};

inline DropdownMenuLayout computeDropdownLayout(float anchorX, float anchorY, float minW,
                                                const std::vector<DropdownEntry>& items,
                                                const FontAtlas& atlas,
                                                float maxRight = 10000.0f,
                                                float maxBottom = 10000.0f,
                                                float fallbackFlipTopY = -1.0f) {
    DropdownMenuLayout out;
    out.rowH = atlas.lineHeight() + 4.0f;
    const float charW = atlas.charAdvance();
    size_t maxLen = 8;
    for (const auto& it : items) {
        maxLen = std::max(maxLen, it.label.size());
    }
    const float w = std::max(minW, std::round(static_cast<float>(maxLen) * charW + 24.0f));
    const float h = std::round(static_cast<float>(items.size()) * out.rowH + out.pad * 2.0f);
    float x = std::round(std::min(anchorX, std::max(6.0f, maxRight - w - 6.0f)));
    float y = std::round(anchorY);
    if (y + h > maxBottom && fallbackFlipTopY >= 0.0f && (fallbackFlipTopY - h) >= 6.0f) {
        y = std::round(fallbackFlipTopY - h);
    }
    out.bounds = { x, y, w, h };
    return out;
}

inline int hitTestDropdownItem(const DropdownMenuLayout& layout, int itemCount, double mx, double my) {
    if (!layout.bounds.contains(mx, my)) return -1;
    const int idx = static_cast<int>(std::floor((static_cast<float>(my) - (layout.bounds.y + layout.pad)) / layout.rowH));
    return (idx >= 0 && idx < itemCount) ? idx : -1;
}

inline void renderDropdownOverlay(UIRenderer& renderer, const DropdownMenuLayout& layout,
                                  const std::vector<DropdownEntry>& items,
                                  double mouseX, double mouseY, bool allowHover,
                                  const UITheme& theme = defaultTheme()) {
    const FontAtlas& atlas = renderer.atlas();
    const UIRect& b = layout.bounds;
    renderer.drawRect(b.x, b.y, b.w, b.h, theme.dropdownBg);
    renderer.drawRectOutline(b.x + 4.0f, b.y + 4.0f, b.w - 8.0f, b.h - 8.0f, 1.0f, theme.dropdownBorder);
    renderer.pushScissor(static_cast<int32_t>(b.x + 6.0f), static_cast<int32_t>(b.y + 6.0f),
                         static_cast<uint32_t>(std::max(0.0f, b.w - 12.0f)),
                         static_cast<uint32_t>(std::max(0.0f, b.h - 12.0f)));
    for (size_t i = 0; i < items.size(); ++i) {
        const float iy = b.y + layout.pad + static_cast<float>(i) * layout.rowH;
        const UIRect rowRect{ b.x + 6.0f, iy, b.w - 12.0f, layout.rowH };
        if (allowHover && items[i].enabled && rowRect.contains(mouseX, mouseY)) {
            renderer.drawRect(rowRect.x, rowRect.y, rowRect.w, rowRect.h, theme.controlActive);
        }
        const glm::vec4 fg = items[i].enabled ? theme.textPrimary : theme.textMuted;
        renderer.drawText(TextEncoding::utf8ToUtf32(items[i].label),
                          b.x + 12.0f, iy + 2.0f + atlas.ascent(), fg);
    }
    renderer.popScissor();
}

// ============================================================================
// Hierarchical Parent-Relative Block & Topmost Event System
// ============================================================================
class UIBlock : public std::enable_shared_from_this<UIBlock> {
public:
    using Ptr = std::shared_ptr<UIBlock>;

    virtual ~UIBlock() = default;

    // Tree management
    void addChild(const Ptr& child) {
        if (!child || child.get() == this) return;
        if (child->parent_ && child->parent_ != this) {
            child->parent_->removeChild(child);
        }
        child->parent_ = this;
        children_.push_back(child);
    }

    void removeChild(const Ptr& child) {
        children_.erase(
            std::remove_if(children_.begin(), children_.end(),
                           [&](const Ptr& p) { return p.get() == child.get(); }),
            children_.end());
        if (child && child->parent_ == this) {
            child->parent_ = nullptr;
        }
    }

    void clearChildren() {
        for (auto& c : children_) {
            if (c) c->parent_ = nullptr;
        }
        children_.clear();
    }

    UIBlock* parent() const { return parent_; }
    const std::vector<Ptr>& children() const { return children_; }

    // Parent-relative geometry & layout configuration
    void setPosition(float relX, float relY) { relX_ = relX; relY_ = relY; }
    void setSize(float w, float h) { prefW_ = w; prefH_ = h; }
    void setSizeFraction(float pctW, float pctH) { pctW_ = pctW; pctH_ = pctH; } // >0 uses fraction of parent content box
    void setFillParent(bool fillW, bool fillH) { fillW_ = fillW; fillH_ = fillH; }
    void setAnchor(UIAnchor anchor) { anchor_ = anchor; }
    void setPadding(const UIEdges& pad) { padding_ = pad; }
    void setLayoutMode(UILayoutMode mode, float gap = 4.0f) { layoutMode_ = mode; gap_ = gap; }

    void setZIndex(int z) { zIndex_ = z; }
    int zIndex() const { return zIndex_; }
    void setVisible(bool v) { visible_ = v; }
    bool isVisible() const { return visible_; }
    void setEnabled(bool e) { enabled_ = e; }
    bool isEnabled() const { return enabled_; }
    void setClipChildren(bool c) { clipChildren_ = c; }
    void setHitTestVisible(bool v) { hitTestVisible_ = v; }
    void setBlocksInputBelow(bool b) { blocksInputBelow_ = b; }
    bool blocksInputBelow() const { return blocksInputBelow_; }

    // Computed global screen-space bounds (resolved from parent)
    UIRect globalBounds() const { return { gx_, gy_, gw_, gh_ }; }
    UIRect contentBounds() const {
        return {
            gx_ + padding_.left,
            gy_ + padding_.top,
            std::max(0.0f, gw_ - padding_.left - padding_.right),
            std::max(0.0f, gh_ - padding_.top - padding_.bottom)
        };
    }

    bool isHovered() const { return hovered_; }

    // Recursive parent-relative layout pass
    void arrange(float parentContentX, float parentContentY, float parentContentW, float parentContentH, const FontAtlas& atlas) {
        if (!visible_) return;

        float targetW = prefW_;
        float targetH = prefH_;
        if (fillW_) targetW = std::max(0.0f, parentContentW - relX_);
        else if (pctW_ > 0.0f) targetW = std::round(parentContentW * pctW_);

        if (fillH_) targetH = std::max(0.0f, parentContentH - relY_);
        else if (pctH_ > 0.0f) targetH = std::round(parentContentH * pctH_);

        float x = parentContentX + relX_;
        float y = parentContentY + relY_;
        if (anchor_ == UIAnchor::TopRight || anchor_ == UIAnchor::BottomRight) {
            x = parentContentX + parentContentW - targetW - relX_;
        }
        if (anchor_ == UIAnchor::BottomLeft || anchor_ == UIAnchor::BottomRight) {
            y = parentContentY + parentContentH - targetH - relY_;
        }

        gx_ = std::round(x);
        gy_ = std::round(y);
        gw_ = std::round(targetW);
        gh_ = std::round(targetH);

        onArrange(atlas);
        arrangeChildren(atlas);
    }

    void arrangeAsRoot(float winW, float winH, const FontAtlas& atlas) {
        relX_ = 0.0f;
        relY_ = 0.0f;
        prefW_ = winW;
        prefH_ = winH;
        arrange(0.0f, 0.0f, winW, winH, atlas);
    }

    // Z-ordered render (respects parent scissor + child Z indices)
    void renderTree(UIRenderer& renderer, double now) {
        if (!visible_) return;
        onRender(renderer, now);

        if (!children_.empty()) {
            const UIRect cb = contentBounds();
            if (clipChildren_) {
                renderer.pushScissor(static_cast<int32_t>(cb.x), static_cast<int32_t>(cb.y),
                                     static_cast<uint32_t>(cb.w), static_cast<uint32_t>(cb.h));
            }
            std::vector<UIBlock*> ordered = sortedChildren();
            for (UIBlock* c : ordered) {
                c->renderTree(renderer, now);
            }
            if (clipChildren_) {
                renderer.popScissor();
            }
        }
    }

    void renderOverlaysTree(UIRenderer& renderer, const FontAtlas& atlas) {
        if (!visible_) return;
        onRenderOverlay(renderer, atlas);
        for (UIBlock* c : sortedChildren()) {
            c->renderOverlaysTree(renderer, atlas);
        }
    }

    // Strict topmost hit-testing in reverse render order (topmost overlay/child wins)
    virtual UIBlock* hitTestTopmost(double mx, double my, const FontAtlas& atlas) {
        if (!visible_) return nullptr;

        // First check overlays owned by children or self
        std::vector<UIBlock*> ordered = sortedChildren();
        for (auto it = ordered.rbegin(); it != ordered.rend(); ++it) {
            UIBlock* hit = (*it)->hitTestTopmost(mx, my, atlas);
            if (hit) return hit;
            if ((*it)->visible_ && (*it)->blocksInputBelow_) {
                return (*it)->hitTestSelfOrBlock(mx, my, atlas);
            }
        }

        if (hitTestOverlay(mx, my, atlas)) return this;
        if (blocksInputBelow_) return this;
        if (!hitTestVisible_) return nullptr;
        if (clipChildren_ && parent_) {
            // Note: bounds containment already includes parent clipping via arrange/clip check below
        }
        return globalBounds().contains(mx, my) ? this : nullptr;
    }

    // Event hooks
    virtual void onArrange(const FontAtlas&) {}
    virtual void onRender(UIRenderer&, double) {}
    virtual void onRenderOverlay(UIRenderer&, const FontAtlas&) {}
    virtual bool hitTestOverlay(double, double, const FontAtlas&) const { return false; }

    virtual void onMouseMove(double, double, const FontAtlas&, double) {}
    virtual bool onMouseButton(GLFWwindow*, int, int, double, double, const FontAtlas&, double) { return false; }
    virtual bool onScroll(double, double, const FontAtlas&) { return false; }
    virtual void onMouseEnter() {}
    virtual void onMouseLeave() {}

    void setHoveredInternal(bool h) {
        if (hovered_ == h) return;
        hovered_ = h;
        if (h) onMouseEnter();
        else onMouseLeave();
    }

protected:
    UIBlock* hitTestSelfOrBlock(double mx, double my, const FontAtlas& atlas) {
        if (hitTestOverlay(mx, my, atlas)) return this;
        return globalBounds().contains(mx, my) ? this : this;
    }

    std::vector<UIBlock*> sortedChildren() const {
        std::vector<UIBlock*> ordered;
        ordered.reserve(children_.size());
        for (const auto& c : children_) {
            if (c && c->isVisible()) ordered.push_back(c.get());
        }
        std::stable_sort(ordered.begin(), ordered.end(),
                         [](const UIBlock* a, const UIBlock* b) { return a->zIndex_ < b->zIndex_; });
        return ordered;
    }

    virtual void arrangeChildren(const FontAtlas& atlas) {
        const UIRect cb = contentBounds();
        if (layoutMode_ == UILayoutMode::None) {
            for (const auto& c : children_) {
                if (c) c->arrange(cb.x, cb.y, cb.w, cb.h, atlas);
            }
        } else if (layoutMode_ == UILayoutMode::VStack) {
            float cursorY = cb.y;
            for (const auto& c : children_) {
                if (!c || !c->isVisible()) continue;
                const float availH = std::max(0.0f, cb.y + cb.h - cursorY);
                c->arrange(cb.x, cursorY, cb.w, availH, atlas);
                cursorY = c->globalBounds().y + c->globalBounds().h + gap_;
            }
        } else if (layoutMode_ == UILayoutMode::HStack) {
            float cursorX = cb.x;
            for (const auto& c : children_) {
                if (!c || !c->isVisible()) continue;
                const float availW = std::max(0.0f, cb.x + cb.w - cursorX);
                c->arrange(cursorX, cb.y, availW, cb.h, atlas);
                cursorX = c->globalBounds().x + c->globalBounds().w + gap_;
            }
        }
    }

    UIBlock* parent_ = nullptr;
    std::vector<Ptr> children_;

    float relX_ = 0.0f, relY_ = 0.0f;
    float prefW_ = 100.0f, prefH_ = 30.0f;
    float pctW_ = 0.0f, pctH_ = 0.0f;
    bool fillW_ = false, fillH_ = false;
    UIAnchor anchor_ = UIAnchor::TopLeft;
    UIEdges padding_{};
    UILayoutMode layoutMode_ = UILayoutMode::None;
    float gap_ = 4.0f;

    int zIndex_ = 0;
    bool visible_ = true;
    bool enabled_ = true;
    bool clipChildren_ = true;
    bool hitTestVisible_ = true;
    bool blocksInputBelow_ = false;
    bool hovered_ = false;

    float gx_ = 0.0f, gy_ = 0.0f, gw_ = 0.0f, gh_ = 0.0f;
};

// ============================================================================
// Standard Reusable Controls
// ============================================================================
class UIPanel : public UIBlock {
public:
    glm::vec4 bgColor = defaultTheme().panelBg;
    glm::vec4 borderColor = defaultTheme().border;
    float borderThickness = 1.0f;
    bool drawBackground = true;

    void onRender(UIRenderer& renderer, double) override {
        const UIRect b = globalBounds();
        if (drawBackground && bgColor.a > 0.0f) {
            renderer.drawRect(b.x, b.y, b.w, b.h, bgColor);
        }
        if (borderThickness > 0.0f && borderColor.a > 0.0f) {
            renderer.drawRectOutline(b.x, b.y, b.w, b.h, borderThickness, borderColor);
        }
    }
};

class UILabel : public UIBlock {
public:
    std::string text;
    glm::vec4 color = defaultTheme().textPrimary;

    UILabel() { hitTestVisible_ = false; }
    explicit UILabel(std::string t, glm::vec4 col = defaultTheme().textPrimary)
        : text(std::move(t)), color(col) { hitTestVisible_ = false; }

    void onRender(UIRenderer& renderer, double) override {
        const UIRect b = globalBounds();
        const FontAtlas& atlas = renderer.atlas();
        const float ty = std::round(b.y + (b.h - atlas.lineHeight()) * 0.5f + atlas.ascent());
        renderer.pushScissor(static_cast<int32_t>(b.x), static_cast<int32_t>(b.y),
                             static_cast<uint32_t>(std::max(0.0f, b.w)),
                             static_cast<uint32_t>(std::max(0.0f, b.h)));
        renderer.drawText(TextEncoding::utf8ToUtf32(text), b.x, ty, color);
        renderer.popScissor();
    }
};

class UIButton : public UIBlock {
public:
    std::string text;
    glm::vec4 bgColor = defaultTheme().controlBg;
    glm::vec4 hoverColor = defaultTheme().controlHover;
    glm::vec4 activeColor = defaultTheme().controlActive;
    glm::vec4 textColor = defaultTheme().textPrimary;
    glm::vec4 borderColor = defaultTheme().border;
    bool drawBorder = false;
    bool borderOnlyOnHover = false;
    bool active = false;
    bool centerText = true;
    std::function<void()> onClick;

    void onRender(UIRenderer& renderer, double) override {
        const UIRect b = globalBounds();
        const FontAtlas& atlas = renderer.atlas();
        const glm::vec4 bg = !enabled_ ? bgColor
            : (active ? activeColor : (hovered_ ? hoverColor : bgColor));
        if (bg.a > 0.0f) renderer.drawRect(b.x, b.y, b.w, b.h, bg);
        if (drawBorder || (borderOnlyOnHover && hovered_ && enabled_)) {
            renderer.drawRectOutline(b.x, b.y, b.w, b.h, 1.0f,
                                     (active || hovered_) ? defaultTheme().borderAccent : borderColor);
        }
        const std::u32string u32 = TextEncoding::utf8ToUtf32(text);
        const float tw = static_cast<float>(u32.size()) * atlas.charAdvance();
        const float tx = centerText ? std::round(b.x + (b.w - tw) * 0.5f) : (b.x + 8.0f);
        const float ty = std::round(b.y + (b.h - atlas.lineHeight()) * 0.5f + atlas.ascent());
        renderer.drawText(u32, tx, ty, enabled_ ? textColor : defaultTheme().textMuted);
    }

    bool onMouseButton(GLFWwindow*, int button, int action, double, double, const FontAtlas&, double) override {
        if (!enabled_) return true;
        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
            if (onClick) onClick();
            return true;
        }
        return false;
    }
};

class UIDropdown : public UIBlock {
public:
    std::vector<DropdownEntry> items;
    int selectedIndex = -1;
    std::string placeholder;
    bool open = false;
    float maxBottomBound = 10000.0f;
    float maxRightBound = 10000.0f;
    std::function<void(int, const std::string&)> onSelect;

    bool hitTestOverlay(double mx, double my, const FontAtlas& atlas) const override {
        if (!open) return false;
        const UIRect b = globalBounds();
        const auto layout = computeDropdownLayout(b.x, b.y + b.h, b.w, items, atlas,
                                                  maxRightBound, maxBottomBound, b.y);
        return layout.bounds.contains(mx, my);
    }

    void onRender(UIRenderer& renderer, double) override {
        const UIRect b = globalBounds();
        const FontAtlas& atlas = renderer.atlas();
        const glm::vec4 bg = open ? defaultTheme().controlActive
            : (hovered_ ? defaultTheme().controlHover : defaultTheme().controlBg);
        renderer.drawRect(b.x, b.y, b.w, b.h, bg);
        renderer.drawRectOutline(b.x, b.y, b.w, b.h, 1.0f,
                                 open ? defaultTheme().borderAccent : defaultTheme().border);
        std::string label = (selectedIndex >= 0 && selectedIndex < static_cast<int>(items.size()))
            ? items[static_cast<size_t>(selectedIndex)].label
            : placeholder;
        const size_t maxChars = static_cast<size_t>(std::max(4.0f, (b.w - 28.0f) / atlas.charAdvance()));
        if (label.size() > maxChars) label = label.substr(0, maxChars - 3) + "...";
        renderer.drawText(TextEncoding::utf8ToUtf32(label),
                          b.x + 8.0f, std::round(b.y + (b.h - atlas.lineHeight()) * 0.5f + atlas.ascent()),
                          defaultTheme().textPrimary);
        renderer.drawText(U"v", b.x + b.w - 14.0f,
                          std::round(b.y + (b.h - atlas.lineHeight()) * 0.5f + atlas.ascent()),
                          defaultTheme().borderAccent);
    }

    void onRenderOverlay(UIRenderer& renderer, const FontAtlas& atlas) override {
        if (!open || items.empty()) return;
        const UIRect b = globalBounds();
        const auto layout = computeDropdownLayout(b.x, b.y + b.h, b.w, items, atlas,
                                                  maxRightBound, maxBottomBound, b.y);
        renderDropdownOverlay(renderer, layout, items, overlayMouseX_, overlayMouseY_, true);
    }

    void onMouseMove(double mx, double my, const FontAtlas&, double) override {
        overlayMouseX_ = mx;
        overlayMouseY_ = my;
    }

    bool onMouseButton(GLFWwindow*, int button, int action, double mx, double my, const FontAtlas& atlas, double) override {
        if (!enabled_ || button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return false;
        const UIRect b = globalBounds();
        if (open) {
            const auto layout = computeDropdownLayout(b.x, b.y + b.h, b.w, items, atlas,
                                                      maxRightBound, maxBottomBound, b.y);
            const int idx = hitTestDropdownItem(layout, static_cast<int>(items.size()), mx, my);
            open = false;
            if (idx >= 0 && items[static_cast<size_t>(idx)].enabled) {
                selectedIndex = idx;
                if (onSelect) onSelect(idx, items[static_cast<size_t>(idx)].id);
            }
            return true;
        }
        if (b.contains(mx, my)) {
            open = !open;
            overlayMouseX_ = mx;
            overlayMouseY_ = my;
            return true;
        }
        return false;
    }

private:
    double overlayMouseX_ = 0.0, overlayMouseY_ = 0.0;
};

// ============================================================================
// Root Dispatcher: Guarantees Topmost-Only Cursor Events & Exclusive Overlays
// ============================================================================
class UIRoot {
public:
    UIRoot() : root_(std::make_shared<UIBlock>()) {
        root_->setHitTestVisible(false);
    }

    const UIBlock::Ptr& root() const { return root_; }

    void setActiveOverlay(const UIBlock::Ptr& overlay) {
        if (activeOverlay_.get() != overlay.get()) {
            if (hoveredBlock_) {
                hoveredBlock_->setHoveredInternal(false);
                hoveredBlock_ = nullptr;
            }
            activeOverlay_ = overlay;
        }
    }

    const UIBlock::Ptr& activeOverlay() const { return activeOverlay_; }

    void layout(float winW, float winH, const FontAtlas& atlas) {
        root_->arrangeAsRoot(winW, winH, atlas);
    }

    void dispatchMouseMove(double mx, double my, const FontAtlas& atlas, double now) {
        UIBlock* top = nullptr;
        if (activeOverlay_ && activeOverlay_->isVisible()) {
            top = activeOverlay_->hitTestTopmost(mx, my, atlas);
        } else {
            top = root_->hitTestTopmost(mx, my, atlas);
        }

        if (top != hoveredBlock_) {
            if (hoveredBlock_) hoveredBlock_->setHoveredInternal(false);
            hoveredBlock_ = top;
            if (hoveredBlock_) hoveredBlock_->setHoveredInternal(true);
        }
        if (hoveredBlock_) {
            hoveredBlock_->onMouseMove(mx, my, atlas, now);
        }
    }

    bool dispatchMouseButton(GLFWwindow* win, int button, int action, double mx, double my,
                             const FontAtlas& atlas, double now) {
        if (activeOverlay_ && activeOverlay_->isVisible()) {
            UIBlock* hit = activeOverlay_->hitTestTopmost(mx, my, atlas);
            if (hit && hit->onMouseButton(win, button, action, mx, my, atlas, now)) {
                return true;
            }
            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
                // Dismiss non-modal overlay and consume click so nothing beneath fires
                activeOverlay_->setVisible(false);
                activeOverlay_.reset();
                return true;
            }
            return true;
        }

        if (UIBlock* hit = root_->hitTestTopmost(mx, my, atlas)) {
            return hit->onMouseButton(win, button, action, mx, my, atlas, now);
        }
        return false;
    }

    bool dispatchScroll(double xoffset, double yoffset, double mx, double my, const FontAtlas& atlas) {
        UIBlock* top = (activeOverlay_ && activeOverlay_->isVisible())
            ? activeOverlay_->hitTestTopmost(mx, my, atlas)
            : root_->hitTestTopmost(mx, my, atlas);
        for (UIBlock* cur = top; cur != nullptr; cur = cur->parent()) {
            if (cur->onScroll(xoffset, yoffset, atlas)) return true;
        }
        return false;
    }

    void render(UIRenderer& renderer, double now) {
        root_->renderTree(renderer, now);
        root_->renderOverlaysTree(renderer, renderer.atlas());
        if (activeOverlay_ && activeOverlay_->isVisible()) {
            activeOverlay_->renderTree(renderer, now);
            activeOverlay_->renderOverlaysTree(renderer, renderer.atlas());
        }
    }

private:
    UIBlock::Ptr root_;
    UIBlock::Ptr activeOverlay_;
    UIBlock* hoveredBlock_ = nullptr;
};

} // namespace uikit
