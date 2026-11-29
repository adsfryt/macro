#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/FontAtlas.hpp"
#include "core/ProjectConfig.hpp"
#include "core/VulkanUIEngine.hpp"
#include "ui/UIConsoleTextBox.hpp"
#include "ui/UIKit.hpp"
#include "ui/UIPathPickerModal.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class UISettingsModal {
public:
    using SaveCallback = std::function<void(const AppSettings& globalCfg, const AppSettings& localCfg)>;

    void open(const AppSettings& globalCfg, const AppSettings& localCfg,
              bool hasProject, SaveCallback onSave,
              const std::filesystem::path& projectRoot = {}) {
        globalCfg_ = globalCfg;
        localCfg_ = localCfg;
        hasProject_ = hasProject;
        projectRoot_ = projectRoot;
        editingLocal_ = hasProject;
        onSave_ = std::move(onSave);
        scrollY_ = 0.0f;
        openDropdownId_ = -1;
        pathPicker_.close();
        detectedCompilers_ = CompilerTools::detectCppCompilers();
        open_ = true;
        rebuildActivePanel();
    }

    void close() {
        open_ = false;
        openDropdownId_ = -1;
        pathPicker_.close();
        clearAllFocus();
    }

    bool isOpen() const { return open_; }

    void updateLayout(int winW, int winH) {
        winW_ = static_cast<float>(winW);
        winH_ = static_cast<float>(winH);
        w_ = std::round(std::max(680.0f, winW_ * 0.72f));
        h_ = std::round(std::max(440.0f, winH_ * 0.72f));
        x_ = std::round((winW_ - w_) * 0.5f);
        y_ = std::round((winH_ - h_) * 0.5f);
        pathPicker_.updateLayout(winW, winH);
    }

    void onMouseMove(double mx, double my, const FontAtlas& atlas, double now) {
        if (!open_) return;
        mouseX_ = mx;
        mouseY_ = my;
        if (pathPicker_.isOpen()) {
            pathPicker_.onMouseMove(mx, my, atlas);
            return;
        }
        if (openDropdownId_ != -1) {
            return;
        }
        if (selectedGroup_ == GroupId::Scripts) {
            if (focusedField_ >= 0) {
                const int rowIdx = focusedField_ / 3;
                const int colIdx = focusedField_ % 3;
                if (rowIdx >= 0 && rowIdx < static_cast<int>(rows_.size())) {
                    rows_[static_cast<size_t>(rowIdx)].fields[colIdx].onMouseMove(mx, my, atlas, now);
                }
            }
        } else {
            for (auto& p : props_) {
                if (p.focused) p.textBox.onMouseMove(mx, my, atlas, now);
                for (auto& li : p.listItems) {
                    if (li.focused) li.textBox.onMouseMove(mx, my, atlas, now);
                }
            }
        }
    }

    bool onMouseButton(GLFWwindow* win, int button, int action, double mx, double my,
                       const FontAtlas& atlas, double now) {
        if (!open_) return false;
        mouseX_ = mx;
        mouseY_ = my;

        if (pathPicker_.isOpen()) {
            return pathPicker_.onMouseButton(button, action, mx, my, atlas, now);
        }

        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
            if (selectedGroup_ == GroupId::Scripts) {
                if (focusedField_ >= 0) {
                    const int rowIdx = focusedField_ / 3;
                    const int colIdx = focusedField_ % 3;
                    if (rowIdx >= 0 && rowIdx < static_cast<int>(rows_.size())) {
                        rows_[static_cast<size_t>(rowIdx)].fields[colIdx].onMouseButton(win, button, action, mx, my, atlas, now);
                    }
                }
            } else {
                for (auto& p : props_) {
                    if (p.focused) p.textBox.onMouseButton(win, button, action, mx, my, atlas, now);
                    for (auto& li : p.listItems) {
                        if (li.focused) li.textBox.onMouseButton(win, button, action, mx, my, atlas, now);
                    }
                }
            }
            return true;
        }

        if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return true;

        // 1. Handle open dropdown first (both prop dropdowns >=0 and header config dropdown == -2)
        if (openDropdownId_ != -1) {
            const auto ddLayout = currentDropdownLayout(atlas);
            const int idx = uikit::hitTestDropdownItem(ddLayout, static_cast<int>(dropdownOptions_.size()), mx, my);
            if (idx >= 0) {
                const int ddId = openDropdownId_;
                const std::string chosenVal = dropdownOptions_[static_cast<size_t>(idx)].value;
                openDropdownId_ = -1;
                applyDropdownSelection(ddId, chosenVal);
                return true;
            }
            openDropdownId_ = -1;
            return true;
        }

        if (!pointInRect(mx, my, x_, y_, w_, h_)) {
            close();
            return true;
        }

        // 2. [global] / [local] buttons at top-left
        float gx, gy, gw, gh, lx, ly, lw, lh;
        scopeButtonBounds(atlas, gx, gy, gw, gh, lx, ly, lw, lh);
        if (pointInRect(mx, my, gx, gy, gw, gh)) {
            if (editingLocal_) {
                syncInputsToCfg();
                editingLocal_ = false;
                scrollY_ = 0.0f;
                rebuildActivePanel();
            }
            return true;
        }
        if (hasProject_ && pointInRect(mx, my, lx, ly, lw, lh)) {
            if (!editingLocal_) {
                syncInputsToCfg();
                editingLocal_ = true;
                scrollY_ = 0.0f;
                rebuildActivePanel();
            }
            return true;
        }

        // 3. [save] button at bottom-right
        float sx, sy, sw, sh;
        saveButtonBounds(atlas, sx, sy, sw, sh);
        if (pointInRect(mx, my, sx, sy, sw, sh)) {
            syncInputsToCfg();
            if (onSave_) onSave_(globalCfg_, localCfg_);
            close();
            return true;
        }

        // 4. Left group tree
        const auto treeItems = buildTreeItems();
        const float bodyTop = gy + gh + 10.0f;
        const float bodyBot = y_ + h_ - 48.0f;
        const float leftX = x_ + 16.0f;
        const float leftW = 250.0f;
        const float treeTop = bodyTop + atlas.lineHeight() + 14.0f;
        const float rowH = atlas.lineHeight() + 8.0f;

        if (mx >= leftX && mx <= leftX + leftW && my >= treeTop && my <= bodyBot) {
            const int idx = static_cast<int>(std::floor((static_cast<float>(my) - treeTop) / rowH));
            if (idx >= 0 && idx < static_cast<int>(treeItems.size())) {
                const auto& item = treeItems[static_cast<size_t>(idx)];
                syncInputsToCfg();
                if (item.id == GroupId::Compilers) {
                    compilersExpanded_ = !compilersExpanded_;
                } else if (item.id == GroupId::CppRoot) {
                    cppExpanded_ = !cppExpanded_;
                }
                selectedGroup_ = item.id;
                scrollY_ = 0.0f;
                rebuildActivePanel();
                return true;
            }
        }

        // 5. Right panel interactions
        if (selectedGroup_ == GroupId::Scripts) {
            float px, py, pw, ph;
            addButtonBounds(atlas, px, py, pw, ph);
            if (pointInRect(mx, my, px, py, pw, ph)) {
                syncInputsToCfg();
                activeCfg().scripts.push_back({ "New Script", "", "", false });
                rebuildActivePanel();
                return true;
            }

            const float rLeft = rightPanelX();
            const float rTop = rightListTopY(atlas);
            const float rBot = rightListBottomY(atlas);
            if (mx >= rLeft && mx <= x_ + w_ - 16.0f && my >= rTop && my <= rBot) {
                for (size_t i = 0; i < rows_.size(); ++i) {
                    auto& r = rows_[i];
                    if (pointInRect(mx, my, r.cbX, r.cbY, r.cbW, r.cbH)) {
                        syncInputsToCfg();
                        auto& scripts = activeCfg().scripts;
                        if (scripts[i].isGeneral()) {
                            const bool nextVal = !scripts[i].isPrimary;
                            for (auto& sc : scripts) sc.isPrimary = false;
                            scripts[i].isPrimary = nextVal;
                            rebuildActivePanel();
                        }
                        return true;
                    }
                    if (pointInRect(mx, my, r.delX, r.delY, r.delW, r.delH)) {
                        syncInputsToCfg();
                        activeCfg().scripts.erase(activeCfg().scripts.begin() + static_cast<ptrdiff_t>(i));
                        rebuildActivePanel();
                        return true;
                    }
                    for (int f = 0; f < 3; ++f) {
                        if (r.fields[f].hitTest(mx, my)) {
                            clearAllFocus();
                            focusedField_ = static_cast<int>(i) * 3 + f;
                            r.fields[f].setFocused(true);
                            r.fields[f].onMouseButton(win, button, action, mx, my, atlas, now);
                            return true;
                        }
                    }
                }
            }
        } else if (selectedGroup_ == GroupId::Compilers) {
            if (pointInRect(mx, my, compilersCardX_, compilersCardY_, compilersCardW_, compilersCardH_)) {
                cppExpanded_ = true;
                selectedGroup_ = GroupId::CppRoot;
                scrollY_ = 0.0f;
                rebuildActivePanel();
                return true;
            }
        } else {
            if (isLevel3Group(selectedGroup_) &&
                pointInRect(mx, my, headerScopeX_, headerScopeY_, headerScopeW_, headerScopeH_)) {
                openHeaderScopeDropdown();
                return true;
            }

            const float pTop = propListTopY(atlas);
            const float pBot = propListBottomY();
            if (my >= pTop && my <= pBot && mx >= rightPanelX() && mx <= x_ + w_ - 16.0f) {
                for (size_t i = 0; i < props_.size(); ++i) {
                    auto& p = props_[i];
                    if (p.kind == PropKind::Dropdown) {
                        if (pointInRect(mx, my, p.ctrlX, p.ctrlY, p.ctrlW, p.ctrlH)) {
                            clearAllFocus();
                            openPropDropdown(static_cast<int>(i));
                            return true;
                        }
                    } else if (p.kind == PropKind::Text) {
                        if (p.pathKind != PathBrowseKind::None &&
                            pointInRect(mx, my, p.browseX, p.browseY, p.browseW, p.browseH)) {
                            clearAllFocus();
                            openPathPickerForProp(i, -1);
                            return true;
                        }
                        if (p.textBox.hitTest(mx, my)) {
                            clearAllFocus();
                            p.focused = true;
                            p.textBox.setFocused(true);
                            p.textBox.onMouseButton(win, button, action, mx, my, atlas, now);
                            return true;
                        }
                    } else if (p.kind == PropKind::List) {
                        if (pointInRect(mx, my, p.addX, p.addY, p.addW, p.addH)) {
                            clearAllFocus();
                            p.edited = true;
                            p.isMixed = false;
                            ListEntry le;
                            le.textBox.setSingleLineMode(true);
                            le.textBox.setDrawBorder(true);
                            le.textBox.setBackgroundColor(hexColor(0x1E0516));
                            le.textBox.setFocused(true);
                            le.focused = true;
                            p.listItems.push_back(std::move(le));
                            syncInputsToCfg();
                            return true;
                        }
                        for (size_t j = 0; j < p.listItems.size(); ++j) {
                            auto& li = p.listItems[j];
                            if (p.pathKind != PathBrowseKind::None &&
                                pointInRect(mx, my, li.browseX, li.browseY, li.browseW, li.browseH)) {
                                clearAllFocus();
                                openPathPickerForProp(i, static_cast<int>(j));
                                return true;
                            }
                            if (pointInRect(mx, my, li.delX, li.delY, li.delW, li.delH)) {
                                clearAllFocus();
                                p.edited = true;
                                p.isMixed = false;
                                p.listItems.erase(p.listItems.begin() + static_cast<ptrdiff_t>(j));
                                syncInputsToCfg();
                                return true;
                            }
                            if (li.textBox.hitTest(mx, my)) {
                                clearAllFocus();
                                li.focused = true;
                                li.textBox.setFocused(true);
                                li.textBox.onMouseButton(win, button, action, mx, my, atlas, now);
                                return true;
                            }
                        }
                    }
                }
            }
        }

        clearAllFocus();
        return true;
    }

    bool onKey(GLFWwindow* win, int key, int action, int mods, const FontAtlas& atlas, double now) {
        if (!open_) return false;
        if (pathPicker_.isOpen()) {
            return pathPicker_.onKey(key, action);
        }
        if (action == GLFW_PRESS && key == GLFW_KEY_ESCAPE) {
            if (openDropdownId_ != -1) {
                openDropdownId_ = -1;
                return true;
            }
            close();
            return true;
        }
        if (selectedGroup_ == GroupId::Scripts) {
            if (focusedField_ >= 0) {
                const int rowIdx = focusedField_ / 3;
                const int colIdx = focusedField_ % 3;
                if (rowIdx >= 0 && rowIdx < static_cast<int>(rows_.size())) {
                    rows_[static_cast<size_t>(rowIdx)].fields[colIdx].onKey(win, key, action, mods, atlas, now);
                    syncInputsToCfg();
                }
            }
        } else {
            for (auto& p : props_) {
                if (p.focused) {
                    p.textBox.onKey(win, key, action, mods, atlas, now);
                    p.edited = true;
                    p.isMixed = false;
                    syncInputsToCfg();
                }
                for (auto& li : p.listItems) {
                    if (li.focused) {
                        li.textBox.onKey(win, key, action, mods, atlas, now);
                        p.edited = true;
                        p.isMixed = false;
                        syncInputsToCfg();
                    }
                }
            }
        }
        return true;
    }

    bool onChar(unsigned int codepoint, const FontAtlas& atlas, double now) {
        if (!open_) return false;
        if (pathPicker_.isOpen()) return true;
        if (selectedGroup_ == GroupId::Scripts) {
            if (focusedField_ >= 0) {
                const int rowIdx = focusedField_ / 3;
                const int colIdx = focusedField_ % 3;
                if (rowIdx >= 0 && rowIdx < static_cast<int>(rows_.size())) {
                    rows_[static_cast<size_t>(rowIdx)].fields[colIdx].onChar(codepoint, atlas, now);
                    syncInputsToCfg();
                }
            }
        } else {
            for (auto& p : props_) {
                if (p.focused) {
                    p.textBox.onChar(codepoint, atlas, now);
                    p.edited = true;
                    p.isMixed = false;
                    syncInputsToCfg();
                }
                for (auto& li : p.listItems) {
                    if (li.focused) {
                        li.textBox.onChar(codepoint, atlas, now);
                        p.edited = true;
                        p.isMixed = false;
                        syncInputsToCfg();
                    }
                }
            }
        }
        return true;
    }

    bool onScroll(double yoffset, const FontAtlas& atlas) {
        if (!open_) return false;
        if (pathPicker_.isOpen()) {
            return pathPicker_.onScroll(yoffset, atlas);
        }
        if (openDropdownId_ != -1) {
            return true;
        }
        if (selectedGroup_ == GroupId::Scripts) {
            const float viewH = std::max(0.0f, rightListBottomY(atlas) - rightListTopY(atlas));
            const float contentH = static_cast<float>(rows_.size()) * rowBlockHeight(atlas) + 40.0f;
            const float maxScroll = std::max(0.0f, contentH - viewH);
            scrollY_ = std::clamp(scrollY_ - static_cast<float>(yoffset) * 40.0f, 0.0f, maxScroll);
        } else if (selectedGroup_ != GroupId::Compilers) {
            const float viewH = std::max(0.0f, propListBottomY() - propListTopY(atlas));
            const float contentH = computePropsTotalHeight(atlas) + 24.0f;
            const float maxScroll = std::max(0.0f, contentH - viewH);
            scrollY_ = std::clamp(scrollY_ - static_cast<float>(yoffset) * 40.0f, 0.0f, maxScroll);
        }
        return true;
    }

    void render(UIRenderer& renderer, double now) {
        if (!open_) return;
        const FontAtlas& atlas = renderer.atlas();
        const float lineH = atlas.lineHeight();
        const float charW = atlas.charAdvance();

        // Dim background
        renderer.drawRect(0.0f, 0.0f, winW_, winH_, glm::vec4(0.0f, 0.0f, 0.0f, 0.60f));

        // Modal container with outer padding + 2px border
        renderer.drawRect(x_, y_, w_, h_, hexColor(0x2E0922));
        renderer.drawRectOutline(x_ + 6.0f, y_ + 6.0f, w_ - 12.0f, h_ - 12.0f, 2.0f, hexColor(0x8C3270));

        // Top-left [global] and [local] buttons
        float gx, gy, gw, gh, lx, ly, lw, lh;
        scopeButtonBounds(atlas, gx, gy, gw, gh, lx, ly, lw, lh);

        const bool bgHov = (!pathPicker_.isOpen() && openDropdownId_ == -1);
        const glm::vec4 gBg = !editingLocal_ ? hexColor(0x5A1A48)
            : ((bgHov && pointInRect(mouseX_, mouseY_, gx, gy, gw, gh)) ? hexColor(0x3D102E) : hexColor(0x23071A));
        renderer.drawRect(gx, gy, gw, gh, gBg);
        renderer.drawText(U"[global]", gx + 8.0f, gy + 4.0f + atlas.ascent(),
                          !editingLocal_ ? hexColor(0xFFFFFF) : hexColor(0xB898AD));

        const glm::vec4 lBg = !hasProject_ ? hexColor(0x200617)
            : (editingLocal_ ? hexColor(0x5A1A48)
               : ((bgHov && pointInRect(mouseX_, mouseY_, lx, ly, lw, lh)) ? hexColor(0x3D102E) : hexColor(0x23071A)));
        const glm::vec4 lFg = !hasProject_ ? hexColor(0x5A4252)
            : (editingLocal_ ? hexColor(0xFFFFFF) : hexColor(0xB898AD));
        renderer.drawRect(lx, ly, lw, lh, lBg);
        renderer.drawText(U"[local]", lx + 8.0f, ly + 4.0f + atlas.ascent(), lFg);

        // Left group list (250px)
        const float bodyTop = gy + gh + 10.0f;
        const float bodyBot = y_ + h_ - 48.0f;
        const float bodyH = std::max(60.0f, bodyBot - bodyTop);
        const float leftX = x_ + 16.0f;
        const float leftW = 250.0f;

        renderer.drawRect(leftX, bodyTop, leftW, bodyH, hexColor(0x23071A));
        renderer.drawRectOutline(leftX, bodyTop, leftW, bodyH, 1.0f, hexColor(0x52183F));
        renderer.drawRect(leftX + 1.0f, bodyTop + 1.0f, leftW - 2.0f, lineH + 10.0f, hexColor(0x4A1438));
        renderer.drawText(U"Categories", leftX + 12.0f, bodyTop + 6.0f + atlas.ascent(), hexColor(0xFFFFFF));

        // Render hierarchical group tree
        const auto treeItems = buildTreeItems();
        const float treeTop = bodyTop + lineH + 14.0f;
        const float rowH = lineH + 8.0f;
        renderer.setScissor(static_cast<int32_t>(leftX + 1.0f), static_cast<int32_t>(treeTop),
                            static_cast<uint32_t>(leftW - 2.0f), static_cast<uint32_t>(std::max(0.0f, bodyBot - treeTop - 1.0f)));
        for (size_t i = 0; i < treeItems.size(); ++i) {
            const auto& item = treeItems[i];
            const float iy = std::round(treeTop + static_cast<float>(i) * rowH);
            if (iy > bodyBot) break;
            const bool isSel = (item.id == selectedGroup_);
            const bool isHov = bgHov && pointInRect(mouseX_, mouseY_, leftX + 1.0f, iy, leftW - 2.0f, rowH);
            if (isSel) {
                renderer.drawRect(leftX + 1.0f, iy, leftW - 2.0f, rowH, hexColor(0x5A1A48));
                renderer.drawRect(leftX + 1.0f, iy, 3.0f, rowH, hexColor(0xFF79C6));
            } else if (isHov) {
                renderer.drawRect(leftX + 1.0f, iy, leftW - 2.0f, rowH, hexColor(0x3D102E));
            }
            const float indentPx = 10.0f + static_cast<float>(item.level) * 14.0f;
            std::string prefix;
            if (item.expandable) {
                prefix = item.expanded ? "v " : "> ";
            } else if (item.level > 0) {
                prefix = "  ";
            }
            const glm::vec4 col = isSel ? hexColor(0xFFFFFF)
                : (item.level == 0 ? hexColor(0xF8F8F2) : (item.level == 1 ? hexColor(0x8BE9FD) : hexColor(0xD8BFD0)));
            renderer.drawText(TextEncoding::utf8ToUtf32(prefix + item.label),
                              leftX + indentPx, iy + 4.0f + atlas.ascent(), col);
        }
        renderer.resetScissor();

        // Right settings panel
        const float rX = rightPanelX();
        const float rW = std::max(100.0f, x_ + w_ - 16.0f - rX);
        renderer.drawRect(rX, bodyTop, rW, bodyH, hexColor(0x23071A));
        renderer.drawRectOutline(rX, bodyTop, rW, bodyH, 1.0f, hexColor(0x52183F));

        if (selectedGroup_ == GroupId::Scripts) {
            renderScriptsPanel(renderer, atlas, now, rX, rW, bodyTop, lineH, charW);
        } else if (selectedGroup_ == GroupId::Compilers) {
            renderCompilersOverview(renderer, atlas, rX, rW, bodyTop, lineH);
        } else {
            renderCppPanel(renderer, atlas, now, rX, rW, bodyTop, lineH, charW);
        }

        // [save] button at bottom-right
        float sx, sy, sw, sh;
        saveButtonBounds(atlas, sx, sy, sw, sh);
        const bool saveHov = bgHov && pointInRect(mouseX_, mouseY_, sx, sy, sw, sh);
        renderer.drawRect(sx, sy, sw, sh, saveHov ? hexColor(0x5A1A48) : hexColor(0x3D102E));
        renderer.drawText(U"[save]", sx + 8.0f, sy + 4.0f + atlas.ascent(), hexColor(0x50FA7B));

        // Open dropdown overlay
        if (openDropdownId_ != -1 && !dropdownOptions_.empty()) {
            renderDropdownMenu(renderer, atlas);
        }

        // Path picker modal on top of settings
        pathPicker_.render(renderer);
    }

