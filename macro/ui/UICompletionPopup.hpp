#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/FontAtlas.hpp"
#include "core/VulkanUIEngine.hpp"
#include "languages/ICompletionProvider.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

class UICompletionPopup {
public:
    static constexpr int kMaxVisibleRows = 8;

    void show(std::vector<CompletionItem> items, float anchorX, float anchorY,
              float editorTopY, float editorBottomY, float editorRightX, const FontAtlas& atlas) {
        items_ = std::move(items);
        if (items_.empty()) {
            hide();
            return;
        }
        selectedIdx_ = 0;
        scrollOffset_ = 0;
        open_ = true;
        updateGeometry(anchorX, anchorY, editorTopY, editorBottomY, editorRightX, atlas);
    }

    void hide() {
        open_ = false;
        items_.clear();
        selectedIdx_ = 0;
        scrollOffset_ = 0;
    }

    bool isOpen() const { return open_; }

    void moveSelection(int delta) {
        if (!open_ || items_.empty()) return;
        const int n = static_cast<int>(items_.size());
        selectedIdx_ = (selectedIdx_ + delta + n) % n;
        if (selectedIdx_ < scrollOffset_) {
            scrollOffset_ = selectedIdx_;
        } else if (selectedIdx_ >= scrollOffset_ + kMaxVisibleRows) {
            scrollOffset_ = selectedIdx_ - kMaxVisibleRows + 1;
        }
    }

    const CompletionItem* selectedItem() const {
        if (!open_ || selectedIdx_ < 0 || selectedIdx_ >= static_cast<int>(items_.size())) return nullptr;
        return &items_[static_cast<size_t>(selectedIdx_)];
    }

    bool hitTest(double mx, double my) const {
        return open_ && mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h_;
    }

