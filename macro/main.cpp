#define STB_TRUETYPE_IMPLEMENTATION

#include "core/FontAtlas.hpp"
#include "core/FastRegex.hpp"
#include "core/VulkanUIEngine.hpp"
#include "ui/UIConsoleTextBox.hpp"
#include "ui/UIFileExplorer.hpp"
#include "ui/UITabBar.hpp"
#include "terminal/TerminalSession.hpp"
#include "languages/ILanguageSupport.hpp"
#include "languages/CppLanguageSupport.hpp"
#include "languages/PythonLanguageSupport.hpp"
#include "languages/JsLanguageSupport.hpp"
#include "languages/HtmlLanguageSupport.hpp"
#include "languages/CssLanguageSupport.hpp"
#include "languages/JsonLanguageSupport.hpp"
#include "languages/ConfigLanguageSupport.hpp"
#include "languages/MarkdownLanguageSupport.hpp"
#include "languages/ShaderLanguageSupport.hpp"
#include "languages/ShellLanguageSupport.hpp"
#include "languages/SqlLanguageSupport.hpp"
#include "languages/AsmLanguageSupport.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int kInitialWidth = 1280;
constexpr int kInitialHeight = 800;
constexpr float kSidebarWidth = 50.0f;
constexpr float kBtnSize = 40.0f;
constexpr float kBtnMargin = 5.0f;
constexpr float kResizeHitHalfWidth = 5.0f;

enum class FirstPanel {
    None,
    Explorer,
    Terminal
};

struct OpenTab {
    std::filesystem::path path;
    std::string text;
    std::string statusNote;
    bool modified = false;
    TextBoxEditorState editorState;
};

struct AppState {
    VulkanUIEngine engine;
    FontAtlas fontAtlas;
    UIConsoleTextBox consoleBox;
    UIConsoleTextBox editorBox;
    UIConsoleTextBox findBox;
    UIConsoleTextBox replaceBox;
    UIFileExplorer explorer;
    UITabBar tabBar;
    TerminalSession terminal;
    LanguageRegistry languageRegistry;

    std::vector<OpenTab> openTabs;
    int activeTabIndex = -1;
    std::vector<std::filesystem::path> mruOrder;
    bool mruCycling = false;
    std::vector<std::filesystem::path> mruSnapshot;
    size_t mruCycleIdx = 0;

    bool explorerOpen = false;
    bool terminalOpen = false;
    bool editorOpen = false;
    bool findOpen = false;
    bool replaceOpen = false;
    bool searchCaseSensitive = false;
    bool searchWholeWord = false;
    bool searchRegex = false;
    std::vector<SearchMatch> searchMatches;
    int currentMatchIdx = -1;
    FirstPanel firstPanel = FirstPanel::None;

    float explorerWidth = 250.0f;
    float terminalHeight = 300.0f;

    bool resizingExplorer = false;
    bool resizingTerminal = false;
    bool hoverExplorerEdge = false;
    bool hoverTerminalEdge = false;

    GLFWcursor* hResizeCursor = nullptr;
    GLFWcursor* vResizeCursor = nullptr;

    std::filesystem::path editorFilePath;
    std::string editorStatusNote;

    int windowWidth = kInitialWidth;
    int windowHeight = kInitialHeight;
    double mouseX = 0.0;
    double mouseY = 0.0;

    float statusBarHeight() const {
        return std::round(fontAtlas.lineHeight() + 14.0f);
    }

    float tabBarHeight() const {
        return std::round(fontAtlas.lineHeight() + 16.0f);
    }

    float findRowHeight() const {
        return std::round(fontAtlas.lineHeight() + 12.0f);
    }

    float findBarTotalHeight() const {
        if (!findOpen) return 0.0f;
        const float rh = findRowHeight();
        return replaceOpen ? (rh * 2.0f + 4.0f) : (rh + 2.0f);
    }

    struct FindBarButton {
        float x, y, w, h;
        const char* label;
        bool active;
        int id; // 0:prev, 1:next, 2:case, 3:word, 4:regex, 5:close, 6:repOne, 7:repAll
    };

    std::vector<FindBarButton> getFindBarButtons() const {
        std::vector<FindBarButton> btns;
        if (!editorOpen || !findOpen) return btns;
        float cx = 0, cy = 0, cw = 0, ch = 0;
        centerBounds(cx, cy, cw, ch);
        const float sbH = statusBarHeight();
        const float rh = findRowHeight();
        const float barY = cy + ch - sbH - findBarTotalHeight();
        const float charW = fontAtlas.charAdvance();

        auto pushBtn = [&](float& bx, float by, const char* lbl, bool act, int id) {
            const float bw = std::round(static_cast<float>(std::strlen(lbl)) * charW + 10.0f);
            btns.push_back({ bx, by + 2.0f, bw, rh - 4.0f, lbl, act, id });
            bx += bw + 4.0f;
        };

        float bx = cx + 6.0f;
        pushBtn(bx, barY, "[^]", false, 0);
        pushBtn(bx, barY, "[v]", false, 1);
        pushBtn(bx, barY, "[Aa]", searchCaseSensitive, 2);
        pushBtn(bx, barY, "[W]", searchWholeWord, 3);
        pushBtn(bx, barY, "[.*]", searchRegex, 4);
        pushBtn(bx, barY, "[x]", false, 5);

        if (replaceOpen) {
            float rx = cx + 6.0f;
            const float ry = barY + rh + 2.0f;
            pushBtn(rx, ry, "[->]", false, 6);
            pushBtn(rx, ry, "[*>]", false, 7);
        }
        return btns;
    }

    float clampedExplorerWidth() const {
        const float maxW = std::max(160.0f, static_cast<float>(windowWidth) - kSidebarWidth - 140.0f);
        return std::round(std::clamp(explorerWidth, 160.0f, maxW));
    }

    float clampedTerminalHeight() const {
        const float maxH = std::max(120.0f, static_cast<float>(windowHeight) - 140.0f);
        return std::round(std::clamp(terminalHeight, 120.0f, maxH));
    }

    void centerBounds(float& outX, float& outY, float& outW, float& outH) const {
        const float w = static_cast<float>(windowWidth);
        const float h = static_cast<float>(windowHeight);
        const float expW = explorerOpen ? clampedExplorerWidth() : 0.0f;
        const float termH = terminalOpen ? clampedTerminalHeight() : 0.0f;
        const float tbH = tabBarHeight();
        outX = kSidebarWidth + expW;
        outY = tbH;
        outW = std::max(80.0f, w - outX);
        outH = std::max(80.0f, h - tbH - termH);
    }

    void explorerBounds(float& outX, float& outY, float& outW, float& outH) const {
        const float h = static_cast<float>(windowHeight);
        const float termH = clampedTerminalHeight();
        outX = kSidebarWidth;
        outY = 0.0f;
        outW = clampedExplorerWidth();
        outH = (terminalOpen && firstPanel == FirstPanel::Terminal)
            ? std::max(80.0f, h - termH)
            : h;
    }