private:
    enum class GroupId {
        Scripts,
        Compilers,
        CppRoot,
        CppGeneral,
        CppOptimization,
        CppPreprocessor,
        CppIncludeDirs,
        CppCodeGen,
        CppLinker,
        CppLibrariesSdk,
        CppBuildEvents,
        CppCommandLine
    };

    enum class PathBrowseKind { None, Folder, File };

    struct TreeItem {
        GroupId id;
        int level = 0;
        bool expandable = false;
        bool expanded = false;
        std::string label;
    };

    struct ScriptRowUI {
        UIConsoleTextBox fields[3]; // 0: name, 1: extensions, 2: command
        float cbX = 0, cbY = 0, cbW = 0, cbH = 0;
        float delX = 0, delY = 0, delW = 0, delH = 0;
    };

    enum class PropKind { Dropdown, Text, List };

    struct DropdownOption {
        std::string value;
        std::string label;
    };

    struct ListEntry {
        UIConsoleTextBox textBox;
        bool focused = false;
        float browseX = 0, browseY = 0, browseW = 0, browseH = 0;
        float delX = 0, delY = 0, delW = 0, delH = 0;
    };

    struct PropItem {
        std::string key;
        std::string label;
        PropKind kind = PropKind::Text;
        PathBrowseKind pathKind = PathBrowseKind::None;
        std::string value;
        std::vector<DropdownOption> options;
        UIConsoleTextBox textBox;
        bool focused = false;
        std::vector<ListEntry> listItems;
        bool isMixed = false;
        bool edited = false;

        float ctrlX = 0, ctrlY = 0, ctrlW = 0, ctrlH = 0;
        float browseX = 0, browseY = 0, browseW = 0, browseH = 0;
        float addX = 0, addY = 0, addW = 0, addH = 0;
    };

    bool open_ = false;
    bool hasProject_ = false;
    bool editingLocal_ = false;
    std::filesystem::path projectRoot_;
    AppSettings globalCfg_;
    AppSettings localCfg_;
    SaveCallback onSave_;

    GroupId selectedGroup_ = GroupId::Scripts;
    bool compilersExpanded_ = true;
    bool cppExpanded_ = true;
    EditConfigScope editScope_ = EditConfigScope::Debug;
    std::vector<DetectedCompiler> detectedCompilers_;

    UIPathPickerModal pathPicker_;

    float winW_ = 1280.0f, winH_ = 800.0f;
    float x_ = 0.0f, y_ = 0.0f, w_ = 900.0f, h_ = 560.0f;
    double mouseX_ = 0.0, mouseY_ = 0.0;
    float scrollY_ = 0.0f;
    int focusedField_ = -1;
    std::vector<ScriptRowUI> rows_;
    std::vector<PropItem> props_;

    float compilersCardX_ = 0, compilersCardY_ = 0, compilersCardW_ = 0, compilersCardH_ = 0;
    float headerScopeX_ = 0, headerScopeY_ = 0, headerScopeW_ = 0, headerScopeH_ = 0;

    int openDropdownId_ = -1;
    float ddAnchorX_ = 0, ddAnchorY_ = 0, ddAnchorW_ = 0;
    std::vector<DropdownOption> dropdownOptions_;

    static bool pointInRect(double px, double py, float x, float y, float w, float h) {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }

    static bool isLevel3Group(GroupId g) {
        return g == GroupId::CppGeneral || g == GroupId::CppOptimization ||
               g == GroupId::CppPreprocessor || g == GroupId::CppIncludeDirs ||
               g == GroupId::CppCodeGen || g == GroupId::CppLinker ||
               g == GroupId::CppLibrariesSdk || g == GroupId::CppBuildEvents ||
               g == GroupId::CppCommandLine;
    }

    AppSettings& activeCfg() { return editingLocal_ ? localCfg_ : globalCfg_; }
    const AppSettings& activeCfg() const { return editingLocal_ ? localCfg_ : globalCfg_; }

    float rightPanelX() const { return x_ + 16.0f + 250.0f + 10.0f; }
    float rightListTopY(const FontAtlas& atlas) const { return y_ + 18.0f + atlas.lineHeight() + 18.0f + atlas.lineHeight() * 2.0f + 16.0f; }
    float rightListBottomY(const FontAtlas& atlas) const { return y_ + h_ - 48.0f - atlas.lineHeight() - 18.0f; }
    float propListTopY(const FontAtlas& atlas) const { return y_ + 18.0f + atlas.lineHeight() + 18.0f + atlas.lineHeight() + 18.0f; }
    float propListBottomY() const { return y_ + h_ - 52.0f; }
    static float rowBlockHeight(const FontAtlas& atlas) { return atlas.lineHeight() + 20.0f; }

    std::vector<TreeItem> buildTreeItems() const {
        std::vector<TreeItem> out;
        out.push_back({ GroupId::Scripts, 0, false, false, "Scripts" });
        out.push_back({ GroupId::Compilers, 0, true, compilersExpanded_, "Compilers" });
        if (compilersExpanded_) {
            out.push_back({ GroupId::CppRoot, 1, true, cppExpanded_, "C++" });
            if (cppExpanded_) {
                out.push_back({ GroupId::CppGeneral, 2, false, false, "General" });
                out.push_back({ GroupId::CppOptimization, 2, false, false, "Optimization" });
                out.push_back({ GroupId::CppPreprocessor, 2, false, false, "Preprocessor" });
                out.push_back({ GroupId::CppIncludeDirs, 2, false, false, "Include Dirs" });
                out.push_back({ GroupId::CppCodeGen, 2, false, false, "Code Generation" });
                out.push_back({ GroupId::CppLinker, 2, false, false, "Linker" });
                out.push_back({ GroupId::CppLibrariesSdk, 2, false, false, "Libraries & SDKs" });
                out.push_back({ GroupId::CppBuildEvents, 2, false, false, "Build Events" });
                out.push_back({ GroupId::CppCommandLine, 2, false, false, "Command Line" });
            }
        }
        return out;
    }

    void scopeButtonBounds(const FontAtlas& atlas,
                           float& gx, float& gy, float& gw, float& gh,
                           float& lx, float& ly, float& lw, float& lh) const {
        const float charW = atlas.charAdvance();
        gh = std::round(atlas.lineHeight() + 8.0f);
        gy = y_ + 16.0f;
        gx = x_ + 16.0f;
        gw = std::round(8.0f * charW + 16.0f);

        lh = gh;
        ly = gy;
        lx = gx + gw + 8.0f;
        lw = std::round(7.0f * charW + 16.0f);
    }

    void addButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        bw = std::round(3.0f * atlas.charAdvance() + 12.0f);
        bh = std::round(atlas.lineHeight() + 8.0f);
        bx = rightPanelX() + 10.0f;
        by = rightListBottomY(atlas) + 6.0f;
    }

    void saveButtonBounds(const FontAtlas& atlas, float& bx, float& by, float& bw, float& bh) const {
        bw = std::round(6.0f * atlas.charAdvance() + 16.0f);
        bh = std::round(atlas.lineHeight() + 8.0f);
        bx = x_ + w_ - bw - 16.0f;
        by = y_ + h_ - bh - 14.0f;
    }

    void clearAllFocus() {
        for (auto& r : rows_) {
            for (int f = 0; f < 3; ++f) r.fields[f].setFocused(false);
        }
        focusedField_ = -1;
        for (auto& p : props_) {
            p.focused = false;
            p.textBox.setFocused(false);
            for (auto& li : p.listItems) {
                li.focused = false;
                li.textBox.setFocused(false);
            }
        }
    }

    static std::string scopeLabel(EditConfigScope sc) {
        if (sc == EditConfigScope::Debug) return "Debug";
        if (sc == EditConfigScope::Release) return "Release";
        return "All Configurations";
    }

    static std::string scopeToKey(EditConfigScope sc) {
        if (sc == EditConfigScope::Debug) return "debug";
        if (sc == EditConfigScope::Release) return "release";
        return "all";
    }

    CppCompilerType currentCompilerType() const {
        return CompilerTools::resolveCompiler(activeCfg().cppCompiler, detectedCompilers_).type;
    }

    std::string readScopedString(std::string CppConfigSettings::* member, bool& outMixed) const {
        const auto& cc = activeCfg().cppCompiler;
        if (editScope_ == EditConfigScope::Debug) {
            outMixed = false;
            return cc.debug.*member;
        }
        if (editScope_ == EditConfigScope::Release) {
            outMixed = false;
            return cc.release.*member;
        }
        if (cc.debug.*member == cc.release.*member) {
            outMixed = false;
            return cc.debug.*member;
        }
        outMixed = true;
        return "";
    }

    std::vector<std::string> readScopedList(std::vector<std::string> CppConfigSettings::* member, bool& outMixed) const {
        const auto& cc = activeCfg().cppCompiler;
        if (editScope_ == EditConfigScope::Debug) {
            outMixed = false;
            return cc.debug.*member;
        }
        if (editScope_ == EditConfigScope::Release) {
            outMixed = false;
            return cc.release.*member;
        }
        if (cc.debug.*member == cc.release.*member) {
            outMixed = false;
            return cc.debug.*member;
        }
        outMixed = true;
        return {};
    }

    void writeScopedString(std::string CppConfigSettings::* member, const std::string& val) {
        auto& cc = activeCfg().cppCompiler;
        if (editScope_ == EditConfigScope::Debug || editScope_ == EditConfigScope::All) {
            cc.debug.*member = val;
        }
        if (editScope_ == EditConfigScope::Release || editScope_ == EditConfigScope::All) {
            cc.release.*member = val;
        }
    }

    void writeScopedList(std::vector<std::string> CppConfigSettings::* member, const std::vector<std::string>& val) {
        auto& cc = activeCfg().cppCompiler;
        if (editScope_ == EditConfigScope::Debug || editScope_ == EditConfigScope::All) {
            cc.debug.*member = val;
        }
        if (editScope_ == EditConfigScope::Release || editScope_ == EditConfigScope::All) {
            cc.release.*member = val;
        }
    }

    void openPathPickerForProp(size_t propIdx, int listIdx) {
        if (propIdx >= props_.size()) return;
        const auto& p = props_[propIdx];
        const UIPathPickerModal::Mode mode = (p.pathKind == PathBrowseKind::Folder)
            ? UIPathPickerModal::Mode::PickFolder
            : UIPathPickerModal::Mode::PickFile;

        std::string curText = (listIdx >= 0 && listIdx < static_cast<int>(p.listItems.size()))
            ? p.listItems[static_cast<size_t>(listIdx)].textBox.getText()
            : p.textBox.getText();

        std::filesystem::path start = projectRoot_;
        if (!curText.empty() && curText.find('*') == std::string::npos) {
            std::filesystem::path cand = TextEncoding::utf8ToPath(curText);
            if (cand.is_relative() && !projectRoot_.empty()) cand = projectRoot_ / cand;
            std::error_code ec;
            if (std::filesystem::exists(cand, ec)) start = cand;
        }

        pathPicker_.open(mode, start, [this, propIdx, listIdx](const std::filesystem::path& chosen) {
            if (propIdx >= props_.size()) return;
            std::string formatted = TextEncoding::pathToUtf8(chosen);
            if (!projectRoot_.empty()) {
                std::error_code ec;
                auto rel = std::filesystem::relative(chosen, projectRoot_, ec);
                if (!ec) {
                    std::string relStr = TextEncoding::pathToUtf8(rel);
                    if (!relStr.empty() && relStr.rfind("..", 0) != 0) {
                        std::replace(relStr.begin(), relStr.end(), '\\', '/');
                        formatted = relStr;
                    }
                }
            }
            auto& prop = props_[propIdx];
            prop.edited = true;
            prop.isMixed = false;
            if (listIdx >= 0 && listIdx < static_cast<int>(prop.listItems.size())) {
                prop.listItems[static_cast<size_t>(listIdx)].textBox.setText(formatted);
            } else {
                prop.textBox.setText(formatted);
            }
            syncInputsToCfg();
        });
    }

    PropItem makeDropdownProp(const std::string& key, const std::string& label,
                              const std::string& val, bool mixed,
                              std::vector<DropdownOption> opts) {
        PropItem p;
        p.key = key;
        p.label = label;
        p.kind = PropKind::Dropdown;
        p.value = val;
        p.isMixed = mixed;
        p.options = std::move(opts);
        return p;
    }

    PropItem makeTextProp(const std::string& key, const std::string& label,
                          const std::string& val, bool mixed,
                          PathBrowseKind pathKind = PathBrowseKind::None) {
        PropItem p;
        p.key = key;
        p.label = label;
        p.kind = PropKind::Text;
        p.pathKind = pathKind;
        p.value = val;
        p.isMixed = mixed;
        p.textBox.setSingleLineMode(true);
        p.textBox.setDrawBorder(true);
        p.textBox.setBackgroundColor(hexColor(0x1E0516));
        p.textBox.setText(val);
        return p;
    }

    PropItem makeListProp(const std::string& key, const std::string& label,
                          const std::vector<std::string>& vals, bool mixed,
                          PathBrowseKind pathKind = PathBrowseKind::None) {
        PropItem p;
        p.key = key;
        p.label = label;
        p.kind = PropKind::List;
        p.pathKind = pathKind;
        p.isMixed = mixed;
        for (const auto& v : vals) {
            ListEntry le;
            le.textBox.setSingleLineMode(true);
            le.textBox.setDrawBorder(true);
            le.textBox.setBackgroundColor(hexColor(0x1E0516));
            le.textBox.setText(v);
            p.listItems.push_back(std::move(le));
        }
        return p;
    }

    void rebuildActivePanel() {
        clearAllFocus();
        openDropdownId_ = -1;
        rows_.clear();
        props_.clear();

        if (selectedGroup_ == GroupId::Scripts) {
            const auto& scripts = activeCfg().scripts;
            rows_.resize(scripts.size());
            for (size_t i = 0; i < scripts.size(); ++i) {
                for (int f = 0; f < 3; ++f) {
                    rows_[i].fields[f].setSingleLineMode(true);
                    rows_[i].fields[f].setDrawBorder(true);
                    rows_[i].fields[f].setBackgroundColor(hexColor(0x1E0516));
                    rows_[i].fields[f].setFocused(false);
                }
                rows_[i].fields[0].setText(scripts[i].name);
                rows_[i].fields[1].setText(scripts[i].extensions);
                rows_[i].fields[2].setText(scripts[i].command);
            }
            return;
        }

        if (selectedGroup_ == GroupId::Compilers) return;

        const auto& cc = activeCfg().cppCompiler;
        const CppCompilerType ctype = currentCompilerType();

        if (selectedGroup_ == GroupId::CppRoot) {
            std::vector<DropdownOption> compOpts;
            for (const auto& dc : detectedCompilers_) {
                compOpts.push_back({ dc.id, dc.displayName });
            }
            compOpts.push_back({ "custom", "Custom..." });
            std::string curId = cc.selectedCompilerId;
            if (curId.empty() && !detectedCompilers_.empty()) curId = detectedCompilers_.front().id;
            props_.push_back(makeDropdownProp("compilerId", "Compiler", curId, false, std::move(compOpts)));

            if (cc.selectedCompilerId == "custom") {
                props_.push_back(makeDropdownProp("customType", "Compiler Type",
                    cc.customCompilerType == CppCompilerType::Msvc ? "msvc" : "g++", false,
                    { { "g++", "g++" }, { "msvc", "MSVC (cl.exe)" } }));
                props_.push_back(makeTextProp("customPath", "Compiler Path", cc.customCompilerPath, false, PathBrowseKind::File));
            }

            props_.push_back(makeDropdownProp("editScope", "Configuration", scopeToKey(editScope_), false,
                { { "debug", "Debug" }, { "release", "Release" }, { "all", "All Configurations" } }));
            return;
        }

        bool mx = false;
        if (selectedGroup_ == GroupId::CppGeneral) {
            std::string v = readScopedString(&CppConfigSettings::outputDir, mx);
            props_.push_back(makeTextProp("outputDir", "Output Directory", v, mx, PathBrowseKind::Folder));
            v = readScopedString(&CppConfigSettings::outputName, mx);
            props_.push_back(makeTextProp("outputName", "Output Name", v, mx));
            v = readScopedString(&CppConfigSettings::targetType, mx);
            props_.push_back(makeDropdownProp("targetType", "Target Type", v, mx, {
                { "Executable", "Executable" },
                { "Static Library", "Static Library" },
                { "Shared Library", "Shared Library (DLL/SO)" }
            }));
            v = readScopedString(&CppConfigSettings::workingDir, mx);
            props_.push_back(makeTextProp("workingDir", "Working Directory", v, mx, PathBrowseKind::Folder));
            v = readScopedString(&CppConfigSettings::warningLevel, mx);
            if (ctype == CppCompilerType::Gpp) {
                props_.push_back(makeDropdownProp("warningLevel", "Warning Level", v, mx, {
                    { "Default", "Default" },
                    { "All", "All (-Wall)" },
                    { "Extra", "Extra (-Wall -Wextra)" },
                    { "Pedantic", "Pedantic (-Wpedantic)" },
                    { "None", "None (-w)" }
                }));
            } else {
                props_.push_back(makeDropdownProp("warningLevel", "Warning Level", v, mx, {
                    { "Default", "Default" },
                    { "All", "Level 3 (/W3)" },
                    { "Extra", "Level 4 (/W4)" },
                    { "Pedantic", "All (/Wall)" },
                    { "None", "None (/W0)" }
                }));
            }
            v = readScopedString(&CppConfigSettings::warningsAsErrors, mx);
            props_.push_back(makeDropdownProp("warningsAsErrors", "Warnings as Errors", v, mx, {
                { "No", "No" }, { "Yes", "Yes" }
            }));
            auto srcList = readScopedList(&CppConfigSettings::sourceFiles, mx);
            props_.push_back(makeListProp("sourceFiles", "Source Files", srcList, mx, PathBrowseKind::File));
        } else if (selectedGroup_ == GroupId::CppOptimization) {
            std::string v = readScopedString(&CppConfigSettings::optimizationLevel, mx);
            if (ctype == CppCompilerType::Gpp) {
                props_.push_back(makeDropdownProp("optimizationLevel", "Optimization", v, mx, {
                    { "Disabled", "Disabled (-O0)" },
                    { "Size", "Minimize Size (-Os)" },
                    { "Speed", "Maximize Speed (-O2)" },
                    { "Max", "Full Optimization (-O3)" }
                }));
            } else {
                props_.push_back(makeDropdownProp("optimizationLevel", "Optimization", v, mx, {
                    { "Disabled", "Disabled (/Od)" },
                    { "Size", "Minimize Size (/O1)" },
                    { "Speed", "Maximize Speed (/O2)" },
                    { "Max", "Full Optimization (/Ox)" }
                }));
            }
            v = readScopedString(&CppConfigSettings::inlineExpansion, mx);
            props_.push_back(makeDropdownProp("inlineExpansion", "Inline Expansion", v, mx, {
                { "Default", "Default" },
                { "Disabled", "Disabled" },
                { "Any Suitable", "Any Suitable" }
            }));
            v = readScopedString(&CppConfigSettings::wholeProgramOpt, mx);
            props_.push_back(makeDropdownProp("wholeProgramOpt", "Whole Program Opt", v, mx, {
                { "No", "No" },
                { "Yes", ctype == CppCompilerType::Gpp ? "Yes (-flto)" : "Yes (/GL)" }
            }));
            v = readScopedString(&CppConfigSettings::fastMath, mx);
            props_.push_back(makeDropdownProp("fastMath", "Floating Point Model", v, mx, {
                { "No", "Precise (Default)" },
                { "Yes", ctype == CppCompilerType::Gpp ? "Fast (-ffast-math)" : "Fast (/fp:fast)" }
            }));
            v = readScopedString(&CppConfigSettings::archSimd, mx);
            props_.push_back(makeDropdownProp("archSimd", "SIMD / Architecture", v, mx, {
                { "Default", "Default" },
                { "Native", ctype == CppCompilerType::Gpp ? "Native (-march=native)" : "AVX2 (/arch:AVX2)" },
                { "AVX2", "AVX2" },
                { "AVX512", "AVX-512" }
            }));
        } else if (selectedGroup_ == GroupId::CppPreprocessor) {
            auto defs = readScopedList(&CppConfigSettings::definitions, mx);
            props_.push_back(makeListProp("definitions", "Preprocessor Definitions", defs, mx));
            auto undefs = readScopedList(&CppConfigSettings::undefines, mx);
            props_.push_back(makeListProp("undefines", "Undefine Macros", undefs, mx));
        } else if (selectedGroup_ == GroupId::CppIncludeDirs) {
            auto incs = readScopedList(&CppConfigSettings::includeDirs, mx);
            props_.push_back(makeListProp("includeDirs", "Additional Include Directories", incs, mx, PathBrowseKind::Folder));
            auto forceIncs = readScopedList(&CppConfigSettings::forceIncludes, mx);
            props_.push_back(makeListProp("forceIncludes", "Force Include Files", forceIncs, mx, PathBrowseKind::File));
        } else if (selectedGroup_ == GroupId::CppCodeGen) {
            std::string v = readScopedString(&CppConfigSettings::cppStandard, mx);
            props_.push_back(makeDropdownProp("cppStandard", "C++ Language Standard", v, mx, {
                { "Default", "Default" },
                { "C++14", "ISO C++14" },
                { "C++17", "ISO C++17" },
                { "C++20", "ISO C++20" },
                { "C++23", "ISO C++23" }
            }));
            v = readScopedString(&CppConfigSettings::debugInfo, mx);
            props_.push_back(makeDropdownProp("debugInfo", "Debug Information", v, mx, {
                { "None", "None" },
                { "Full", ctype == CppCompilerType::Gpp ? "Full (-g)" : "Full (/Zi)" }
            }));
            v = readScopedString(&CppConfigSettings::runtimeLibrary, mx);
            if (ctype == CppCompilerType::Msvc) {
                props_.push_back(makeDropdownProp("runtimeLibrary", "Runtime Library", v, mx, {
                    { "Default", "Default" },
                    { "MT", "Multi-threaded (/MT)" },
                    { "MTd", "Multi-threaded Debug (/MTd)" },
                    { "MD", "Multi-threaded DLL (/MD)" },
                    { "MDd", "Multi-threaded Debug DLL (/MDd)" }
                }));
            } else {
                props_.push_back(makeDropdownProp("runtimeLibrary", "Runtime Linking", v, mx, {
                    { "Default", "Default (Dynamic)" },
                    { "Static", "Static (-static)" }
                }));
            }
            v = readScopedString(&CppConfigSettings::enableExceptions, mx);
            props_.push_back(makeDropdownProp("enableExceptions", "Enable C++ Exceptions", v, mx, {
                { "Yes", "Yes" }, { "No", "No" }
            }));
            v = readScopedString(&CppConfigSettings::enableRtti, mx);
            props_.push_back(makeDropdownProp("enableRtti", "Enable RTTI", v, mx, {
                { "Yes", "Yes" }, { "No", "No" }
            }));
            v = readScopedString(&CppConfigSettings::charSignedness, mx);
            props_.push_back(makeDropdownProp("charSignedness", "Default char Sign", v, mx, {
                { "Default", "Signed (Default)" },
                { "Unsigned", ctype == CppCompilerType::Gpp ? "Unsigned (-funsigned-char)" : "Unsigned (/J)" }
            }));
            v = readScopedString(&CppConfigSettings::structAlignment, mx);
            props_.push_back(makeDropdownProp("structAlignment", "Struct Member Alignment", v, mx, {
                { "Default", "Default" },
                { "1", "1 Byte" },
                { "4", "4 Bytes" },
                { "8", "8 Bytes" },
                { "16", "16 Bytes" }
            }));
        } else if (selectedGroup_ == GroupId::CppLinker) {
            std::string v = readScopedString(&CppConfigSettings::subsystem, mx);
            props_.push_back(makeDropdownProp("subsystem", "SubSystem", v, mx, {
                { "Default", "Default" },
                { "Console", "Console" },
                { "Windows", "Windows" }
            }));
            v = readScopedString(&CppConfigSettings::generateImportLib, mx);
            props_.push_back(makeDropdownProp("generateImportLib", "Generate Import Library", v, mx, {
                { "Default", "Default" },
                { "Yes", "Yes (for Shared Library)" },
                { "No", "No" }
            }));
            if (ctype == CppCompilerType::Msvc) {
                v = readScopedString(&CppConfigSettings::incrementalLink, mx);
                props_.push_back(makeDropdownProp("incrementalLink", "Incremental Linking", v, mx, {
                    { "Default", "Default" },
                    { "Yes", "Yes (/INCREMENTAL)" },
                    { "No", "No (/INCREMENTAL:NO)" }
                }));
            }
            auto libDirs = readScopedList(&CppConfigSettings::libraryDirs, mx);
            props_.push_back(makeListProp("libraryDirs", "Library Directories", libDirs, mx, PathBrowseKind::Folder));
            auto libs = readScopedList(&CppConfigSettings::libraries, mx);
            props_.push_back(makeListProp("libraries", "Additional Dependencies", libs, mx));
            if (ctype == CppCompilerType::Msvc) {
                auto dls = readScopedList(&CppConfigSettings::delayLoadDlls, mx);
                props_.push_back(makeListProp("delayLoadDlls", "Delay-Loaded DLLs", dls, mx));
            }
        } else if (selectedGroup_ == GroupId::CppLibrariesSdk) {
            std::string v = readScopedString(&CppConfigSettings::autoLinkVulkan, mx);
            props_.push_back(makeDropdownProp("autoLinkVulkan", "Auto-Link Vulkan SDK", v, mx, {
                { "No", "No" }, { "Yes", "Yes (VULKAN_SDK + vulkan-1)" }
            }));
            v = readScopedString(&CppConfigSettings::autoLinkOpenCL, mx);
            props_.push_back(makeDropdownProp("autoLinkOpenCL", "Auto-Link OpenCL SDK", v, mx, {
                { "No", "No" }, { "Yes", "Yes (OCL_ROOT/CUDA_PATH + OpenCL)" }
            }));
            v = readScopedString(&CppConfigSettings::autoLinkOpenGL, mx);
            props_.push_back(makeDropdownProp("autoLinkOpenGL", "Auto-Link OpenGL", v, mx, {
                { "No", "No" }, { "Yes", "Yes (opengl32 / GL)" }
            }));
            v = readScopedString(&CppConfigSettings::posixThreads, mx);
            props_.push_back(makeDropdownProp("posixThreads", "POSIX Threads (-pthread)", v, mx, {
                { "No", "No" }, { "Yes", "Yes" }
            }));
            auto dllDirs = readScopedList(&CppConfigSettings::runtimeDllDirs, mx);
            props_.push_back(makeListProp("runtimeDllDirs", "Runtime DLL Directories (PATH)", dllDirs, mx, PathBrowseKind::Folder));
            auto copyDlls = readScopedList(&CppConfigSettings::copyDlls, mx);
            props_.push_back(makeListProp("copyDlls", "Copy DLLs to Output Dir", copyDlls, mx, PathBrowseKind::File));
        } else if (selectedGroup_ == GroupId::CppBuildEvents) {
            std::string v = readScopedString(&CppConfigSettings::preBuildCommand, mx);
            props_.push_back(makeTextProp("preBuildCommand", "Pre-Build Command", v, mx));
            v = readScopedString(&CppConfigSettings::postBuildCommand, mx);
            props_.push_back(makeTextProp("postBuildCommand", "Post-Build Command", v, mx));
        } else if (selectedGroup_ == GroupId::CppCommandLine) {
            std::string v = readScopedString(&CppConfigSettings::extraCompilerFlags, mx);
            props_.push_back(makeTextProp("extraCompilerFlags", "Additional Compiler Options", v, mx));
            v = readScopedString(&CppConfigSettings::extraLinkerFlags, mx);
            props_.push_back(makeTextProp("extraLinkerFlags", "Additional Linker Options", v, mx));
        }
    }

    void syncInputsToCfg() {
        if (selectedGroup_ == GroupId::Scripts) {
            auto& scripts = activeCfg().scripts;
            const size_t n = std::min(scripts.size(), rows_.size());
            for (size_t i = 0; i < n; ++i) {
                scripts[i].name = rows_[i].fields[0].getText();
                scripts[i].extensions = rows_[i].fields[1].getText();
                scripts[i].command = rows_[i].fields[2].getText();
                if (!scripts[i].isGeneral()) scripts[i].isPrimary = false;
            }
            return;
        }

        auto& cc = activeCfg().cppCompiler;
        for (const auto& p : props_) {
            if (p.isMixed && !p.edited) continue;

            if (p.key == "customPath") {
                cc.customCompilerPath = p.textBox.getText();
            } else if (p.key == "outputDir") {
                writeScopedString(&CppConfigSettings::outputDir, p.textBox.getText());
            } else if (p.key == "outputName") {
                writeScopedString(&CppConfigSettings::outputName, p.textBox.getText());
            } else if (p.key == "workingDir") {
                writeScopedString(&CppConfigSettings::workingDir, p.textBox.getText());
            } else if (p.key == "preBuildCommand") {
                writeScopedString(&CppConfigSettings::preBuildCommand, p.textBox.getText());
            } else if (p.key == "postBuildCommand") {
                writeScopedString(&CppConfigSettings::postBuildCommand, p.textBox.getText());
            } else if (p.key == "extraCompilerFlags") {
                writeScopedString(&CppConfigSettings::extraCompilerFlags, p.textBox.getText());
            } else if (p.key == "extraLinkerFlags") {
                writeScopedString(&CppConfigSettings::extraLinkerFlags, p.textBox.getText());
            } else if (p.kind == PropKind::List) {
                std::vector<std::string> vals;
                for (const auto& li : p.listItems) {
                    vals.push_back(li.textBox.getText());
                }
                if (p.key == "sourceFiles") writeScopedList(&CppConfigSettings::sourceFiles, vals);
                else if (p.key == "definitions") writeScopedList(&CppConfigSettings::definitions, vals);
                else if (p.key == "undefines") writeScopedList(&CppConfigSettings::undefines, vals);
                else if (p.key == "includeDirs") writeScopedList(&CppConfigSettings::includeDirs, vals);
                else if (p.key == "forceIncludes") writeScopedList(&CppConfigSettings::forceIncludes, vals);
                else if (p.key == "libraryDirs") writeScopedList(&CppConfigSettings::libraryDirs, vals);
                else if (p.key == "libraries") writeScopedList(&CppConfigSettings::libraries, vals);
                else if (p.key == "delayLoadDlls") writeScopedList(&CppConfigSettings::delayLoadDlls, vals);
                else if (p.key == "runtimeDllDirs") writeScopedList(&CppConfigSettings::runtimeDllDirs, vals);
                else if (p.key == "copyDlls") writeScopedList(&CppConfigSettings::copyDlls, vals);
            }
        }
    }

    void openHeaderScopeDropdown() {
        openDropdownId_ = -2;
        ddAnchorX_ = headerScopeX_;
        ddAnchorY_ = headerScopeY_ + headerScopeH_;
        ddAnchorW_ = std::max(headerScopeW_, 180.0f);
        dropdownOptions_ = {
            { "debug", "Debug" },
            { "release", "Release" },
            { "all", "All Configurations" }
        };
    }

    void openPropDropdown(int propIdx) {
        if (propIdx < 0 || propIdx >= static_cast<int>(props_.size())) return;
        const auto& p = props_[static_cast<size_t>(propIdx)];
        openDropdownId_ = propIdx;
        ddAnchorX_ = p.ctrlX;
        ddAnchorY_ = p.ctrlY + p.ctrlH;
        ddAnchorW_ = std::max(p.ctrlW, 200.0f);
        dropdownOptions_ = p.options;
    }

    void applyDropdownSelection(int ddId, const std::string& val) {
        syncInputsToCfg();
        if (ddId == -2) {
            if (val == "debug") editScope_ = EditConfigScope::Debug;
            else if (val == "release") editScope_ = EditConfigScope::Release;
            else editScope_ = EditConfigScope::All;
            rebuildActivePanel();
            return;
        }
        if (ddId < 0 || ddId >= static_cast<int>(props_.size())) return;
        auto& p = props_[static_cast<size_t>(ddId)];
        p.value = val;
        p.isMixed = false;
        p.edited = true;

        auto& cc = activeCfg().cppCompiler;
        if (p.key == "compilerId") {
            cc.selectedCompilerId = val;
            rebuildActivePanel();
        } else if (p.key == "customType") {
            cc.customCompilerType = (val == "msvc") ? CppCompilerType::Msvc : CppCompilerType::Gpp;
            rebuildActivePanel();
        } else if (p.key == "editScope") {
            if (val == "debug") editScope_ = EditConfigScope::Debug;
            else if (val == "release") editScope_ = EditConfigScope::Release;
            else editScope_ = EditConfigScope::All;
            rebuildActivePanel();
        } else if (p.key == "targetType") writeScopedString(&CppConfigSettings::targetType, val);
        else if (p.key == "warningLevel") writeScopedString(&CppConfigSettings::warningLevel, val);
        else if (p.key == "warningsAsErrors") writeScopedString(&CppConfigSettings::warningsAsErrors, val);
        else if (p.key == "optimizationLevel") writeScopedString(&CppConfigSettings::optimizationLevel, val);
        else if (p.key == "inlineExpansion") writeScopedString(&CppConfigSettings::inlineExpansion, val);
        else if (p.key == "wholeProgramOpt") writeScopedString(&CppConfigSettings::wholeProgramOpt, val);
        else if (p.key == "fastMath") writeScopedString(&CppConfigSettings::fastMath, val);
        else if (p.key == "archSimd") writeScopedString(&CppConfigSettings::archSimd, val);
        else if (p.key == "cppStandard") writeScopedString(&CppConfigSettings::cppStandard, val);
        else if (p.key == "debugInfo") writeScopedString(&CppConfigSettings::debugInfo, val);
        else if (p.key == "runtimeLibrary") writeScopedString(&CppConfigSettings::runtimeLibrary, val);
        else if (p.key == "enableExceptions") writeScopedString(&CppConfigSettings::enableExceptions, val);
        else if (p.key == "enableRtti") writeScopedString(&CppConfigSettings::enableRtti, val);
        else if (p.key == "charSignedness") writeScopedString(&CppConfigSettings::charSignedness, val);
        else if (p.key == "structAlignment") writeScopedString(&CppConfigSettings::structAlignment, val);
        else if (p.key == "subsystem") writeScopedString(&CppConfigSettings::subsystem, val);
        else if (p.key == "generateImportLib") writeScopedString(&CppConfigSettings::generateImportLib, val);
        else if (p.key == "incrementalLink") writeScopedString(&CppConfigSettings::incrementalLink, val);
        else if (p.key == "autoLinkVulkan") writeScopedString(&CppConfigSettings::autoLinkVulkan, val);
        else if (p.key == "autoLinkOpenCL") writeScopedString(&CppConfigSettings::autoLinkOpenCL, val);
        else if (p.key == "autoLinkOpenGL") writeScopedString(&CppConfigSettings::autoLinkOpenGL, val);
        else if (p.key == "posixThreads") writeScopedString(&CppConfigSettings::posixThreads, val);
    }

    float computePropsTotalHeight(const FontAtlas& atlas) const {
        const float lineH = atlas.lineHeight();
        const float itemH = lineH + 16.0f;
        const float listRowH = lineH + 12.0f;
        float total = 0.0f;
        for (const auto& p : props_) {
            if (p.kind == PropKind::List) {
                total += lineH + 14.0f;
                total += static_cast<float>(p.listItems.size()) * listRowH + 8.0f;
            } else {
                total += itemH;
            }
        }
        return total;
    }

    uikit::DropdownMenuLayout currentDropdownLayout(const FontAtlas& atlas) const {
        std::vector<uikit::DropdownEntry> entries;
        entries.reserve(dropdownOptions_.size());
        for (const auto& opt : dropdownOptions_) {
            entries.push_back({ opt.value, opt.label, true });
        }
        return uikit::computeDropdownLayout(ddAnchorX_, ddAnchorY_, ddAnchorW_, entries, atlas,
                                            x_ + w_ - 6.0f, y_ + h_ - 10.0f, ddAnchorY_ - 28.0f);
    }

    void renderDropdownMenu(UIRenderer& renderer, const FontAtlas& atlas) const {
        std::vector<uikit::DropdownEntry> entries;
        entries.reserve(dropdownOptions_.size());
        for (const auto& opt : dropdownOptions_) {
            entries.push_back({ opt.value, opt.label, true });
        }
        const auto layout = uikit::computeDropdownLayout(ddAnchorX_, ddAnchorY_, ddAnchorW_, entries, atlas,
                                                         x_ + w_ - 6.0f, y_ + h_ - 10.0f, ddAnchorY_ - 28.0f);
        uikit::renderDropdownOverlay(renderer, layout, entries, mouseX_, mouseY_, !pathPicker_.isOpen());
    }

    void renderScriptsPanel(UIRenderer& renderer, const FontAtlas& atlas, double now,
                            float rX, float rW, float bodyTop, float lineH, float charW) {
        renderer.setScissor(static_cast<int32_t>(rX + 8.0f), static_cast<int32_t>(bodyTop + 4.0f),
                            static_cast<uint32_t>(std::max(0.0f, rW - 16.0f)), static_cast<uint32_t>(lineH * 2.0f + 8.0f));
        renderer.drawText(U"Scripts (empty Ext = general command)", rX + 12.0f, bodyTop + 8.0f + atlas.ascent(), hexColor(0xF1FA8C));
        renderer.drawText(U"Vars: {file} {filename} {name} {ext} {dir} {project}",
                          rX + 12.0f, bodyTop + 10.0f + lineH + atlas.ascent(), hexColor(0x8C587A));
        renderer.resetScissor();

        const float lTop = rightListTopY(atlas);
        const float lBot = rightListBottomY(atlas);
        const float lH = std::max(0.0f, lBot - lTop);
        renderer.setScissor(static_cast<int32_t>(rX + 2.0f), static_cast<int32_t>(lTop),
                            static_cast<uint32_t>(std::max(0.0f, rW - 4.0f)), static_cast<uint32_t>(lH));

        const float blockH = rowBlockHeight(atlas);
        const auto& scripts = activeCfg().scripts;

        for (size_t i = 0; i < rows_.size(); ++i) {
            auto& r = rows_[i];
            const float ry = std::round(lTop + static_cast<float>(i) * blockH - scrollY_);
            const float fieldH = lineH + 8.0f;

            r.cbW = charW * 3.0f + 6.0f;
            r.cbH = fieldH;
            r.cbX = rX + 10.0f;
            r.cbY = ry + 4.0f;

            r.delW = charW * 3.0f + 6.0f;
            r.delH = fieldH;
            r.delX = rX + rW - r.delW - 10.0f;
            r.delY = ry + 4.0f;

            const float usableW = std::max(120.0f, r.delX - (r.cbX + r.cbW + 12.0f));
            const float nameW = std::round(usableW * 0.24f);
            const float extW = std::round(usableW * 0.22f);
            const float cmdW = std::max(60.0f, usableW - nameW - extW - 16.0f);

            const float x0 = r.cbX + r.cbW + 8.0f;
            const float x1 = x0 + nameW + 8.0f;
            const float x2 = x1 + extW + 8.0f;

            r.fields[0].setBounds(x0, ry + 4.0f, nameW, fieldH);
            r.fields[1].setBounds(x1, ry + 4.0f, extW, fieldH);
            r.fields[2].setBounds(x2, ry + 4.0f, cmdW, fieldH);

            if (ry + blockH < lTop || ry > lBot) continue;

            renderer.drawRect(rX + 6.0f, ry, rW - 12.0f, blockH - 4.0f, hexColor(0x2B0920));

            const bool isGen = (i < scripts.size()) && scripts[i].isGeneral();
            const bool isPrim = isGen && scripts[i].isPrimary;
            const char* cbLbl = isGen ? (isPrim ? "[x]" : "[ ]") : "[-]";
            const glm::vec4 cbCol = !isGen ? hexColor(0x5A4252) : (isPrim ? hexColor(0x50FA7B) : hexColor(0xD8BFD0));
            renderer.drawText(TextEncoding::utf8ToUtf32(cbLbl), r.cbX + 3.0f, r.cbY + 4.0f + atlas.ascent(), cbCol);

            for (int f = 0; f < 3; ++f) r.fields[f].render(renderer, now);

            const bool bgHov = (!pathPicker_.isOpen() && openDropdownId_ == -1);
            const bool delHov = bgHov && pointInRect(mouseX_, mouseY_, r.delX, r.delY, r.delW, r.delH);
            if (delHov) renderer.drawRectOutline(r.delX, r.delY, r.delW, r.delH, 1.0f, hexColor(0xFF5555));
            renderer.drawText(U"[x]", r.delX + 3.0f, r.delY + 4.0f + atlas.ascent(),
                              delHov ? hexColor(0xFF5555) : hexColor(0xB898AD));
        }
        renderer.resetScissor();

        float px, py, pw, ph;
        addButtonBounds(atlas, px, py, pw, ph);
        const bool bgHov = (!pathPicker_.isOpen() && openDropdownId_ == -1);
        const bool addHov = bgHov && pointInRect(mouseX_, mouseY_, px, py, pw, ph);
        renderer.drawRect(px, py, pw, ph, addHov ? hexColor(0x4A1438) : hexColor(0x2B0920));
        if (addHov) renderer.drawRectOutline(px, py, pw, ph, 1.0f, hexColor(0x50FA7B));
        renderer.drawText(U"[+]", px + 6.0f, py + 4.0f + atlas.ascent(), hexColor(0x50FA7B));
    }

    void renderCompilersOverview(UIRenderer& renderer, const FontAtlas& atlas,
                                 float rX, float rW, float bodyTop, float lineH) {
        const char* title = editingLocal_ ? "Project Compilers" : "Global Compiler Defaults (inherited by new projects)";
        renderer.drawText(TextEncoding::utf8ToUtf32(title), rX + 14.0f, bodyTop + 10.0f + atlas.ascent(), hexColor(0xF1FA8C));
        renderer.drawText(U"Select a language to configure toolchain and build options:",
                          rX + 14.0f, bodyTop + 14.0f + lineH + atlas.ascent(), hexColor(0xB898AD));

        compilersCardX_ = rX + 14.0f;
        compilersCardY_ = bodyTop + 26.0f + lineH * 2.0f;
        compilersCardW_ = std::max(120.0f, rW - 28.0f);
        compilersCardH_ = lineH + 18.0f;

        const bool bgHov = (!pathPicker_.isOpen() && openDropdownId_ == -1);
        const bool hov = bgHov && pointInRect(mouseX_, mouseY_, compilersCardX_, compilersCardY_, compilersCardW_, compilersCardH_);
        renderer.drawRect(compilersCardX_, compilersCardY_, compilersCardW_, compilersCardH_,
                          hov ? hexColor(0x4A1438) : hexColor(0x2B0920));
        renderer.drawRectOutline(compilersCardX_, compilersCardY_, compilersCardW_, compilersCardH_, 1.0f,
                                 hov ? hexColor(0xFF79C6) : hexColor(0x52183F));

        const auto comp = CompilerTools::resolveCompiler(activeCfg().cppCompiler, detectedCompilers_);
        std::string text = "C++   (" + comp.displayName + ")";
        renderer.drawText(TextEncoding::utf8ToUtf32(text),
                          compilersCardX_ + 12.0f, compilersCardY_ + 9.0f + atlas.ascent(), hexColor(0x8BE9FD));
        renderer.drawText(U"->", compilersCardX_ + compilersCardW_ - 30.0f,
                          compilersCardY_ + 9.0f + atlas.ascent(), hexColor(0x50FA7B));
    }

    std::string groupTitle() const {
        switch (selectedGroup_) {
            case GroupId::CppRoot: return "C++ Compiler & Configuration";
            case GroupId::CppGeneral: return "C++ > General";
            case GroupId::CppOptimization: return "C++ > Optimization";
            case GroupId::CppPreprocessor: return "C++ > Preprocessor";
            case GroupId::CppIncludeDirs: return "C++ > Include Directories";
            case GroupId::CppCodeGen: return "C++ > Code Generation";
            case GroupId::CppLinker: return "C++ > Linker";
            case GroupId::CppLibrariesSdk: return "C++ > Libraries & SDKs";
            case GroupId::CppBuildEvents: return "C++ > Build Events";
            case GroupId::CppCommandLine: return "C++ > Command Line";
            default: return "";
        }
    }

    void renderCppPanel(UIRenderer& renderer, const FontAtlas& atlas, double now,
                        float rX, float rW, float bodyTop, float lineH, float charW) {
        renderer.drawText(TextEncoding::utf8ToUtf32(groupTitle()),
                          rX + 12.0f, bodyTop + 10.0f + atlas.ascent(), hexColor(0xF1FA8C));

        const bool bgHov = (!pathPicker_.isOpen() && openDropdownId_ == -1);
        if (isLevel3Group(selectedGroup_)) {
            const std::string scLbl = scopeLabel(editScope_) + " v";
            headerScopeW_ = std::round(static_cast<float>(scLbl.size()) * charW + 16.0f);
            headerScopeH_ = std::round(lineH + 6.0f);
            headerScopeX_ = std::round(rX + rW - headerScopeW_ - 12.0f);
            headerScopeY_ = std::round(bodyTop + 7.0f);
            const bool hHov = bgHov && pointInRect(mouseX_, mouseY_, headerScopeX_, headerScopeY_, headerScopeW_, headerScopeH_);
            renderer.drawRect(headerScopeX_, headerScopeY_, headerScopeW_, headerScopeH_,
                              (openDropdownId_ == -2 || hHov) ? hexColor(0x4A1438) : hexColor(0x2B0920));
            renderer.drawRectOutline(headerScopeX_, headerScopeY_, headerScopeW_, headerScopeH_, 1.0f, hexColor(0x8C3270));
            renderer.drawText(TextEncoding::utf8ToUtf32(scLbl),
                              headerScopeX_ + 8.0f, headerScopeY_ + 3.0f + atlas.ascent(), hexColor(0x8BE9FD));
        }

        renderer.drawRect(rX + 8.0f, bodyTop + lineH + 18.0f, rW - 16.0f, 1.0f, hexColor(0x52183F));

        const float pTop = propListTopY(atlas);
        const float pBot = propListBottomY();
        const float pH = std::max(0.0f, pBot - pTop);

        renderer.setScissor(static_cast<int32_t>(rX + 2.0f), static_cast<int32_t>(pTop),
                            static_cast<uint32_t>(std::max(0.0f, rW - 4.0f)), static_cast<uint32_t>(pH));

        float maxLabelW = 140.0f;
        for (const auto& p : props_) {
            if (p.kind == PropKind::Dropdown || p.kind == PropKind::Text) {
                maxLabelW = std::max(maxLabelW, static_cast<float>(p.label.size()) * charW + 8.0f);
            }
        }
        const float maxAllowedLabelW = std::max(140.0f, rW - 190.0f);
        const float labelW = std::round(std::min(maxLabelW, maxAllowedLabelW));
        const float ctrlX = rX + 12.0f + labelW + 10.0f;
        const float ctrlW = std::max(120.0f, rX + rW - 16.0f - ctrlX);
        const float fieldH = lineH + 8.0f;
        const float itemH = lineH + 16.0f;
        const float listRowH = lineH + 12.0f;
        const float browseBtnW = std::round(5.0f * charW + 8.0f);

        auto drawPropLabel = [&](const std::string& lbl, float lx, float ly, float maxW, const glm::vec4& col) {
            const size_t maxChars = static_cast<size_t>(std::max(4.0f, maxW / charW));
            std::string disp = lbl;
            if (disp.size() > maxChars) {
                disp = disp.substr(0, maxChars - 3) + "...";
            }
            renderer.drawText(TextEncoding::utf8ToUtf32(disp), lx, ly, col);
        };

        float curY = std::round(pTop + 4.0f - scrollY_);

        for (size_t i = 0; i < props_.size(); ++i) {
            auto& p = props_[i];
            if (p.kind == PropKind::Dropdown) {
                p.ctrlX = ctrlX;
                p.ctrlY = curY + 2.0f;
                p.ctrlW = ctrlW;
                p.ctrlH = fieldH;
                if (curY + itemH >= pTop && curY <= pBot) {
                    drawPropLabel(p.label, rX + 12.0f, curY + 6.0f + atlas.ascent(), labelW, hexColor(0xD8BFD0));
                    const bool hov = bgHov && pointInRect(mouseX_, mouseY_, p.ctrlX, p.ctrlY, p.ctrlW, p.ctrlH);
                    const bool active = (openDropdownId_ == static_cast<int>(i));
                    renderer.drawRect(p.ctrlX, p.ctrlY, p.ctrlW, p.ctrlH,
                                      active ? hexColor(0x4A1438) : (hov ? hexColor(0x360C27) : hexColor(0x1E0516)));
                    renderer.drawRectOutline(p.ctrlX, p.ctrlY, p.ctrlW, p.ctrlH, 1.0f,
                                             active ? hexColor(0xFF79C6) : hexColor(0x52183F));

                    std::string disp;
                    if (!p.isMixed) {
                        disp = p.value;
                        for (const auto& opt : p.options) {
                            if (opt.value == p.value) { disp = opt.label; break; }
                        }
                    }
                    const size_t maxChars = static_cast<size_t>(std::max(4.0f, (p.ctrlW - 28.0f) / charW));
                    if (disp.size() > maxChars) disp = disp.substr(0, maxChars - 3) + "...";
                    renderer.drawText(TextEncoding::utf8ToUtf32(disp),
                                      p.ctrlX + 8.0f, p.ctrlY + 4.0f + atlas.ascent(), hexColor(0xFFFFFF));
                    renderer.drawText(U"v", p.ctrlX + p.ctrlW - 14.0f,
                                      p.ctrlY + 4.0f + atlas.ascent(), hexColor(0xFF79C6));
                }
                curY += itemH;
            } else if (p.kind == PropKind::Text) {
                const bool hasBrowse = (p.pathKind != PathBrowseKind::None);
                p.ctrlX = ctrlX;
                p.ctrlY = curY + 2.0f;
                p.ctrlH = fieldH;
                if (hasBrowse) {
                    p.browseW = browseBtnW;
                    p.browseH = fieldH;
                    p.browseX = ctrlX + ctrlW - p.browseW;
                    p.browseY = p.ctrlY;
                    p.ctrlW = std::max(60.0f, ctrlW - p.browseW - 6.0f);
                } else {
                    p.ctrlW = ctrlW;
                }
                p.textBox.setBounds(p.ctrlX, p.ctrlY, p.ctrlW, p.ctrlH);
                if (curY + itemH >= pTop && curY <= pBot) {
                    drawPropLabel(p.label, rX + 12.0f, curY + 6.0f + atlas.ascent(), labelW, hexColor(0xD8BFD0));
                    p.textBox.render(renderer, now);
                    if (hasBrowse) {
                        const bool bHov = bgHov && pointInRect(mouseX_, mouseY_, p.browseX, p.browseY, p.browseW, p.browseH);
                        renderer.drawRect(p.browseX, p.browseY, p.browseW, p.browseH,
                                          bHov ? hexColor(0x4A1438) : hexColor(0x2B0920));
                        renderer.drawRectOutline(p.browseX, p.browseY, p.browseW, p.browseH, 1.0f,
                                                 bHov ? hexColor(0xFF79C6) : hexColor(0x52183F));
                        renderer.drawText(U"[...]", p.browseX + 4.0f, p.browseY + 4.0f + atlas.ascent(), hexColor(0x8BE9FD));
                    }
                }
                curY += itemH;
            } else if (p.kind == PropKind::List) {
                const float headerH = lineH + 14.0f;
                p.addW = std::round(3.0f * charW + 10.0f);
                p.addH = std::round(lineH + 6.0f);
                p.addX = rX + 12.0f + static_cast<float>(p.label.size()) * charW + 12.0f;
                p.addX = std::min(p.addX, rX + rW - p.addW - 16.0f);
                p.addY = curY + 2.0f;

                if (curY + headerH >= pTop && curY <= pBot) {
                    drawPropLabel(p.label, rX + 12.0f, curY + 5.0f + atlas.ascent(),
                                  std::max(60.0f, p.addX - (rX + 12.0f) - 8.0f), hexColor(0x8BE9FD));
                    const bool addHov = bgHov && pointInRect(mouseX_, mouseY_, p.addX, p.addY, p.addW, p.addH);
                    renderer.drawRect(p.addX, p.addY, p.addW, p.addH, addHov ? hexColor(0x4A1438) : hexColor(0x2B0920));
                    if (addHov) renderer.drawRectOutline(p.addX, p.addY, p.addW, p.addH, 1.0f, hexColor(0x50FA7B));
                    renderer.drawText(U"[+]", p.addX + 5.0f, p.addY + 3.0f + atlas.ascent(), hexColor(0x50FA7B));
                }
                curY += headerH;

                const bool hasBrowse = (p.pathKind != PathBrowseKind::None);
                for (size_t j = 0; j < p.listItems.size(); ++j) {
                    auto& li = p.listItems[j];
                    const float rowH = lineH + 6.0f;
                    li.delW = charW * 3.0f + 6.0f;
                    li.delH = rowH;
                    li.delX = rX + rW - li.delW - 16.0f;
                    li.delY = curY + 2.0f;
                    float boxRight = li.delX - 8.0f;
                    if (hasBrowse) {
                        li.browseW = browseBtnW;
                        li.browseH = rowH;
                        li.browseX = li.delX - li.browseW - 6.0f;
                        li.browseY = curY + 2.0f;
                        boxRight = li.browseX - 6.0f;
                    }
                    const float boxX = rX + 24.0f;
                    const float boxW = std::max(80.0f, boxRight - boxX);
                    li.textBox.setBounds(boxX, curY + 2.0f, boxW, rowH);

                    if (curY + listRowH >= pTop && curY <= pBot) {
                        li.textBox.render(renderer, now);
                        if (hasBrowse) {
                            const bool bHov = bgHov && pointInRect(mouseX_, mouseY_, li.browseX, li.browseY, li.browseW, li.browseH);
                            renderer.drawRect(li.browseX, li.browseY, li.browseW, li.browseH,
                                              bHov ? hexColor(0x4A1438) : hexColor(0x2B0920));
                            renderer.drawRectOutline(li.browseX, li.browseY, li.browseW, li.browseH, 1.0f,
                                                     bHov ? hexColor(0xFF79C6) : hexColor(0x52183F));
                            renderer.drawText(U"[...]", li.browseX + 4.0f, li.browseY + 3.0f + atlas.ascent(), hexColor(0x8BE9FD));
                        }
                        const bool delHov = bgHov && pointInRect(mouseX_, mouseY_, li.delX, li.delY, li.delW, li.delH);
                        if (delHov) renderer.drawRectOutline(li.delX, li.delY, li.delW, li.delH, 1.0f, hexColor(0xFF5555));
                        renderer.drawText(U"[x]", li.delX + 3.0f, li.delY + 3.0f + atlas.ascent(),
                                          delHov ? hexColor(0xFF5555) : hexColor(0xB898AD));
                    }
                    curY += listRowH;
                }
                curY += 8.0f;
            }
        }

        if (selectedGroup_ == GroupId::CppRoot) {
            if (activeCfg().cppCompiler.selectedCompilerId == "custom") {
                renderer.drawText(U"Warning: Custom compiler path may behave differently",
                                  rX + 12.0f, curY + 8.0f + atlas.ascent(), hexColor(0xFFB86C));
                curY += lineH + 14.0f;
            }
            const auto comp = CompilerTools::resolveCompiler(activeCfg().cppCompiler, detectedCompilers_);
            const std::string info = std::string("Active type: ") +
                (comp.type == CppCompilerType::Msvc ? "MSVC (cl.exe)" : "g++") +
                " | Editing: " + scopeLabel(editScope_) +
                (editingLocal_ ? "" : " (Global defaults)");
            renderer.drawText(TextEncoding::utf8ToUtf32(info),
                              rX + 12.0f, curY + 8.0f + atlas.ascent(), hexColor(0x8C587A));
        }

        renderer.resetScissor();
    }
};