    int onMouseButton(int button, int action, double mx, double my, const FontAtlas& atlas) {
        if (!open_ || button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return -1;
        if (!hitTest(mx, my)) return -1;
        const float rh = rowHeight(atlas);
        const int visIdx = static_cast<int>(std::floor((static_cast<float>(my) - (y_ + 6.0f)) / rh));
        const int idx = scrollOffset_ + visIdx;
        if (idx >= 0 && idx < static_cast<int>(items_.size())) {
            selectedIdx_ = idx;
            return idx;
        }
        return -1;
    }

    void onMouseMove(double mx, double my, const FontAtlas& atlas) {
        if (!hitTest(mx, my)) {
            hoveredIdx_ = -1;
            return;
        }
        const float rh = rowHeight(atlas);
        const int visIdx = static_cast<int>(std::floor((static_cast<float>(my) - (y_ + 6.0f)) / rh));
        const int idx = scrollOffset_ + visIdx;
        hoveredIdx_ = (idx >= 0 && idx < static_cast<int>(items_.size())) ? idx : -1;
    }

    void onScroll(double yoffset) {
        if (!open_) return;
        const int maxOff = std::max(0, static_cast<int>(items_.size()) - kMaxVisibleRows);
        scrollOffset_ = std::clamp(scrollOffset_ - static_cast<int>(std::round(yoffset)), 0, maxOff);
    }

    void render(UIRenderer& renderer) const {
        if (!open_ || items_.empty()) return;
        const FontAtlas& atlas = renderer.atlas();
        const float charW = atlas.charAdvance();
        const float rh = rowHeight(atlas);

        renderer.drawRect(x_, y_, w_, h_, hexColor(0x3A0D2B));
        renderer.drawRectOutline(x_ + 4.0f, y_ + 4.0f, w_ - 8.0f, h_ - 8.0f, 1.0f, hexColor(0x8C3270));

        const int visCount = std::min(kMaxVisibleRows, static_cast<int>(items_.size()));
        const float hlX = x_ + 6.0f;
        const float hlW = std::max(0.0f, w_ - 12.0f);

        for (int vi = 0; vi < visCount; ++vi) {
            const int idx = scrollOffset_ + vi;
            if (idx < 0 || idx >= static_cast<int>(items_.size())) break;
            const auto& item = items_[static_cast<size_t>(idx)];
            const float iy = y_ + 6.0f + static_cast<float>(vi) * rh;

            if (idx == selectedIdx_) {
                renderer.drawRect(hlX, iy, hlW, rh, hexColor(0x5A1A48));
            } else if (idx == hoveredIdx_) {
                renderer.drawRect(hlX, iy, hlW, rh, hexColor(0x471338));
            }

            const char* tag = kindTag(item.kind);
            const glm::vec4 tagCol = kindColor(item.kind);
            const float baseY = iy + 2.0f + atlas.ascent();
            renderer.drawText(TextEncoding::utf8ToUtf32(tag), x_ + 10.0f, baseY, tagCol);

            const float labelX = x_ + 10.0f + charW * 4.0f;
            const float detailW = static_cast<float>(item.detail.size()) * charW;
            const float maxLabelW = std::max(charW * 4.0f, (x_ + w_ - 12.0f - detailW - 8.0f) - labelX);
            const size_t maxChars = static_cast<size_t>(std::floor(maxLabelW / charW));

            std::u32string lbl = TextEncoding::utf8ToUtf32(item.label);
            if (lbl.size() > maxChars && maxChars > 2) {
                lbl.resize(maxChars - 2);
                lbl += U"..";
            }
            renderer.drawText(lbl, labelX, baseY, hexColor(0xFFFFFF));

            if (!item.detail.empty()) {
                const float detX = std::round(x_ + w_ - 10.0f - detailW);
                renderer.drawText(TextEncoding::utf8ToUtf32(item.detail), detX, baseY, hexColor(0x8C587A));
            }
        }
    }

private:
    bool open_ = false;
    std::vector<CompletionItem> items_;
    int selectedIdx_ = 0;
    int hoveredIdx_ = -1;
    int scrollOffset_ = 0;
    float x_ = 0.0f, y_ = 0.0f, w_ = 280.0f, h_ = 180.0f;

    static float rowHeight(const FontAtlas& atlas) {
        return atlas.lineHeight() + 4.0f;
    }

    void updateGeometry(float anchorX, float anchorY, float editorTopY, float editorBottomY,
                        float editorRightX, const FontAtlas& atlas) {
        const float charW = atlas.charAdvance();
        const float rh = rowHeight(atlas);
        const int visCount = std::min(kMaxVisibleRows, static_cast<int>(items_.size()));

        size_t maxCols = 18;
        for (const auto& it : items_) {
            maxCols = std::max(maxCols, it.label.size() + it.detail.size() + 7);
        }
        w_ = std::round(std::clamp(static_cast<float>(maxCols) * charW + 24.0f, 220.0f, 440.0f));
        h_ = std::round(static_cast<float>(visCount) * rh + 12.0f);

        x_ = std::round(std::min(anchorX, std::max(0.0f, editorRightX - w_ - 6.0f)));
        if (anchorY + h_ <= editorBottomY) {
            y_ = std::round(anchorY);
        } else {
            y_ = std::round(std::max(editorTopY, anchorY - atlas.lineHeight() - h_ - 2.0f));
        }
    }

    static const char* kindTag(CompletionKind k) {
        switch (k) {
        case CompletionKind::Keyword: return "[K]";
        case CompletionKind::Type: return "[T]";
        case CompletionKind::Function: return "[F]";
        case CompletionKind::Method: return "[M]";
        case CompletionKind::Variable: return "[V]";
        case CompletionKind::Macro: return "[#]";
        case CompletionKind::Snippet: return "[S]";
        }
        return "[?]";
    }

    static glm::vec4 kindColor(CompletionKind k) {
        switch (k) {
        case CompletionKind::Keyword: return hexColor(0xFF79C6);
        case CompletionKind::Type: return hexColor(0x8BE9FD);
        case CompletionKind::Function: return hexColor(0x50FA7B);
        case CompletionKind::Method: return hexColor(0x50FA7B);
        case CompletionKind::Variable: return hexColor(0xF1FA8C);
        case CompletionKind::Macro: return hexColor(0xFFB86C);
        case CompletionKind::Snippet: return hexColor(0xBD93F9);
        }
        return hexColor(0xFFFFFF);
    }
};