    void terminalBounds(float& outX, float& outY, float& outW, float& outH) const {
        const float w = static_cast<float>(windowWidth);
        const float h = static_cast<float>(windowHeight);
        const float expW = clampedExplorerWidth();
        const float termH = std::min(clampedTerminalHeight(), h);
        outX = (explorerOpen && firstPanel == FirstPanel::Explorer)
            ? (kSidebarWidth + expW)
            : kSidebarWidth;
        outY = std::max(0.0f, h - termH);
        outW = std::max(100.0f, w - outX);
        outH = termH;
    }

    void explorerButtonBounds(float& x, float& y, float& w, float& h) const {
        x = kBtnMargin;
        y = 8.0f;
        w = kBtnSize;
        h = kBtnSize;
    }

    void terminalButtonBounds(float& x, float& y, float& w, float& h) const {
        x = kBtnMargin;
        y = std::max(56.0f, static_cast<float>(windowHeight) - kBtnSize - 8.0f);
        w = kBtnSize;
        h = kBtnSize;
    }

    static bool pointInRect(double px, double py, float x, float y, float w, float h) {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }

    bool hitTestExplorerEdge(double mx, double my) const {
        if (!explorerOpen) return false;
        float ex = 0, ey = 0, ew = 0, eh = 0;
        explorerBounds(ex, ey, ew, eh);
        const float edgeX = ex + ew;
        return std::abs(mx - edgeX) <= kResizeHitHalfWidth && my >= ey && my <= ey + eh;
    }

    bool hitTestTerminalEdge(double mx, double my) const {
        if (!terminalOpen) return false;
        float tx = 0, ty = 0, tw = 0, th = 0;
        terminalBounds(tx, ty, tw, th);
        const float edgeY = ty;
        return std::abs(my - edgeY) <= kResizeHitHalfWidth && mx >= tx && mx <= tx + tw;
    }

    void updateLayout() {
        explorerWidth = clampedExplorerWidth();
        terminalHeight = clampedTerminalHeight();
        explorer.setWindowSize(windowWidth, windowHeight);

        if (explorerOpen) {
            float ex = 0, ey = 0, ew = 0, eh = 0;
            explorerBounds(ex, ey, ew, eh);
            explorer.setBounds(ex, ey, ew, eh);
        }

        if (terminalOpen) {
            float tx = 0, ty = 0, tw = 0, th = 0;
            terminalBounds(tx, ty, tw, th);
            consoleBox.setBounds(tx, ty, tw, th);
        }

        float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
        centerBounds(cx, cy, cw, ch);
        tabBar.setBounds(cx, 0.0f, cw, tabBarHeight());
        refreshTabBar();

        const float sbH = statusBarHeight();
        const float fbH = findBarTotalHeight();
        editorBox.setBounds(cx, cy, cw, std::max(60.0f, ch - sbH - fbH));

        if (findOpen) {
            const float rh = findRowHeight();
            const float barY = cy + ch - sbH - fbH;
            const auto btns = getFindBarButtons();
            const float promptReserve = std::round(fontAtlas.charAdvance() + 8.0f);
            float findX = cx + 6.0f;
            for (const auto& b : btns) {
                if (b.id <= 5) findX = b.x + b.w + 6.0f;
            }
            findX += promptReserve;
            const float countW = fontAtlas.charAdvance() * 9.0f;
            findBox.setBounds(findX, barY + 2.0f, std::max(60.0f, cx + cw - findX - countW - 8.0f), rh - 4.0f);

            if (replaceOpen) {
                float repX = cx + 6.0f;
                for (const auto& b : btns) {
                    if (b.id >= 6) repX = b.x + b.w + 6.0f;
                }
                repX += promptReserve;
                replaceBox.setBounds(repX, barY + rh + 4.0f, std::max(60.0f, cx + cw - repX - 8.0f), rh - 4.0f);
            }
        }
    }

    void toggleExplorer() {
        if (!explorerOpen) {
            explorerOpen = true;
            if (!terminalOpen) firstPanel = FirstPanel::Explorer;
            explorer.setRootPath(terminal.cwd());
            explorer.refresh();
        } else {
            explorerOpen = false;
            firstPanel = terminalOpen ? FirstPanel::Terminal : FirstPanel::None;
        }
        updateLayout();
    }

    void toggleTerminal() {
        if (!terminalOpen) {
            terminalOpen = true;
            if (!explorerOpen) firstPanel = FirstPanel::Terminal;
            consoleBox.setFocused(true);
            editorBox.setFocused(false);
        } else {
            terminalOpen = false;
            firstPanel = explorerOpen ? FirstPanel::Explorer : FirstPanel::None;
            consoleBox.setFocused(false);
            if (editorOpen) editorBox.setFocused(true);
        }
        updateLayout();
    }

    void printPrompt() {
        consoleBox.appendColoredText(TextEncoding::pathToUtf8(terminal.cwd()), hexColor(0x8BE9FD), &fontAtlas);
        consoleBox.appendColoredText(" > ", hexColor(0xFF79C6), &fontAtlas);
        consoleBox.lockCurrentAsProtected();
        consoleBox.setInputLocked(false);
    }

    void refreshTabBar() {
        std::vector<std::filesystem::path> paths;
        std::vector<bool> modFlags;
        paths.reserve(openTabs.size());
        modFlags.reserve(openTabs.size());
        for (size_t i = 0; i < openTabs.size(); ++i) {
            paths.push_back(openTabs[i].path);
            const bool isMod = (static_cast<int>(i) == activeTabIndex)
                ? editorBox.isModified()
                : openTabs[i].modified;
            modFlags.push_back(isMod);
        }
        tabBar.setTabs(paths, modFlags, activeTabIndex, fontAtlas);
    }

    void touchMru(const std::filesystem::path& p) {
        const auto norm = p.lexically_normal();
        mruOrder.erase(
            std::remove_if(mruOrder.begin(), mruOrder.end(),
                           [&](const auto& item) { return item.lexically_normal() == norm; }),
            mruOrder.end()
        );
        mruOrder.insert(mruOrder.begin(), norm);
    }

    void removeFromMru(const std::filesystem::path& p) {
        const auto norm = p.lexically_normal();
        mruOrder.erase(
            std::remove_if(mruOrder.begin(), mruOrder.end(),
                           [&](const auto& item) { return item.lexically_normal() == norm; }),
            mruOrder.end()
        );
    }

    void saveActiveTabState() {
        if (activeTabIndex >= 0 && activeTabIndex < static_cast<int>(openTabs.size())) {
            OpenTab& cur = openTabs[static_cast<size_t>(activeTabIndex)];
            cur.text = editorBox.getText();
            cur.modified = editorBox.isModified();
            cur.statusNote = editorStatusNote;
            cur.editorState = editorBox.exportEditorState();
        }
    }

    void loadTabIntoEditor(int index, bool updateMru = true) {
        if (index < 0 || index >= static_cast<int>(openTabs.size())) return;
        activeTabIndex = index;
        const OpenTab& tab = openTabs[static_cast<size_t>(index)];
        editorFilePath = tab.path;
        editorStatusNote = tab.statusNote;
        explorer.setSelectedPath(tab.path);
        if (updateMru) touchMru(tab.path);

        auto lang = languageRegistry.findForFile(tab.path);
        if (lang) {
            std::vector<std::filesystem::path> includeDirs = {
                terminal.cwd(),
                std::filesystem::path("C:/Users/Asan/source/repos/commonLib")
            };
            lang->setFileContext(tab.path, includeDirs);
        }
        editorBox.setLanguageSupport(lang);
        editorBox.setText(tab.text);
        editorBox.restoreEditorState(tab.editorState);
        editorBox.setModified(tab.modified);
        editorOpen = true;
        editorBox.setFocused(true);
        consoleBox.setFocused(false);
        findBox.setFocused(false);
        replaceBox.setFocused(false);
        refreshTabBar();
        tabBar.ensureActiveVisible();
        updateLayout();
        if (findOpen) runSearch();
    }

    void switchToTab(size_t index, bool updateMru = true) {
        if (index >= openTabs.size()) return;
        if (static_cast<int>(index) == activeTabIndex) {
            editorBox.setFocused(true);
            consoleBox.setFocused(false);
            return;
        }
        saveActiveTabState();
        loadTabIntoEditor(static_cast<int>(index), updateMru);
    }

    void closeTab(size_t index) {
        if (index >= openTabs.size()) return;
        const bool closingActive = (static_cast<int>(index) == activeTabIndex);
        removeFromMru(openTabs[index].path);
        openTabs.erase(openTabs.begin() + static_cast<ptrdiff_t>(index));

        if (openTabs.empty()) {
            activeTabIndex = -1;
            exitEditor();
            refreshTabBar();
            return;
        }

        if (closingActive) {
            const int nextIdx = std::min(static_cast<int>(index), static_cast<int>(openTabs.size()) - 1);
            loadTabIntoEditor(nextIdx);
        } else {
            if (static_cast<int>(index) < activeTabIndex) {
                --activeTabIndex;
            }
            refreshTabBar();
        }
    }

    bool writeTabToDisk(OpenTab& tab) {
        std::error_code ec;
        if (tab.path.has_parent_path()) {
            std::filesystem::create_directories(tab.path.parent_path(), ec);
        }
        std::ofstream out(tab.path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(tab.text.data(), static_cast<std::streamsize>(tab.text.size()));
        tab.modified = false;
        tab.statusNote = " [Saved]";
        return true;
    }

    void saveAllTabs() {
        saveActiveTabState();
        for (size_t i = 0; i < openTabs.size(); ++i) {
            if (openTabs[i].modified) {
                writeTabToDisk(openTabs[i]);
            }
        }
        if (activeTabIndex >= 0 && activeTabIndex < static_cast<int>(openTabs.size())) {
            editorBox.setModified(false);
            editorStatusNote = openTabs[static_cast<size_t>(activeTabIndex)].statusNote;
        }
        if (explorerOpen) explorer.refresh();
        refreshTabBar();
    }

    void closeAllTabs(bool saveFirst) {
        if (saveFirst) saveAllTabs();
        openTabs.clear();
        mruOrder.clear();
        mruCycling = false;
        activeTabIndex = -1;
        exitEditor();
        refreshTabBar();
    }

    void saveAndCloseActiveTab() {
        if (activeTabIndex < 0 || activeTabIndex >= static_cast<int>(openTabs.size())) return;
        saveActiveTabState();
        if (openTabs[static_cast<size_t>(activeTabIndex)].modified) {
            saveEditorFile();
        }
        closeTab(static_cast<size_t>(activeTabIndex));
    }

    void stepMruTab() {
        if (openTabs.size() <= 1) return;
        if (!mruCycling) {
            mruCycling = true;
            mruSnapshot = mruOrder;
            mruCycleIdx = 0;
        }
        if (mruSnapshot.size() <= 1) return;
        mruCycleIdx = (mruCycleIdx + 1) % mruSnapshot.size();
        const auto targetNorm = mruSnapshot[mruCycleIdx].lexically_normal();
        for (size_t i = 0; i < openTabs.size(); ++i) {
            if (openTabs[i].path.lexically_normal() == targetNorm) {
                switchToTab(i, false);
                return;
            }
        }
    }

    void openEditor(const std::filesystem::path& path) {
        const std::filesystem::path norm = path.lexically_normal();
        for (size_t i = 0; i < openTabs.size(); ++i) {
            if (openTabs[i].path.lexically_normal() == norm) {
                switchToTab(i);
                return;
            }
        }

        saveActiveTabState();

        OpenTab newTab;
        newTab.path = norm;
        std::error_code ec;
        if (std::filesystem::exists(norm, ec)) {
            std::ifstream in(norm, std::ios::binary | std::ios::ate);
            if (in) {
                const auto size = in.tellg();
                in.seekg(0, std::ios::beg);
                newTab.text.resize(static_cast<size_t>(size));
                if (!newTab.text.empty()) {
                    in.read(newTab.text.data(), size);
                }
            } else {
                newTab.statusNote = " [Read error]";
            }
        } else {
            newTab.statusNote = " [New file]";
        }

        openTabs.push_back(std::move(newTab));
        loadTabIntoEditor(static_cast<int>(openTabs.size()) - 1);
    }

    void saveEditorFile() {
        std::error_code ec;
        if (editorFilePath.has_parent_path()) {
            std::filesystem::create_directories(editorFilePath.parent_path(), ec);
        }
        std::ofstream out(editorFilePath, std::ios::binary | std::ios::trunc);
        if (out) {
            const std::string text = editorBox.getText();
            out.write(text.data(), static_cast<std::streamsize>(text.size()));
            editorBox.setModified(false);
            editorStatusNote = " [Saved]";
            if (activeTabIndex >= 0 && activeTabIndex < static_cast<int>(openTabs.size())) {
                openTabs[static_cast<size_t>(activeTabIndex)].modified = false;
                openTabs[static_cast<size_t>(activeTabIndex)].statusNote = editorStatusNote;
            }
            refreshTabBar();
            if (explorerOpen) explorer.refresh();
        } else {
            editorStatusNote = " [Save failed!]";
        }
    }

    void exitEditor() {
        if (activeTabIndex >= 0 && activeTabIndex < static_cast<int>(openTabs.size())) {
            closeTab(static_cast<size_t>(activeTabIndex));
            return;
        }
        editorOpen = false;
        findOpen = false;
        replaceOpen = false;
        searchMatches.clear();
        currentMatchIdx = -1;
        editorBox.clearSearchMatches();
        editorBox.setFocused(false);
        findBox.setFocused(false);
        replaceBox.setFocused(false);
        explorer.clearSelection();
        if (terminalOpen) {
            consoleBox.setFocused(true);
            printPrompt();
        }
        updateLayout();
    }

    static char32_t toLowerU32(char32_t c) {
        if (c >= U'A' && c <= U'Z') return c + (U'a' - U'A');
        if (c >= 0x0410 && c <= 0x042F) return c + 0x20;
        if (c == 0x0401) return 0x0451;
        return c;
    }

    static bool isWordCharU32(char32_t c) {
        return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') ||
               (c >= U'0' && c <= U'9') || c == U'_' || (c >= 0x0400 && c <= 0x04FF);
    }

    void runSearch() {
        searchMatches.clear();
        currentMatchIdx = -1;
        const std::u32string query = TextEncoding::utf8ToUtf32(findBox.getText());
        if (query.empty()) {
            editorBox.clearSearchMatches();
            return;
        }

        const auto& lines = editorBox.getLinesU32();
        if (searchRegex) {
            FastRegex rx;
            if (rx.compile(query, searchCaseSensitive)) {
                for (size_t r = 0; r < lines.size(); ++r) {
                    const auto matches = rx.findAll(lines[r]);
                    for (const auto& m : matches) {
                        if (m.end > m.start) {
                            if (searchWholeWord) {
                                const bool leftOk = (m.start == 0) || !isWordCharU32(lines[r][m.start - 1]);
                                const bool rightOk = (m.end >= lines[r].size()) || !isWordCharU32(lines[r][m.end]);
                                if (!leftOk || !rightOk) continue;
                            }
                            searchMatches.push_back({ r, m.start, m.end });
                        }
                    }
                }
            }
        } else {
            for (size_t r = 0; r < lines.size(); ++r) {
                const auto& line = lines[r];
                if (line.size() < query.size()) continue;
                for (size_t c = 0; c + query.size() <= line.size(); ) {
                    bool ok = true;
                    for (size_t k = 0; k < query.size(); ++k) {
                        const char32_t a = searchCaseSensitive ? line[c + k] : toLowerU32(line[c + k]);
                        const char32_t b = searchCaseSensitive ? query[k] : toLowerU32(query[k]);
                        if (a != b) { ok = false; break; }
                    }
                    if (ok && searchWholeWord) {
                        const bool leftOk = (c == 0) || !isWordCharU32(line[c - 1]);
                        const bool rightOk = (c + query.size() >= line.size()) || !isWordCharU32(line[c + query.size()]);
                        if (!leftOk || !rightOk) ok = false;
                    }
                    if (ok) {
                        searchMatches.push_back({ r, c, c + query.size() });
                        c += query.size();
                    } else {
                        ++c;
                    }
                }
            }
        }

        if (!searchMatches.empty()) {
            currentMatchIdx = 0;
        }
        editorBox.setSearchMatches(searchMatches, currentMatchIdx);
    }

    void jumpToMatch(int delta) {
        if (searchMatches.empty()) return;
        const int count = static_cast<int>(searchMatches.size());
        if (currentMatchIdx < 0) currentMatchIdx = 0;
        else currentMatchIdx = (currentMatchIdx + delta + count) % count;
        editorBox.scrollToMatch(currentMatchIdx, fontAtlas);
    }

    void replaceCurrentMatch(double now) {
        if (searchMatches.empty()) return;
        if (currentMatchIdx < 0 || currentMatchIdx >= static_cast<int>(searchMatches.size())) {
            currentMatchIdx = 0;
        }
        const SearchMatch m = searchMatches[static_cast<size_t>(currentMatchIdx)];
        const std::u32string repl = TextEncoding::utf8ToUtf32(replaceBox.getText());
        editorBox.replaceMatch(m, repl, now);
        runSearch();
        if (!searchMatches.empty()) {
            currentMatchIdx = std::min(currentMatchIdx, static_cast<int>(searchMatches.size()) - 1);
            editorBox.scrollToMatch(currentMatchIdx, fontAtlas);
        }
    }

    void replaceAllMatches(double now) {
        if (searchMatches.empty()) return;
        const std::u32string repl = TextEncoding::utf8ToUtf32(replaceBox.getText());
        editorBox.replaceAllMatches(searchMatches, repl, now);
        runSearch();
    }

    void openFindBar(bool withReplace) {
        findOpen = true;
        if (withReplace) replaceOpen = true;
        editorBox.setFocused(false);
        consoleBox.setFocused(false);
        if (withReplace && !findBox.getText().empty()) {
            findBox.setFocused(false);
            replaceBox.setFocused(true);
        } else {
            findBox.setFocused(true);
            replaceBox.setFocused(false);
        }
        updateLayout();
        runSearch();
    }

    void closeFindBar() {
        findOpen = false;
        replaceOpen = false;
        searchMatches.clear();
        currentMatchIdx = -1;
        editorBox.clearSearchMatches();
        findBox.setFocused(false);
        replaceBox.setFocused(false);
        if (editorOpen) editorBox.setFocused(true);
        updateLayout();
    }
};

void renderSidebar(const AppState& state, UIRenderer& renderer) {
    const float h = static_cast<float>(state.windowHeight);
    renderer.drawRect(0.0f, 0.0f, kSidebarWidth, h, hexColor(0x200517));
    renderer.drawRect(kSidebarWidth - 1.0f, 0.0f, 1.0f, h, hexColor(0x52183F));

    auto drawIconButton = [&](float bx, float by, float bw, float bh, bool active, const char* asciiIcon) {
        const bool hovered = AppState::pointInRect(state.mouseX, state.mouseY, bx, by, bw, bh);
        const glm::vec4 bg = active ? hexColor(0x4A1438) : (hovered ? hexColor(0x380D29) : hexColor(0x2A081E));
        const glm::vec4 border = active ? hexColor(0xFF79C6) : hexColor(0x5A1C45);
        const glm::vec4 fg = active ? hexColor(0xFFFFFF) : hexColor(0xD8BFD0);

        renderer.drawRect(bx, by, bw, bh, bg);
        renderer.drawRectOutline(bx, by, bw, bh, 1.0f, border);

        const std::u32string u32 = TextEncoding::utf8ToUtf32(asciiIcon);
        const float textW = static_cast<float>(u32.size()) * state.fontAtlas.charAdvance();
        const float tx = std::round(bx + (bw - textW) * 0.5f);
        const float ty = std::round(by + (bh - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent());
        renderer.drawText(u32, tx, ty, fg);
    };

    float ex = 0, ey = 0, ew = 0, eh = 0;
    state.explorerButtonBounds(ex, ey, ew, eh);
    drawIconButton(ex, ey, ew, eh, state.explorerOpen, "[/]");

    float tx = 0, ty = 0, tw = 0, th = 0;
    state.terminalButtonBounds(tx, ty, tw, th);
    drawIconButton(tx, ty, tw, th, state.terminalOpen, ">_");
}

void renderAsciiLogo(const AppState& state, UIRenderer& renderer) {
    float cx = 0, cy = 0, cw = 0, ch = 0;
    state.centerBounds(cx, cy, cw, ch);

    renderer.drawRect(cx, cy, cw, ch, hexColor(0x2E0922));

    static constexpr std::array<const char*, 5> kLogoLines = {
        R"( __  __    _    ____ ____   ___  )",
        R"(|  \/  |  / \  / ___|  _ \ / _ \ )",
        R"(| |\/| | / _ \| |   | |_) | | | |)",
        R"(| |  | |/ ___ \ |___|  _ <| |_| |)",
        R"(|_|  |_/_/   \_\____|_| \_\\___/ )"
    };

    const float charW = state.fontAtlas.charAdvance();
    const float lineH = state.fontAtlas.lineHeight();
    const float logoW = 33.0f * charW;
    const float logoH = static_cast<float>(kLogoLines.size()) * lineH;

    const float startX = std::round(cx + (cw - logoW) * 0.5f);
    const float startY = std::round(cy + (ch - logoH) * 0.5f);
    const glm::vec4 darkYellow = hexColor(0xC89B2B);

    renderer.setScissor(
        static_cast<int32_t>(cx),
        static_cast<int32_t>(cy),
        static_cast<uint32_t>(cw),
        static_cast<uint32_t>(ch)
    );

    for (size_t i = 0; i < kLogoLines.size(); ++i) {
        const float baselineY = startY + static_cast<float>(i) * lineH + state.fontAtlas.ascent();
        renderer.drawText(TextEncoding::utf8ToUtf32(kLogoLines[i]), startX, baselineY, darkYellow);
    }

    renderer.resetScissor();
}

void renderEditorStatusBar(const AppState& state, UIRenderer& renderer) {
    float cx = 0, cy = 0, cw = 0, ch = 0;
    state.centerBounds(cx, cy, cw, ch);

    const float sbH = state.statusBarHeight();
    const float x = cx;
    const float w = cw;
    const float y = cy + ch - sbH;

    renderer.drawRect(x, y, w, sbH, hexColor(0x1E0516));
    renderer.drawRectOutline(x, y, w, sbH, 1.0f, hexColor(0x52183F));

    std::string leftText = "FILE: " + TextEncoding::pathToUtf8(state.editorFilePath);
    if (state.editorBox.isModified()) {
        leftText += " *";
    }
    leftText += state.editorStatusNote;

    const std::string rightText = "Ctrl+S: Save  |  Ctrl+X: Exit";
    const float baselineY = std::round(y + 7.0f + state.fontAtlas.ascent());

    renderer.setScissor(static_cast<int32_t>(x + 8.0f), static_cast<int32_t>(y),
                        static_cast<uint32_t>(std::max(0.0f, w - 16.0f)), static_cast<uint32_t>(sbH));
    renderer.drawText(TextEncoding::utf8ToUtf32(leftText), x + 12.0f, baselineY, hexColor(0x8BE9FD));

    const float rightW = static_cast<float>(rightText.size()) * state.fontAtlas.charAdvance();
    const float rightX = std::round(std::max(x + 12.0f, x + w - 12.0f - rightW));
    renderer.drawText(TextEncoding::utf8ToUtf32(rightText), rightX, baselineY, hexColor(0xF1FA8C));
    renderer.resetScissor();
}

void renderFindBar(const AppState& state, UIRenderer& renderer, double now) {
    if (!state.editorOpen || !state.findOpen) return;
    float cx = 0, cy = 0, cw = 0, ch = 0;
    state.centerBounds(cx, cy, cw, ch);
    const float sbH = state.statusBarHeight();
    const float fbH = state.findBarTotalHeight();
    const float barY = cy + ch - sbH - fbH;

    renderer.drawRect(cx, barY, cw, fbH, hexColor(0x23071A));
    renderer.drawRectOutline(cx, barY, cw, fbH, 1.0f, hexColor(0x52183F));

    const auto btns = state.getFindBarButtons();
    float findPromptX = cx + 6.0f;
    float repPromptX = cx + 6.0f;
    for (const auto& b : btns) {
        const bool hovered = AppState::pointInRect(state.mouseX, state.mouseY, b.x, b.y, b.w, b.h);
        const glm::vec4 bg = b.active ? hexColor(0x5A1A48) : (hovered ? hexColor(0x3D102E) : hexColor(0x23071A));
        const glm::vec4 fg = b.active ? hexColor(0xFFFFFF) : hexColor(0xD8BFD0);

        renderer.drawRect(b.x, b.y, b.w, b.h, bg);

        const std::u32string u32 = TextEncoding::utf8ToUtf32(b.label);
        const float tw = static_cast<float>(u32.size()) * state.fontAtlas.charAdvance();
        const float tx = std::round(b.x + (b.w - tw) * 0.5f);
        const float ty = std::round(b.y + (b.h - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent());
        renderer.drawText(u32, tx, ty, fg);

        if (b.id <= 5) findPromptX = b.x + b.w + 8.0f;
        else repPromptX = b.x + b.w + 8.0f;
    }

    const glm::vec4 orangePrompt = hexColor(0xFFB86C);
    const float rh = state.findRowHeight();
    const float findPromptY = std::round(barY + 2.0f + ((rh - 4.0f) - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent());
    renderer.drawChar(U'>', findPromptX, findPromptY, orangePrompt);

    state.findBox.render(renderer, now);

    // Match counter e.g. "1/12"
    std::string countStr = "0/0";
    if (!state.searchMatches.empty()) {
        const int idx = (state.currentMatchIdx >= 0) ? (state.currentMatchIdx + 1) : 0;
        countStr = std::to_string(idx) + "/" + std::to_string(state.searchMatches.size());
    }
    const float countW = static_cast<float>(countStr.size()) * state.fontAtlas.charAdvance();
    const float countX = std::round(cx + cw - countW - 8.0f);
    renderer.drawText(TextEncoding::utf8ToUtf32(countStr), countX, findPromptY, hexColor(0xF1FA8C));

    if (state.replaceOpen) {
        const float repPromptY = std::round(barY + rh + 4.0f + ((rh - 4.0f) - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent());
        renderer.drawChar(U'>', repPromptX, repPromptY, orangePrompt);
        state.replaceBox.render(renderer, now);
    }
}

void renderResizeHandles(const AppState& state, UIRenderer& renderer) {
    if (state.explorerOpen && (state.hoverExplorerEdge || state.resizingExplorer)) {
        float ex = 0, ey = 0, ew = 0, eh = 0;
        state.explorerBounds(ex, ey, ew, eh);
        renderer.drawRect(ex + ew - 1.0f, ey, 2.0f, eh, hexColor(0xFF79C6));
    }
    if (state.terminalOpen && (state.hoverTerminalEdge || state.resizingTerminal)) {
        float tx = 0, ty = 0, tw = 0, th = 0;
        state.terminalBounds(tx, ty, tw, th);
        renderer.drawRect(tx, ty - 1.0f, tw, 2.0f, hexColor(0xFF79C6));
    }
}

} // namespace

int main() {
    try {
        if (!glfwInit()) {
            throw std::runtime_error("Failed to initialize GLFW");
        }

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

        GLFWwindow* window = glfwCreateWindow(kInitialWidth, kInitialHeight, "Macro", nullptr, nullptr);
        if (!window) {
            glfwTerminate();
            throw std::runtime_error("Failed to create GLFW window");
        }

        AppState state;
        state.hResizeCursor = glfwCreateStandardCursor(GLFW_HRESIZE_CURSOR);
        state.vResizeCursor = glfwCreateStandardCursor(GLFW_VRESIZE_CURSOR);

        if (!state.fontAtlas.loadFromFile("fonts/JetBrainsMono-Regular.ttf", 22.0f)) {
            glfwDestroyWindow(window);
            glfwTerminate();
            throw std::runtime_error("Failed to load fonts/JetBrainsMono-Regular.ttf");
        }

        state.engine.init(window, state.fontAtlas);
        state.updateLayout();

        state.consoleBox.setConsoleMode(true);
        state.consoleBox.setFocused(false);
        state.editorBox.setConsoleMode(false);
        state.editorBox.setFocused(false);
        state.findBox.setSingleLineMode(true);
        state.findBox.setBackgroundColor(hexColor(0x23071A));
        state.findBox.setFocused(false);
        state.replaceBox.setSingleLineMode(true);
        state.replaceBox.setBackgroundColor(hexColor(0x23071A));
        state.replaceBox.setFocused(false);
        state.languageRegistry.registerLanguage(std::make_shared<CppLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<PythonLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<JsLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<HtmlLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<CssLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<JsonLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<ConfigLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<MarkdownLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<ShaderLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<ShellLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<SqlLanguageSupport>());
        state.languageRegistry.registerLanguage(std::make_shared<AsmLanguageSupport>());

        state.explorer.setRootPath(state.terminal.cwd());
        state.explorer.setCallbacks(
            [&state](const std::filesystem::path& filePath) {
                state.openEditor(filePath);
                state.editorBox.setFocused(false);
                state.explorer.setFocused(true);
            },
            [&state](const std::filesystem::path& oldPath, const std::filesystem::path& newPath) {
                const auto normOld = oldPath.lexically_normal();
                const auto normNew = newPath.lexically_normal();
                for (auto& t : state.openTabs) {
                    if (t.path.lexically_normal() == normOld) {
                        t.path = normNew;
                    }
                }
                if (state.editorFilePath.lexically_normal() == normOld) {
                    state.editorFilePath = normNew;
                }
                state.touchMru(normNew);
                state.removeFromMru(normOld);
                state.refreshTabBar();
            },
            [&state](const std::filesystem::path& deletedPath) {
                const auto normDel = deletedPath.lexically_normal();
                for (size_t i = 0; i < state.openTabs.size(); ++i) {
                    if (state.openTabs[i].path.lexically_normal() == normDel) {
                        state.closeTab(i);
                        break;
                    }
                }
            }
        );

        state.tabBar.setCallbacks(
            [&state](size_t idx) { state.switchToTab(idx); },
            [&state](size_t idx) { state.closeTab(idx); },
            [&state](size_t fromIdx, size_t toIdx) {
                if (fromIdx >= state.openTabs.size() || toIdx >= state.openTabs.size() || fromIdx == toIdx) return;
                OpenTab moved = std::move(state.openTabs[fromIdx]);
                state.openTabs.erase(state.openTabs.begin() + static_cast<ptrdiff_t>(fromIdx));
                state.openTabs.insert(state.openTabs.begin() + static_cast<ptrdiff_t>(toIdx), std::move(moved));
                if (state.activeTabIndex == static_cast<int>(fromIdx)) {
                    state.activeTabIndex = static_cast<int>(toIdx);
                } else if (fromIdx < static_cast<size_t>(state.activeTabIndex) && toIdx >= static_cast<size_t>(state.activeTabIndex)) {
                    --state.activeTabIndex;
                } else if (fromIdx > static_cast<size_t>(state.activeTabIndex) && toIdx <= static_cast<size_t>(state.activeTabIndex)) {
                    ++state.activeTabIndex;
                }
                state.refreshTabBar();
            }
        );

        state.consoleBox.setOnSubmit([&state, window](const std::string& cmd) {
            if (cmd == "exit" || cmd == "EXIT") {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
                return;
            }
            const auto action = state.terminal.executeCommand(cmd);
            if (action == TerminalSession::ActionResult::ClearScreen) {
                state.consoleBox.clear();
                state.printPrompt();
                return;
            }
            if (action == TerminalSession::ActionResult::OpenEditor) {
                state.openEditor(state.terminal.pendingEditorFile());
                return;
            }
            if (state.terminal.isRunning()) {
                state.consoleBox.setInputLocked(true);
            } else {
                std::vector<ColoredSegment> segs;
                bool finished = false;
                state.terminal.pollOutput(segs, finished);
                for (const auto& s : segs) {
                    state.consoleBox.appendColoredText(s.text, s.color, &state.fontAtlas);
                }
                if (state.explorerOpen) {
                    state.explorer.setRootPath(state.terminal.cwd());
                    state.explorer.refresh();
                }
                state.printPrompt();
            }
        });

        state.consoleBox.setOnHotkey([&state](int key, int mods) -> bool {
            if ((mods & GLFW_MOD_CONTROL) && key == GLFW_KEY_C && state.terminal.isRunning()) {
                state.terminal.terminateRunning();
                return true;
            }
            return false;
        });

        state.editorBox.setOnChange([&state]() {
            state.refreshTabBar();
            if (state.findOpen) state.runSearch();
        });

        state.findBox.setOnChange([&state]() {
            state.runSearch();
        });

        state.findBox.setOnSubmit([&state, window](const std::string&) {
            const bool shift = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                                glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
            state.jumpToMatch(shift ? -1 : 1);
        });

        state.replaceBox.setOnSubmit([&state, window](const std::string&) {
            const bool ctrl = (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                               glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS);
            const bool alt = (glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
                              glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS);
            if (ctrl && alt) {
                state.replaceAllMatches(glfwGetTime());
            } else {
                state.replaceCurrentMatch(glfwGetTime());
            }
        });

        auto editorGlobalHotkeys = [&state](int key, int mods) -> bool {
            if (mods & GLFW_MOD_CONTROL) {
                if (key == GLFW_KEY_S) { state.saveEditorFile(); return true; }
                if (key == GLFW_KEY_X) { state.exitEditor(); return true; }
                if (key == GLFW_KEY_F) { state.openFindBar(false); return true; }
                if (key == GLFW_KEY_H) { state.openFindBar(true); return true; }
            }
            return false;
        };

        state.editorBox.setOnHotkey(editorGlobalHotkeys);

        state.findBox.setOnHotkey([&state, editorGlobalHotkeys](int key, int mods) -> bool {
            if (key == GLFW_KEY_ESCAPE) { state.closeFindBar(); return true; }
            if (key == GLFW_KEY_TAB && state.replaceOpen) {
                state.findBox.setFocused(false);
                state.replaceBox.setFocused(true);
                return true;
            }
            return editorGlobalHotkeys(key, mods);
        });

        state.replaceBox.setOnHotkey([&state, editorGlobalHotkeys](int key, int mods) -> bool {
            if (key == GLFW_KEY_ESCAPE) { state.closeFindBar(); return true; }
            if (key == GLFW_KEY_TAB) {
                state.replaceBox.setFocused(false);
                state.findBox.setFocused(true);
                return true;
            }
            if ((key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) &&
                (mods & GLFW_MOD_CONTROL) && (mods & GLFW_MOD_ALT)) {
                state.replaceAllMatches(glfwGetTime());
                return true;
            }
            if ((mods & GLFW_MOD_CONTROL) && key == GLFW_KEY_X && !state.replaceBox.isFocused()) {
                return false;
            }
            if ((mods & GLFW_MOD_CONTROL) && (key == GLFW_KEY_F || key == GLFW_KEY_H || key == GLFW_KEY_S)) {
                return editorGlobalHotkeys(key, mods);
            }
            return false;
        });

        state.printPrompt();

        glfwSetWindowUserPointer(window, &state);

        glfwSetWindowFocusCallback(window, [](GLFWwindow* win, int focused) {
            if (focused == GLFW_TRUE) {
                auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
                if (s->explorerOpen && !s->explorer.isInlineEditing()) {
                    s->explorer.refresh();
                }
            }
        });

        glfwSetFramebufferSizeCallback(window, [](GLFWwindow* win, int w, int h) {
            auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
            if (w > 0 && h > 0) {
                s->windowWidth = w;
                s->windowHeight = h;
                s->updateLayout();
            }
            s->engine.notifyResized();
        });

        glfwSetMouseButtonCallback(window, [](GLFWwindow* win, int button, int action, int /*mods*/) {
            auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
            double mx = 0.0, my = 0.0;
            glfwGetCursorPos(win, &mx, &my);
            const double now = glfwGetTime();

            if (s->explorerOpen && (s->explorer.isMenuOpen() || s->explorer.isInlineEditing())) {
                if (s->explorer.onMouseButton(win, button, action, mx, my, s->fontAtlas, now)) {
                    return;
                }
            }

            if ((button == GLFW_MOUSE_BUTTON_LEFT || button == GLFW_MOUSE_BUTTON_RIGHT) && action == GLFW_PRESS) {
                if (button == GLFW_MOUSE_BUTTON_LEFT) {
                    if (s->hitTestExplorerEdge(mx, my)) {
                        s->resizingExplorer = true;
                        return;
                    }
                    if (s->hitTestTerminalEdge(mx, my)) {
                        s->resizingTerminal = true;
                        return;
                    }

                    float bx = 0, by = 0, bw = 0, bh = 0;
                    s->explorerButtonBounds(bx, by, bw, bh);
                    if (AppState::pointInRect(mx, my, bx, by, bw, bh)) {
                        s->explorer.setFocused(false);
                        s->toggleExplorer();
                        return;
                    }
                    s->terminalButtonBounds(bx, by, bw, bh);
                    if (AppState::pointInRect(mx, my, bx, by, bw, bh)) {
                        s->explorer.setFocused(false);
                        s->toggleTerminal();
                        return;
                    }
                }

                if (s->explorerOpen && s->explorer.hitTest(mx, my)) {
                    s->consoleBox.setFocused(false);
                    s->editorBox.setFocused(false);
                    s->findBox.setFocused(false);
                    s->replaceBox.setFocused(false);
                    if (s->explorer.onMouseButton(win, button, action, mx, my, s->fontAtlas, now)) {
                        return;
                    }
                }

                if (button == GLFW_MOUSE_BUTTON_RIGHT) return;
                s->explorer.setFocused(false);

                if (s->tabBar.onMouseButton(button, action, mx, my)) {
                    return;
                }
                if (s->terminalOpen && s->consoleBox.hitTest(mx, my)) {
                    s->consoleBox.setFocused(true);
                    s->editorBox.setFocused(false);
                    s->consoleBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                    return;
                }
                if (s->editorOpen && s->findOpen) {
                    for (const auto& b : s->getFindBarButtons()) {
                        if (AppState::pointInRect(mx, my, b.x, b.y, b.w, b.h)) {
                            if (b.id == 0) s->jumpToMatch(-1);
                            else if (b.id == 1) s->jumpToMatch(1);
                            else if (b.id == 2) { s->searchCaseSensitive = !s->searchCaseSensitive; s->runSearch(); }
                            else if (b.id == 3) { s->searchWholeWord = !s->searchWholeWord; s->runSearch(); }
                            else if (b.id == 4) { s->searchRegex = !s->searchRegex; s->runSearch(); }
                            else if (b.id == 5) s->closeFindBar();
                            else if (b.id == 6) s->replaceCurrentMatch(now);
                            else if (b.id == 7) s->replaceAllMatches(now);
                            return;
                        }
                    }
                    if (s->findBox.hitTest(mx, my)) {
                        s->findBox.setFocused(true);
                        s->replaceBox.setFocused(false);
                        s->editorBox.setFocused(false);
                        s->consoleBox.setFocused(false);
                        s->findBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                        return;
                    }
                    if (s->replaceOpen && s->replaceBox.hitTest(mx, my)) {
                        s->replaceBox.setFocused(true);
                        s->findBox.setFocused(false);
                        s->editorBox.setFocused(false);
                        s->consoleBox.setFocused(false);
                        s->replaceBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                        return;
                    }
                }
                if (s->editorOpen && s->editorBox.hitTest(mx, my)) {
                    s->editorBox.setFocused(true);
                    s->findBox.setFocused(false);
                    s->replaceBox.setFocused(false);
                    s->consoleBox.setFocused(false);
                    s->editorBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                    return;
                }
            } else if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
                s->resizingExplorer = false;
                s->resizingTerminal = false;
                s->tabBar.onMouseButton(button, action, mx, my);
                if (s->explorerOpen) s->explorer.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                if (s->terminalOpen) s->consoleBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                if (s->editorOpen) {
                    s->editorBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                    if (s->findOpen) s->findBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                    if (s->replaceOpen) s->replaceBox.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                }
            }
        });

        glfwSetCursorPosCallback(window, [](GLFWwindow* win, double mx, double my) {
            auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
            s->mouseX = mx;
            s->mouseY = my;

            if (s->resizingExplorer) {
                s->explorerWidth = static_cast<float>(mx) - kSidebarWidth;
                s->updateLayout();
                glfwSetCursor(win, s->hResizeCursor);
                return;
            }
            if (s->resizingTerminal) {
                s->terminalHeight = static_cast<float>(s->windowHeight) - static_cast<float>(my);
                s->updateLayout();
                glfwSetCursor(win, s->vResizeCursor);
                return;
            }

            if (s->explorerOpen && s->explorer.isMenuOpen()) {
                s->hoverExplorerEdge = false;
                s->hoverTerminalEdge = false;
                glfwSetCursor(win, nullptr);
                s->explorer.onMouseMove(mx, my, s->fontAtlas, glfwGetTime());
                return;
            }

            s->hoverExplorerEdge = s->hitTestExplorerEdge(mx, my);
            s->hoverTerminalEdge = !s->hoverExplorerEdge && s->hitTestTerminalEdge(mx, my);
            if (s->hoverExplorerEdge) {
                glfwSetCursor(win, s->hResizeCursor);
            } else if (s->hoverTerminalEdge) {
                glfwSetCursor(win, s->vResizeCursor);
            } else {
                glfwSetCursor(win, nullptr);
            }

            const double now = glfwGetTime();
            s->tabBar.onMouseMove(mx, my);
            if (s->explorerOpen) s->explorer.onMouseMove(mx, my, s->fontAtlas, now);
            if (s->terminalOpen) s->consoleBox.onMouseMove(mx, my, s->fontAtlas, now);
            if (s->editorOpen) {
                s->editorBox.onMouseMove(mx, my, s->fontAtlas, now);
                if (s->findOpen) s->findBox.onMouseMove(mx, my, s->fontAtlas, now);
                if (s->replaceOpen) s->replaceBox.onMouseMove(mx, my, s->fontAtlas, now);
            }
        });

        glfwSetScrollCallback(window, [](GLFWwindow* win, double xoffset, double yoffset) {
            auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
            if (s->tabBar.hitTest(s->mouseX, s->mouseY)) {
                s->tabBar.onScroll(xoffset, yoffset, s->fontAtlas);
            } else if (s->explorerOpen && s->explorer.hitTest(s->mouseX, s->mouseY)) {
                s->explorer.onScroll(yoffset, s->fontAtlas);
            } else if (s->terminalOpen && s->consoleBox.hitTest(s->mouseX, s->mouseY)) {
                s->consoleBox.onScroll(win, xoffset, yoffset, s->fontAtlas);
            } else if (s->editorOpen && s->editorBox.hitTest(s->mouseX, s->mouseY)) {
                s->editorBox.onScroll(win, xoffset, yoffset, s->fontAtlas);
            }
        });

        glfwSetKeyCallback(window, [](GLFWwindow* win, int key, int /*scancode*/, int action, int mods) {
            auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
            const double now = glfwGetTime();

            if ((key == GLFW_KEY_LEFT_ALT || key == GLFW_KEY_RIGHT_ALT) && action == GLFW_RELEASE) {
                if (s->mruCycling) {
                    s->mruCycling = false;
                    if (s->activeTabIndex >= 0 && s->activeTabIndex < static_cast<int>(s->openTabs.size())) {
                        s->touchMru(s->openTabs[static_cast<size_t>(s->activeTabIndex)].path);
                    }
                }
                return;
            }

            if ((action == GLFW_PRESS || action == GLFW_REPEAT) && !s->openTabs.empty()) {
                const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
                const bool shift = (mods & GLFW_MOD_SHIFT) != 0;
                const bool alt = (mods & GLFW_MOD_ALT) != 0;

                if (alt && !ctrl && key == GLFW_KEY_TAB) {
                    s->stepMruTab();
                    return;
                }
                if (ctrl && !alt && key == GLFW_KEY_TAB) {
                    const int n = static_cast<int>(s->openTabs.size());
                    const int next = shift ? ((s->activeTabIndex - 1 + n) % n) : ((s->activeTabIndex + 1) % n);
                    s->switchToTab(static_cast<size_t>(next));
                    return;
                }
                if (action == GLFW_PRESS && ctrl && shift && key == GLFW_KEY_S) {
                    s->saveAllTabs();
                    return;
                }
                if (action == GLFW_PRESS && ctrl && shift && key == GLFW_KEY_W) {
                    s->closeAllTabs(true);
                    return;
                }
                if (action == GLFW_PRESS && ctrl && shift && key == GLFW_KEY_X) {
                    s->closeAllTabs(false);
                    return;
                }
                if (action == GLFW_PRESS && ctrl && !shift && key == GLFW_KEY_W) {
                    s->saveAndCloseActiveTab();
                    return;
                }
            }

            if (s->explorerOpen && s->explorer.isFocused()) {
                s->explorer.onKey(win, key, action, mods, s->fontAtlas, now);
            } else if (s->terminalOpen && s->consoleBox.isFocused()) {
                s->consoleBox.onKey(win, key, action, mods, s->fontAtlas, now);
            } else if (s->editorOpen && s->findOpen && s->findBox.isFocused()) {
                s->findBox.onKey(win, key, action, mods, s->fontAtlas, now);
            } else if (s->editorOpen && s->replaceOpen && s->replaceBox.isFocused()) {
                s->replaceBox.onKey(win, key, action, mods, s->fontAtlas, now);
            } else if (s->editorOpen && s->editorBox.isFocused()) {
                s->editorBox.onKey(win, key, action, mods, s->fontAtlas, now);
            }
        });

        glfwSetCharCallback(window, [](GLFWwindow* win, unsigned int codepoint) {
            auto* s = static_cast<AppState*>(glfwGetWindowUserPointer(win));
            const double now = glfwGetTime();
            if (s->explorerOpen && s->explorer.isFocused()) {
                s->explorer.onChar(codepoint, s->fontAtlas, now);
            } else if (s->terminalOpen && s->consoleBox.isFocused()) {
                s->consoleBox.onChar(codepoint, s->fontAtlas, now);
            } else if (s->editorOpen && s->findOpen && s->findBox.isFocused()) {
                s->findBox.onChar(codepoint, s->fontAtlas, now);
            } else if (s->editorOpen && s->replaceOpen && s->replaceBox.isFocused()) {
                s->replaceBox.onChar(codepoint, s->fontAtlas, now);
            } else if (s->editorOpen && s->editorBox.isFocused()) {
                s->editorBox.onChar(codepoint, s->fontAtlas, now);
            }
        });

        UIRenderer renderer(state.fontAtlas);
        const glm::vec4 windowClearColor = hexColor(0x2E0922);
        double lastTime = glfwGetTime();

        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            const double now = glfwGetTime();
            const float dt = static_cast<float>(std::clamp(now - lastTime, 0.0, 0.05));
            lastTime = now;

            state.tabBar.updateDragScroll(dt);
            if (state.explorerOpen) {
                state.explorer.updateDragScroll(dt, state.fontAtlas);
            }

            std::vector<ColoredSegment> segs;
            bool justFinished = false;
            if (state.terminal.pollOutput(segs, justFinished)) {
                for (const auto& seg : segs) {
                    state.consoleBox.appendColoredText(seg.text, seg.color, &state.fontAtlas);
                }
                if (justFinished) {
                    if (state.explorerOpen) {
                        state.explorer.setRootPath(state.terminal.cwd());
                        state.explorer.refresh();
                    }
                    state.printPrompt();
                }
            }

            renderer.clear();

            if (state.editorOpen) {
                state.editorBox.update(now);
                state.editorBox.render(renderer, now);
                renderFindBar(state, renderer, now);
                renderEditorStatusBar(state, renderer);
            } else {
                renderAsciiLogo(state, renderer);
            }

            state.tabBar.render(renderer);

            if (state.explorerOpen) {
                state.explorer.render(renderer, now);
            }
            if (state.terminalOpen) {
                state.consoleBox.render(renderer, now);
            }
            renderSidebar(state, renderer);
            renderResizeHandles(state, renderer);
            if (state.explorerOpen) {
                state.explorer.renderOverlay(renderer);
            }

            state.engine.renderFrame(renderer, windowClearColor);
        }

        if (state.hResizeCursor) glfwDestroyCursor(state.hResizeCursor);
        if (state.vResizeCursor) glfwDestroyCursor(state.vResizeCursor);
        state.engine.cleanup();
        glfwDestroyWindow(window);
        glfwTerminate();
    } catch (const std::exception& e) {
        std::cerr << "Fatal error: " << e.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
