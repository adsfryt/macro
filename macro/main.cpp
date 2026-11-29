#define STB_TRUETYPE_IMPLEMENTATION

#include "core/FontAtlas.hpp"
#include "core/FileEncoding.hpp"
#include "core/FastRegex.hpp"
#include "core/ProjectConfig.hpp"
#include "core/VulkanUIEngine.hpp"
#include "ui/UIConsoleTextBox.hpp"
#include "ui/UIFileExplorer.hpp"
#include "ui/UIKit.hpp"
#include "ui/UITabBar.hpp"
#include "ui/UIProjectModal.hpp"
#include "ui/UISettingsModal.hpp"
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
#include "languages/ICompletionProvider.hpp"
#include "languages/CppCompletionProvider.hpp"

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
    FileEncoding encoding = FileEncoding::Utf8;
    LineEnding lineEnding = LineEnding::Lf;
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
    UIProjectModal projectModal;
    UISettingsModal settingsModal;
    TerminalSession terminal;
    LanguageRegistry languageRegistry;
    CompletionRegistry completionRegistry;

    AppSettings globalSettings;
    AppSettings projectSettings;
    std::filesystem::path openProjectRoot;
    bool hasOpenProject = false;

    bool projectsMenuOpen = false;
    bool recentProjectsMenuOpen = false;
    bool buildLanguageMenuOpen = false;
    bool buildConfigMenuOpen = false;
    int launchDropdownKind = 0; // 0: none, 1: general scripts, 2: file scripts
    std::vector<ScriptEntry> launchDropdownScripts;

    bool hasActiveOverlay() const {
        return projectModal.isOpen() || settingsModal.isOpen() ||
               projectsMenuOpen || recentProjectsMenuOpen ||
               buildLanguageMenuOpen || buildConfigMenuOpen ||
               launchDropdownKind != 0 || encodingMenuOpen || lineEndingMenuOpen ||
               (explorerOpen && explorer.isMenuOpen());
    }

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
    bool encodingMenuOpen = false;
    bool lineEndingMenuOpen = false;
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

    float creationBarHeight() const {
        return std::round(fontAtlas.lineHeight() + 10.0f);
    }

    float launchBarHeight() const {
        return std::round(fontAtlas.lineHeight() + 10.0f);
    }

    float statusBarHeight() const {
        return std::round(fontAtlas.lineHeight() + 14.0f);
    }

    float tabBarHeight() const {
        return std::round(fontAtlas.lineHeight() + 16.0f);
    }

    const AppSettings& activeSettings() const {
        return hasOpenProject ? projectSettings : globalSettings;
    }

    void projectsButtonBounds(float& x, float& y, float& w, float& h) const {
        x = 8.0f;
        y = 1.0f;
        w = std::round(8.0f * fontAtlas.charAdvance() + 16.0f);
        h = creationBarHeight() - 2.0f;
    }

    void launchButtonBounds(int idx, float& x, float& y, float& w, float& h) const {
        const float winW = static_cast<float>(windowWidth);
        const float charW = fontAtlas.charAdvance();
        const float ly = creationBarHeight() + 1.0f;
        const float lh = launchBarHeight() - 2.0f;
        const float btnW = std::round(4.0f * charW + 10.0f);
        h = lh;
        y = ly;
        w = btnW;
        // idx 0: primary [>], idx 1: general [>>], idx 2: file [f>]
        x = std::round(winW - 8.0f - static_cast<float>(3 - idx) * (btnW + 4.0f) + 4.0f);
    }

    void buildLanguageBounds(float& x, float& y, float& w, float& h) const {
        const float expW = explorerOpen ? clampedExplorerWidth() : 0.0f;
        const float lbX = kSidebarWidth + expW;
        const float charW = fontAtlas.charAdvance();
        x = lbX + 8.0f;
        y = creationBarHeight() + 1.0f;
        w = std::round(6.0f * charW + 16.0f);
        h = launchBarHeight() - 2.0f;
    }

    void buildConfigBounds(float& x, float& y, float& w, float& h) const {
        float lx = 0, ly = 0, lw = 0, lh = 0;
        buildLanguageBounds(lx, ly, lw, lh);
        const float charW = fontAtlas.charAdvance();
        x = std::round(lx + lw + 6.0f);
        y = ly;
        w = std::round(9.0f * charW + 16.0f);
        h = lh;
    }

    void buildButtonBounds(int idx, float& x, float& y, float& w, float& h) const {
        float cx = 0, cy = 0, cw = 0, ch = 0;
        buildConfigBounds(cx, cy, cw, ch);
        const float charW = fontAtlas.charAdvance();
        const float btnW = std::round(4.0f * charW + 10.0f);
        y = cy;
        h = ch;
        w = btnW;
        x = std::round(cx + cw + 6.0f + static_cast<float>(idx) * (btnW + 4.0f));
    }

    void settingsButtonBounds(float& x, float& y, float& w, float& h) const {
        x = kBtnMargin;
        y = creationBarHeight() + 56.0f;
        w = kBtnSize;
        h = kBtnSize;
    }

    struct StatusBtnBounds {
        float x = 0, y = 0, w = 0, h = 0;
        std::string label;
    };

    void getStatusBarButtons(StatusBtnBounds& outLineEndBtn, StatusBtnBounds& outEncBtn) const {
        if (!editorOpen || activeTabIndex < 0 || activeTabIndex >= static_cast<int>(openTabs.size())) return;
        float cx = 0, cy = 0, cw = 0, ch = 0;
        centerBounds(cx, cy, cw, ch);
        const float sbH = statusBarHeight();
        const float y = cy + ch - sbH;
        const float charW = fontAtlas.charAdvance();
        const float rightHintW = 28.0f * charW + 16.0f;

        const auto& tab = openTabs[static_cast<size_t>(activeTabIndex)];
        outEncBtn.label = std::string("[") + FileEncodingUtils::encodingLabel(tab.encoding) + "]";
        outEncBtn.w = std::round(static_cast<float>(outEncBtn.label.size()) * charW + 8.0f);
        outEncBtn.h = sbH - 4.0f;
        outEncBtn.y = y + 2.0f;
        outEncBtn.x = std::round(cx + cw - rightHintW - outEncBtn.w - 6.0f);

        outLineEndBtn.label = std::string("[") + FileEncodingUtils::lineEndingLabel(tab.lineEnding) + "]";
        outLineEndBtn.w = std::round(static_cast<float>(outLineEndBtn.label.size()) * charW + 8.0f);
        outLineEndBtn.h = sbH - 4.0f;
        outLineEndBtn.y = y + 2.0f;
        outLineEndBtn.x = std::round(outEncBtn.x - outLineEndBtn.w - 6.0f);
    }

    void getStatusPopupBounds(bool isEncoding, float& bx, float& by, float& bw, float& bh) const {
        StatusBtnBounds leBtn, encBtn;
        getStatusBarButtons(leBtn, encBtn);
        const auto& anchor = isEncoding ? encBtn : leBtn;
        const float charW = fontAtlas.charAdvance();
        const float rh = fontAtlas.lineHeight() + 4.0f;
        const int count = isEncoding ? 6 : 2;
        bw = std::round((isEncoding ? 15.0f : 10.0f) * charW);
        bh = std::round(static_cast<float>(count) * rh + 16.0f);
        bx = std::round(std::clamp(anchor.x, kSidebarWidth, std::max(kSidebarWidth, static_cast<float>(windowWidth) - bw - 8.0f)));
        by = std::round(anchor.y - bh - 4.0f);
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
        const float topOffset = creationBarHeight() + launchBarHeight() + tabBarHeight();
        outX = kSidebarWidth + expW;
        outY = topOffset;
        outW = std::max(80.0f, w - outX);
        outH = std::max(80.0f, h - topOffset - termH);
    }

    void explorerBounds(float& outX, float& outY, float& outW, float& outH) const {
        const float h = static_cast<float>(windowHeight);
        const float topY = creationBarHeight();
        const float termH = clampedTerminalHeight();
        outX = kSidebarWidth;
        outY = topY;
        outW = clampedExplorerWidth();
        outH = (terminalOpen && firstPanel == FirstPanel::Terminal)
            ? std::max(80.0f, h - topY - termH)
            : std::max(80.0f, h - topY);
    }

    void terminalBounds(float& outX, float& outY, float& outW, float& outH) const {
        const float w = static_cast<float>(windowWidth);
        const float h = static_cast<float>(windowHeight);
        const float expW = clampedExplorerWidth();
        const float termH = std::min(clampedTerminalHeight(), h - creationBarHeight());
        outX = (explorerOpen && firstPanel == FirstPanel::Explorer)
            ? (kSidebarWidth + expW)
            : kSidebarWidth;
        outY = std::max(creationBarHeight(), h - termH);
        outW = std::max(100.0f, w - outX);
        outH = termH;
    }

    void explorerButtonBounds(float& x, float& y, float& w, float& h) const {
        x = kBtnMargin;
        y = creationBarHeight() + 8.0f;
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
        projectModal.updateLayout(windowWidth, windowHeight);
        settingsModal.updateLayout(windowWidth, windowHeight);

        if (explorerOpen) {
            float ex = 0, ey = 0, ew = 0, eh = 0;
            explorerBounds(ex, ey, ew, eh);
            explorer.setBounds(ex, ey, ew, eh);
        }

        if (terminalOpen) {
            float tx = 0, ty = 0, tw = 0, th = 0;
            terminalBounds(tx, ty, tw, th);
            consoleBox.setBounds(tx, ty, tw, th);
            const short cols = static_cast<short>(std::max(20.0f, std::floor((tw - 32.0f) / fontAtlas.charAdvance())));
            const short rows = static_cast<short>(std::max(5.0f, std::floor((th - 32.0f) / fontAtlas.lineHeight())));
            terminal.resizePty(cols, rows);
        }

        float cx = 0.0f, cy = 0.0f, cw = 0.0f, ch = 0.0f;
        centerBounds(cx, cy, cw, ch);
        tabBar.setBounds(cx, creationBarHeight() + launchBarHeight(), cw, tabBarHeight());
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

    void openProjectFolder(const std::filesystem::path& dir) {
        std::error_code ec;
        if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return;
        openProjectRoot = dir;
        hasOpenProject = true;
        projectSettings = ProjectConfig::loadSettings(ProjectConfig::projectSettingsPath(dir));
        ProjectConfig::addRecentProject(globalSettings, dir);
        ProjectConfig::saveSettings(ProjectConfig::globalSettingsPath(), globalSettings);
        terminal.executeCommand("cd \"" + TextEncoding::pathToUtf8(dir) + "\"");
        if (!explorerOpen) {
            toggleExplorer();
        } else {
            explorer.setRootPath(dir);
            explorer.refresh();
        }
    }

    void runCommandInTerminal(const std::string& cmd) {
        if (cmd.empty()) return;
        if (!terminalOpen) toggleTerminal();
        if (terminal.isRunning()) {
            terminal.forceTerminateRunning();
            consoleBox.setProcessRunning(false);
        }

        consoleBox.addToHistory(cmd);
        consoleBox.appendColoredText(cmd + "\n", hexColor(0x50FA7B), &fontAtlas);
        consoleBox.lockCurrentAsProtected();
        const auto action = terminal.executeCommand(cmd);
        if (action == TerminalSession::ActionResult::ClearScreen) {
            consoleBox.clear();
            printPrompt();
        } else if (action == TerminalSession::ActionResult::OpenEditor) {
            openEditor(terminal.pendingEditorFile());
        } else if (terminal.isRunning()) {
            consoleBox.setProcessRunning(true);
        } else {
            std::vector<ColoredSegment> segs;
            bool finished = false;
            terminal.pollOutput(segs, finished);
            for (const auto& seg : segs) {
                consoleBox.appendColoredText(seg.text, seg.color, &fontAtlas);
            }
            printPrompt();
        }
    }

    void runScript(const ScriptEntry& s) {
        const std::filesystem::path fileP = editorOpen ? editorFilePath : std::filesystem::path{};
        const std::filesystem::path projP = hasOpenProject ? openProjectRoot : terminal.cwd();
        const std::string cmd = ProjectConfig::expandScriptCommand(s, fileP, projP);
        runCommandInTerminal(cmd);
    }

    void runProjectBuild(bool alsoRun) {
        if (!hasOpenProject) return;
        const auto detected = CompilerTools::detectCppCompilers();
        std::string buildCmd, buildRunCmd;
        CompilerTools::buildCppCommands(projectSettings.cppCompiler,
                                        projectSettings.cppCompiler.activeConfig,
                                        openProjectRoot, detected, buildCmd, buildRunCmd);
        runCommandInTerminal(alsoRun ? buildRunCmd : buildCmd);
    }

    std::vector<ScriptEntry> getGeneralScripts() const {
        std::vector<ScriptEntry> out;
        for (const auto& s : activeSettings().scripts) {
            if (s.isGeneral() && !s.command.empty()) out.push_back(s);
        }
        return out;
    }

    std::vector<ScriptEntry> getFileScripts() const {
        std::vector<ScriptEntry> out;
        if (!editorOpen || editorFilePath.empty()) return out;
        for (const auto& s : activeSettings().scripts) {
            if (ProjectConfig::matchesExtension(s, editorFilePath) && !s.command.empty()) {
                out.push_back(s);
            }
        }
        return out;
    }

    const ScriptEntry* getPrimaryScript() const {
        for (const auto& s : activeSettings().scripts) {
            if (s.isGeneral() && s.isPrimary && !s.command.empty()) return &s;
        }
        return nullptr;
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
        consoleBox.setProcessRunning(false);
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
        std::vector<std::filesystem::path> includeDirs = {
            terminal.cwd(),
            std::filesystem::path("C:/Users/Asan/source/repos/commonLib")
        };
        if (hasOpenProject) {
            const auto& cfg = (projectSettings.cppCompiler.activeConfig == BuildConfigType::Release)
                ? projectSettings.cppCompiler.release
                : projectSettings.cppCompiler.debug;
            for (const auto& inc : cfg.includeDirs) {
                if (inc.empty()) continue;
                std::filesystem::path p = TextEncoding::utf8ToPath(inc);
                if (p.is_relative()) p = openProjectRoot / p;
                includeDirs.push_back(p);
            }
        }
        if (lang) {
            lang->setFileContext(tab.path, includeDirs);
        }
        editorBox.setLanguageSupport(lang);

        auto comp = completionRegistry.findForFile(tab.path);
        if (comp) {
            comp->setFileContext(tab.path, includeDirs);
        }
        editorBox.setCompletionProvider(comp);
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
        const std::string encoded = FileEncodingUtils::encodeFileBytes(tab.text, tab.encoding, tab.lineEnding);
        out.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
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
                std::string raw(static_cast<size_t>(size), '\0');
                if (!raw.empty()) {
                    in.read(raw.data(), size);
                }
                const auto decoded = FileEncodingUtils::decodeFileBytes(raw);
                newTab.text = decoded.utf8Text;
                newTab.encoding = decoded.encoding;
                newTab.lineEnding = decoded.lineEnding;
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
        if (activeTabIndex >= 0 && activeTabIndex < static_cast<int>(openTabs.size())) {
            saveActiveTabState();
            OpenTab& tab = openTabs[static_cast<size_t>(activeTabIndex)];
            if (writeTabToDisk(tab)) {
                editorBox.setModified(false);
                editorStatusNote = tab.statusNote;
                refreshTabBar();
                if (explorerOpen) explorer.refresh();
            } else {
                editorStatusNote = " [Save failed!]";
            }
            return;
        }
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
    const float topY = state.creationBarHeight();
    const float h = static_cast<float>(state.windowHeight) - topY;
    renderer.drawRect(0.0f, topY, kSidebarWidth, h, hexColor(0x200517));
    renderer.drawRect(kSidebarWidth - 1.0f, topY, 1.0f, h, hexColor(0x52183F));

    auto drawIconButton = [&](float bx, float by, float bw, float bh, bool active, const char* asciiIcon) {
        const bool hovered = AppState::pointInRect(state.mouseX, state.mouseY, bx, by, bw, bh);
        const glm::vec4 bg = active ? hexColor(0x4A1438) : (hovered ? hexColor(0x380D29) : hexColor(0x2A081E));
        const glm::vec4 border = active ? hexColor(0xFF79C6) : hexColor(0x5A1C45);
        const glm::vec4 fg = active ? hexColor(0xFFFFFF) : hexColor(0xD8BFD0);

        renderer.drawRect(bx, by, bw, bh, bg);
        renderer.drawRectOutline(bx, by, bw, bh, 1.0f, border);

        if (asciiIcon) {
            const std::u32string u32 = TextEncoding::utf8ToUtf32(asciiIcon);
            const float textW = static_cast<float>(u32.size()) * state.fontAtlas.charAdvance();
            const float tx = std::round(bx + (bw - textW) * 0.5f);
            const float ty = std::round(by + (bh - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent());
            renderer.drawText(u32, tx, ty, fg);
        }
    };

    float ex = 0, ey = 0, ew = 0, eh = 0;
    state.explorerButtonBounds(ex, ey, ew, eh);
    drawIconButton(ex, ey, ew, eh, state.explorerOpen, "[/]");

    // Settings button with 3 horizontal ASCII/bar lines
    float sx = 0, sy = 0, sw = 0, sh = 0;
    state.settingsButtonBounds(sx, sy, sw, sh);
    drawIconButton(sx, sy, sw, sh, state.settingsModal.isOpen(), nullptr);
    const glm::vec4 barCol = state.settingsModal.isOpen() ? hexColor(0xFFFFFF) : hexColor(0xD8BFD0);
    for (int i = -1; i <= 1; ++i) {
        renderer.drawRect(sx + 10.0f, std::round(sy + sh * 0.5f + static_cast<float>(i) * 6.0f - 1.0f),
                          sw - 20.0f, 2.0f, barCol);
    }

    float tx = 0, ty = 0, tw = 0, th = 0;
    state.terminalButtonBounds(tx, ty, tw, th);
    drawIconButton(tx, ty, tw, th, state.terminalOpen, ">_");
}

void renderTopBars(const AppState& state, UIRenderer& renderer) {
    const float winW = static_cast<float>(state.windowWidth);
    const float cbH = state.creationBarHeight();
    const float lbH = state.launchBarHeight();

    const bool allowBgHover = !state.hasActiveOverlay();

    // 1. Creation Bar (full width, no borders on buttons, highlight only on hover)
    renderer.drawRect(0.0f, 0.0f, winW, cbH, hexColor(0x1B0514));
    renderer.drawRect(0.0f, cbH - 1.0f, winW, 1.0f, hexColor(0x52183F));

    float px, py, pw, ph;
    state.projectsButtonBounds(px, py, pw, ph);
    const bool pHov = allowBgHover && AppState::pointInRect(state.mouseX, state.mouseY, px, py, pw, ph);
    if (pHov || state.projectsMenuOpen) {
        renderer.drawRect(px, py, pw, ph, state.projectsMenuOpen ? hexColor(0x4A1438) : hexColor(0x360C27));
    }
    renderer.drawText(U"Projects", px + 8.0f,
                      std::round(py + (ph - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent()),
                      hexColor(0xFFFFFF));

    // 2. Launch Bar (same width as TabBar, below Creation Bar, above TabBar)
    const float expW = state.explorerOpen ? state.clampedExplorerWidth() : 0.0f;
    const float lbX = kSidebarWidth + expW;
    const float lbW = std::max(80.0f, winW - lbX);
    renderer.drawRect(lbX, cbH, lbW, lbH, hexColor(0x200517));
    renderer.drawRect(lbX, cbH + lbH - 1.0f, lbW, 1.0f, hexColor(0x52183F));

    const bool hasPrimary = (state.getPrimaryScript() != nullptr);
    const bool hasGeneral = !state.getGeneralScripts().empty();
    const bool hasFile = !state.getFileScripts().empty();

    // Left side of Launch Bar: Language dropdown + Build Config dropdown + [B] Build + [B>] Build & Run
    {
        const bool cfgEnabled = state.hasOpenProject;

        float blx, bly, blw, blh;
        state.buildLanguageBounds(blx, bly, blw, blh);
        const bool langHov = cfgEnabled && allowBgHover && AppState::pointInRect(state.mouseX, state.mouseY, blx, bly, blw, blh);
        if (langHov || state.buildLanguageMenuOpen) {
            renderer.drawRect(blx, bly, blw, blh, state.buildLanguageMenuOpen ? hexColor(0x4A1438) : hexColor(0x360C27));
        }
        const std::string langLabel = (cfgEnabled && !state.projectSettings.activeBuildLanguage.empty())
            ? (state.projectSettings.activeBuildLanguage + " v")
            : "C++ v";
        const glm::vec4 langFg = cfgEnabled ? hexColor(0xF1FA8C) : hexColor(0x6E6E78);
        renderer.drawText(TextEncoding::utf8ToUtf32(langLabel), blx + 8.0f,
                          std::round(bly + (blh - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent()), langFg);

        float bx, by, bw, bh;
        state.buildConfigBounds(bx, by, bw, bh);
        const bool cfgHov = cfgEnabled && allowBgHover && AppState::pointInRect(state.mouseX, state.mouseY, bx, by, bw, bh);
        if (cfgHov || state.buildConfigMenuOpen) {
            renderer.drawRect(bx, by, bw, bh, state.buildConfigMenuOpen ? hexColor(0x4A1438) : hexColor(0x360C27));
        }
        const bool isRel = state.hasOpenProject &&
            (state.projectSettings.cppCompiler.activeConfig == BuildConfigType::Release);
        const std::string cfgLabel = isRel ? "Release v" : "Debug v";
        const glm::vec4 cfgFg = cfgEnabled ? hexColor(0x8BE9FD) : hexColor(0x6E6E78);
        renderer.drawText(TextEncoding::utf8ToUtf32(cfgLabel), bx + 8.0f,
                          std::round(by + (bh - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent()), cfgFg);

        const char* bIcons[2] = { "[B]", "[B>]" };
        for (int i = 0; i < 2; ++i) {
            float rx, ry, rw, rh;
            state.buildButtonBounds(i, rx, ry, rw, rh);
            const bool hov = cfgEnabled && allowBgHover && AppState::pointInRect(state.mouseX, state.mouseY, rx, ry, rw, rh);
            if (hov) {
                renderer.drawRect(rx, ry, rw, rh, hexColor(0x360C27));
            }
            const glm::vec4 fg = cfgEnabled ? hexColor(0x50FA7B) : hexColor(0x6E6E78);
            const std::u32string u32 = TextEncoding::utf8ToUtf32(bIcons[i]);
            const float tw = static_cast<float>(u32.size()) * state.fontAtlas.charAdvance();
            renderer.drawText(u32, std::round(rx + (rw - tw) * 0.5f),
                              std::round(ry + (rh - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent()), fg);
        }
    }

    const char* icons[3] = { "[>]", "[>>]", "[f>]" };
    const bool enabled[3] = { hasPrimary, hasGeneral, hasFile };

    for (int i = 0; i < 3; ++i) {
        float lx, ly, lw, lh;
        state.launchButtonBounds(i, lx, ly, lw, lh);
        if (lx < lbX) continue;
        const bool hov = enabled[i] && allowBgHover && AppState::pointInRect(state.mouseX, state.mouseY, lx, ly, lw, lh);
        const bool act = (i == 1 && state.launchDropdownKind == 1) || (i == 2 && state.launchDropdownKind == 2);
        if (hov || act) {
            renderer.drawRect(lx, ly, lw, lh, act ? hexColor(0x4A1438) : hexColor(0x360C27));
        }
        const glm::vec4 fg = enabled[i] ? hexColor(0x50FA7B) : hexColor(0x6E6E78);
        const std::u32string u32 = TextEncoding::utf8ToUtf32(icons[i]);
        const float tw = static_cast<float>(u32.size()) * state.fontAtlas.charAdvance();
        renderer.drawText(u32, std::round(lx + (lw - tw) * 0.5f),
                          std::round(ly + (lh - state.fontAtlas.lineHeight()) * 0.5f + state.fontAtlas.ascent()), fg);
    }
}

void renderTopDropdowns(const AppState& state, UIRenderer& renderer) {
    const FontAtlas& atlas = state.fontAtlas;
    const float winW = static_cast<float>(state.windowWidth);
    const float winH = static_cast<float>(state.windowHeight);

    if (state.projectsMenuOpen) {
        float px, py, pw, ph;
        state.projectsButtonBounds(px, py, pw, ph);
        std::vector<uikit::DropdownEntry> pItems = {
            { "new", "new", true },
            { "open", "open", true },
            { "recent", "recent projects >", true }
        };
        const auto pLayout = uikit::computeDropdownLayout(px, state.creationBarHeight(), 160.0f, pItems, atlas, winW, winH);
        // Keep "recent projects >" highlighted while submenu is open unless hovering another item
        const bool recSubOpen = state.recentProjectsMenuOpen;
        const auto& b = pLayout.bounds;
        renderer.drawRect(b.x, b.y, b.w, b.h, hexColor(0x3A0D2B));
        renderer.drawRectOutline(b.x + 4.0f, b.y + 4.0f, b.w - 8.0f, b.h - 8.0f, 1.0f, hexColor(0x8C3270));
        for (size_t i = 0; i < pItems.size(); ++i) {
            const float iy = b.y + pLayout.pad + static_cast<float>(i) * pLayout.rowH;
            const bool hov = AppState::pointInRect(state.mouseX, state.mouseY, b.x + 6.0f, iy, b.w - 12.0f, pLayout.rowH);
            if (hov || (i == 2 && recSubOpen && !b.contains(state.mouseX, state.mouseY))) {
                renderer.drawRect(b.x + 6.0f, iy, b.w - 12.0f, pLayout.rowH, hexColor(0x5A1A48));
            }
            renderer.drawText(TextEncoding::utf8ToUtf32(pItems[i].label), b.x + 12.0f, iy + 2.0f + atlas.ascent(), hexColor(0xFFFFFF));
        }

        if (state.recentProjectsMenuOpen) {
            std::vector<uikit::DropdownEntry> recItems;
            if (state.globalSettings.recentProjects.empty()) {
                recItems.push_back({ "", "(empty)", false });
            } else {
                for (const auto& rp : state.globalSettings.recentProjects) {
                    std::filesystem::path p = TextEncoding::utf8ToPath(rp);
                    std::string name = TextEncoding::pathToUtf8(p.filename());
                    std::string lbl = name.empty() ? rp : (name + "  [" + rp + "]");
                    if (lbl.size() > 54) lbl = lbl.substr(0, 51) + "...";
                    recItems.push_back({ rp, lbl, true });
                }
            }
            const float subX = b.x + b.w - 4.0f;
            const float subY = b.y + pLayout.pad + 2.0f * pLayout.rowH - pLayout.pad;
            const auto rLayout = uikit::computeDropdownLayout(subX, subY, 180.0f, recItems, atlas, winW, winH);
            uikit::renderDropdownOverlay(renderer, rLayout, recItems, state.mouseX, state.mouseY, true);
        }
    }

    if (state.buildLanguageMenuOpen && state.hasOpenProject) {
        float blx, bly, blw, blh;
        state.buildLanguageBounds(blx, bly, blw, blh);
        std::vector<uikit::DropdownEntry> lItems = {
            { "C++", "C++", true }
        };
        const auto layout = uikit::computeDropdownLayout(blx, state.creationBarHeight() + state.launchBarHeight(),
                                                         blw, lItems, atlas, winW, winH);
        uikit::renderDropdownOverlay(renderer, layout, lItems, state.mouseX, state.mouseY, true);
    }

    if (state.buildConfigMenuOpen && state.hasOpenProject) {
        float bx, by, bw, bh;
        state.buildConfigBounds(bx, by, bw, bh);
        std::vector<uikit::DropdownEntry> cItems = {
            { "Debug", "Debug", true },
            { "Release", "Release", true }
        };
        const auto layout = uikit::computeDropdownLayout(bx, state.creationBarHeight() + state.launchBarHeight(),
                                                         bw, cItems, atlas, winW, winH);
        uikit::renderDropdownOverlay(renderer, layout, cItems, state.mouseX, state.mouseY, true);
    }

    if (state.launchDropdownKind != 0 && !state.launchDropdownScripts.empty()) {
        float lx, ly, lw, lh;
        state.launchButtonBounds(state.launchDropdownKind == 1 ? 1 : 2, lx, ly, lw, lh);
        std::vector<uikit::DropdownEntry> sItems;
        sItems.reserve(state.launchDropdownScripts.size());
        for (const auto& s : state.launchDropdownScripts) {
            std::string lbl = s.name.empty() ? s.command : s.name;
            if (lbl.size() > 28) lbl = lbl.substr(0, 25) + "...";
            sItems.push_back({ s.name, lbl, true });
        }
        const auto layout = uikit::computeDropdownLayout(lx, state.creationBarHeight() + state.launchBarHeight(),
                                                         120.0f, sItems, atlas, winW, winH);
        uikit::renderDropdownOverlay(renderer, layout, sItems, state.mouseX, state.mouseY, true);
    }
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

    AppState::StatusBtnBounds leBtn, encBtn;
    state.getStatusBarButtons(leBtn, encBtn);

    const float rightW = static_cast<float>(rightText.size()) * state.fontAtlas.charAdvance();
    const float rightX = std::round(std::max(x + 12.0f, x + w - 12.0f - rightW));
    const float leftMaxW = std::max(0.0f, leBtn.x - (x + 16.0f));

    renderer.setScissor(static_cast<int32_t>(x + 8.0f), static_cast<int32_t>(y),
                        static_cast<uint32_t>(leftMaxW), static_cast<uint32_t>(sbH));
    renderer.drawText(TextEncoding::utf8ToUtf32(leftText), x + 12.0f, baselineY, hexColor(0x8BE9FD));
    renderer.resetScissor();

    auto drawSbBtn = [&](const AppState::StatusBtnBounds& b, bool active) {
        const bool hov = AppState::pointInRect(state.mouseX, state.mouseY, b.x, b.y, b.w, b.h);
        const glm::vec4 bg = active ? hexColor(0x5A1A48) : (hov ? hexColor(0x3D102E) : hexColor(0x2B0920));
        renderer.drawRect(b.x, b.y, b.w, b.h, bg);
        const std::u32string u32 = TextEncoding::utf8ToUtf32(b.label);
        const float tw = static_cast<float>(u32.size()) * state.fontAtlas.charAdvance();
        const float tx = std::round(b.x + (b.w - tw) * 0.5f);
        renderer.drawText(u32, tx, baselineY, active ? hexColor(0xFFFFFF) : hexColor(0xFFB86C));
    };

    drawSbBtn(leBtn, state.lineEndingMenuOpen);
    drawSbBtn(encBtn, state.encodingMenuOpen);

    renderer.drawText(TextEncoding::utf8ToUtf32(rightText), rightX, baselineY, hexColor(0xF1FA8C));
}

void renderStatusPopups(const AppState& state, UIRenderer& renderer) {
    if (!state.editorOpen || (!state.encodingMenuOpen && !state.lineEndingMenuOpen)) return;
    if (state.activeTabIndex < 0 || state.activeTabIndex >= static_cast<int>(state.openTabs.size())) return;

    const bool isEnc = state.encodingMenuOpen;
    float bx = 0, by = 0, bw = 0, bh = 0;
    state.getStatusPopupBounds(isEnc, bx, by, bw, bh);

    const float rh = state.fontAtlas.lineHeight() + 4.0f;
    constexpr float kOuterPad = 4.0f;
    constexpr float kInnerPad = 8.0f;

    renderer.drawRect(bx, by, bw, bh, hexColor(0x3A0D2B));
    renderer.drawRectOutline(bx + kOuterPad, by + kOuterPad,
                             std::max(0.0f, bw - 2.0f * kOuterPad),
                             std::max(0.0f, bh - 2.0f * kOuterPad),
                             1.0f, hexColor(0x8C3270));

    const auto& tab = state.openTabs[static_cast<size_t>(state.activeTabIndex)];
    const float hlX = bx + kOuterPad + 2.0f;
    const float hlW = std::max(0.0f, bw - 2.0f * (kOuterPad + 2.0f));

    if (isEnc) {
        static constexpr FileEncoding kEncs[6] = {
            FileEncoding::Utf8, FileEncoding::Utf8Bom, FileEncoding::Win1251,
            FileEncoding::Cp866, FileEncoding::Utf16Le, FileEncoding::Utf16Be
        };
        for (int i = 0; i < 6; ++i) {
            const float iy = by + kInnerPad + static_cast<float>(i) * rh;
            const bool hov = AppState::pointInRect(state.mouseX, state.mouseY, bx, iy, bw, rh);
            const bool sel = (tab.encoding == kEncs[i]);
            if (hov || sel) {
                renderer.drawRect(hlX, iy, hlW, rh, sel ? hexColor(0x4A1438) : hexColor(0x5A1A48));
            }
            const std::string lbl = std::string(sel ? "* " : "  ") + FileEncodingUtils::encodingLabel(kEncs[i]);
            renderer.drawText(TextEncoding::utf8ToUtf32(lbl), bx + kOuterPad + 6.0f,
                              iy + 2.0f + state.fontAtlas.ascent(),
                              sel ? hexColor(0xFF79C6) : hexColor(0xFFFFFF));
        }
    } else {
        static constexpr LineEnding kLes[2] = { LineEnding::Lf, LineEnding::Crlf };
        for (int i = 0; i < 2; ++i) {
            const float iy = by + kInnerPad + static_cast<float>(i) * rh;
            const bool hov = AppState::pointInRect(state.mouseX, state.mouseY, bx, iy, bw, rh);
            const bool sel = (tab.lineEnding == kLes[i]);
            if (hov || sel) {
                renderer.drawRect(hlX, iy, hlW, rh, sel ? hexColor(0x4A1438) : hexColor(0x5A1A48));
            }
            const std::string lbl = std::string(sel ? "* " : "  ") + FileEncodingUtils::lineEndingLabel(kLes[i]);
            renderer.drawText(TextEncoding::utf8ToUtf32(lbl), bx + kOuterPad + 6.0f,
                              iy + 2.0f + state.fontAtlas.ascent(),
                              sel ? hexColor(0xFF79C6) : hexColor(0xFFFFFF));
        }
    }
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
        state.globalSettings = ProjectConfig::loadSettings(ProjectConfig::globalSettingsPath());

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
        state.completionRegistry.registerProvider(std::make_shared<CppCompletionProvider>());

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
                state.consoleBox.setProcessRunning(true);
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

        state.consoleBox.setOnProcessInput([&state](const std::string& input) {
            state.terminal.sendInput(input);
        });

        state.consoleBox.setOnHotkey([&state](int key, int mods) -> bool {
            if ((mods & GLFW_MOD_CONTROL) && key == GLFW_KEY_C && state.terminal.isRunning()) {
                state.terminal.sendCtrlC();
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

            if (s->projectModal.isOpen()) {
                s->projectModal.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                return;
            }
            if (s->settingsModal.isOpen()) {
                s->settingsModal.onMouseButton(win, button, action, mx, my, s->fontAtlas, now);
                return;
            }

            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
                const float winW = static_cast<float>(s->windowWidth);
                const float winH = static_cast<float>(s->windowHeight);

                if (s->projectsMenuOpen) {
                    float px, py, pw, ph;
                    s->projectsButtonBounds(px, py, pw, ph);
                    std::vector<uikit::DropdownEntry> pItems = {
                        { "new", "new", true },
                        { "open", "open", true },
                        { "recent", "recent projects >", true }
                    };
                    const auto pLayout = uikit::computeDropdownLayout(px, s->creationBarHeight(), 160.0f, pItems, s->fontAtlas, winW, winH);

                    if (s->recentProjectsMenuOpen) {
                        std::vector<uikit::DropdownEntry> recItems;
                        if (s->globalSettings.recentProjects.empty()) {
                            recItems.push_back({ "", "(empty)", false });
                        } else {
                            for (const auto& rp : s->globalSettings.recentProjects) {
                                std::filesystem::path p = TextEncoding::utf8ToPath(rp);
                                std::string name = TextEncoding::pathToUtf8(p.filename());
                                std::string lbl = name.empty() ? rp : (name + "  [" + rp + "]");
                                if (lbl.size() > 54) lbl = lbl.substr(0, 51) + "...";
                                recItems.push_back({ rp, lbl, true });
                            }
                        }
                        const float subX = pLayout.bounds.x + pLayout.bounds.w - 4.0f;
                        const float subY = pLayout.bounds.y + 2.0f * pLayout.rowH;
                        const auto rLayout = uikit::computeDropdownLayout(subX, subY, 180.0f, recItems, s->fontAtlas, winW, winH);
                        const int recIdx = uikit::hitTestDropdownItem(rLayout, static_cast<int>(recItems.size()), mx, my);
                        if (recIdx >= 0 && recItems[static_cast<size_t>(recIdx)].enabled) {
                            const std::filesystem::path chosenDir = TextEncoding::utf8ToPath(recItems[static_cast<size_t>(recIdx)].id);
                            s->recentProjectsMenuOpen = false;
                            s->projectsMenuOpen = false;
                            s->openProjectFolder(chosenDir);
                            return;
                        }
                        if (rLayout.bounds.contains(mx, my)) return;
                    }

                    const int idx = uikit::hitTestDropdownItem(pLayout, static_cast<int>(pItems.size()), mx, my);
                    if (idx == 0) {
                        s->recentProjectsMenuOpen = false;
                        s->projectsMenuOpen = false;
                        s->projectModal.open(UIProjectModal::Mode::NewProject, s->terminal.cwd(),
                            [s](const std::filesystem::path& dir, UIProjectModal::Mode) {
                                ProjectConfig::createProject(dir, s->globalSettings);
                                s->openProjectFolder(dir);
                            });
                        return;
                    } else if (idx == 1) {
                        s->recentProjectsMenuOpen = false;
                        s->projectsMenuOpen = false;
                        s->projectModal.open(UIProjectModal::Mode::OpenProject, s->terminal.cwd(),
                            [s](const std::filesystem::path& dir, UIProjectModal::Mode) {
                                s->openProjectFolder(dir);
                            });
                        return;
                    } else if (idx == 2) {
                        s->recentProjectsMenuOpen = !s->recentProjectsMenuOpen;
                        return;
                    }
                    s->recentProjectsMenuOpen = false;
                    s->projectsMenuOpen = false;
                    return;
                }

                if (s->buildLanguageMenuOpen && s->hasOpenProject) {
                    float blx, bly, blw, blh;
                    s->buildLanguageBounds(blx, bly, blw, blh);
                    std::vector<uikit::DropdownEntry> lItems = { { "C++", "C++", true } };
                    const auto layout = uikit::computeDropdownLayout(blx, s->creationBarHeight() + s->launchBarHeight(),
                                                                     blw, lItems, s->fontAtlas, winW, winH);
                    const int idx = uikit::hitTestDropdownItem(layout, static_cast<int>(lItems.size()), mx, my);
                    s->buildLanguageMenuOpen = false;
                    if (idx >= 0) {
                        s->projectSettings.activeBuildLanguage = lItems[static_cast<size_t>(idx)].id;
                        ProjectConfig::saveSettings(ProjectConfig::projectSettingsPath(s->openProjectRoot),
                                                    s->projectSettings);
                    }
                    return;
                }

                if (s->buildConfigMenuOpen && s->hasOpenProject) {
                    float bx, by, bw, bh;
                    s->buildConfigBounds(bx, by, bw, bh);
                    std::vector<uikit::DropdownEntry> cItems = {
                        { "Debug", "Debug", true },
                        { "Release", "Release", true }
                    };
                    const auto layout = uikit::computeDropdownLayout(bx, s->creationBarHeight() + s->launchBarHeight(),
                                                                     bw, cItems, s->fontAtlas, winW, winH);
                    const int idx = uikit::hitTestDropdownItem(layout, static_cast<int>(cItems.size()), mx, my);
                    s->buildConfigMenuOpen = false;
                    if (idx == 0 || idx == 1) {
                        s->projectSettings.cppCompiler.activeConfig =
                            (idx == 1) ? BuildConfigType::Release : BuildConfigType::Debug;
                        ProjectConfig::saveSettings(ProjectConfig::projectSettingsPath(s->openProjectRoot),
                                                    s->projectSettings);
                    }
                    return;
                }

                if (s->launchDropdownKind != 0 && !s->launchDropdownScripts.empty()) {
                    float lx, ly, lw, lh;
                    s->launchButtonBounds(s->launchDropdownKind == 1 ? 1 : 2, lx, ly, lw, lh);
                    std::vector<uikit::DropdownEntry> sItems;
                    sItems.reserve(s->launchDropdownScripts.size());
                    for (const auto& sc : s->launchDropdownScripts) {
                        sItems.push_back({ sc.name, sc.name, true });
                    }
                    const auto layout = uikit::computeDropdownLayout(lx, s->creationBarHeight() + s->launchBarHeight(),
                                                                     120.0f, sItems, s->fontAtlas, winW, winH);
                    const int idx = uikit::hitTestDropdownItem(layout, static_cast<int>(sItems.size()), mx, my);
                    s->launchDropdownKind = 0;
                    if (idx >= 0 && idx < static_cast<int>(s->launchDropdownScripts.size())) {
                        s->runScript(s->launchDropdownScripts[static_cast<size_t>(idx)]);
                    }
                    return;
                }

                if (s->editorOpen && (s->encodingMenuOpen || s->lineEndingMenuOpen)) {
                    const bool isEnc = s->encodingMenuOpen;
                    float bx = 0, by = 0, bw = 0, bh = 0;
                    s->getStatusPopupBounds(isEnc, bx, by, bw, bh);
                    if (AppState::pointInRect(mx, my, bx, by, bw, bh) &&
                        s->activeTabIndex >= 0 && s->activeTabIndex < static_cast<int>(s->openTabs.size())) {
                        const float rh = s->fontAtlas.lineHeight() + 4.0f;
                        const int idx = static_cast<int>(std::floor((static_cast<float>(my) - (by + 8.0f)) / rh));
                        auto& tab = s->openTabs[static_cast<size_t>(s->activeTabIndex)];
                        if (isEnc && idx >= 0 && idx < 6) {
                            static constexpr FileEncoding kEncs[6] = {
                                FileEncoding::Utf8, FileEncoding::Utf8Bom, FileEncoding::Win1251,
                                FileEncoding::Cp866, FileEncoding::Utf16Le, FileEncoding::Utf16Be
                            };
                            tab.encoding = kEncs[idx];
                            s->editorBox.setModified(true);
                            s->refreshTabBar();
                        } else if (!isEnc && idx >= 0 && idx < 2) {
                            tab.lineEnding = (idx == 0) ? LineEnding::Lf : LineEnding::Crlf;
                            s->editorBox.setModified(true);
                            s->refreshTabBar();
                        }
                    }
                    s->encodingMenuOpen = false;
                    s->lineEndingMenuOpen = false;
                    return;
                }

                // Creation bar Projects button
                {
                    float px, py, pw, ph;
                    s->projectsButtonBounds(px, py, pw, ph);
                    if (AppState::pointInRect(mx, my, px, py, pw, ph)) {
                        s->projectsMenuOpen = !s->projectsMenuOpen;
                        s->recentProjectsMenuOpen = false;
                        return;
                    }
                }

                // Launch bar left: language dropdown + build config dropdown + [B] + [B>]
                if (s->hasOpenProject) {
                    float blx, bly, blw, blh;
                    s->buildLanguageBounds(blx, bly, blw, blh);
                    if (AppState::pointInRect(mx, my, blx, bly, blw, blh)) {
                        s->buildLanguageMenuOpen = !s->buildLanguageMenuOpen;
                        return;
                    }
                    float bx, by, bw, bh;
                    s->buildConfigBounds(bx, by, bw, bh);
                    if (AppState::pointInRect(mx, my, bx, by, bw, bh)) {
                        s->buildConfigMenuOpen = !s->buildConfigMenuOpen;
                        return;
                    }
                    for (int i = 0; i < 2; ++i) {
                        float rx, ry, rw, rh;
                        s->buildButtonBounds(i, rx, ry, rw, rh);
                        if (AppState::pointInRect(mx, my, rx, ry, rw, rh)) {
                            s->runProjectBuild(i == 1);
                            return;
                        }
                    }
                }

                // Launch bar buttons
                for (int i = 0; i < 3; ++i) {
                    float lx, ly, lw, lh;
                    s->launchButtonBounds(i, lx, ly, lw, lh);
                    if (AppState::pointInRect(mx, my, lx, ly, lw, lh)) {
                        if (i == 0) {
                            if (const ScriptEntry* prim = s->getPrimaryScript()) {
                                s->runScript(*prim);
                            }
                        } else if (i == 1) {
                            auto list = s->getGeneralScripts();
                            if (list.size() == 1) s->runScript(list[0]);
                            else if (list.size() > 1) {
                                s->launchDropdownKind = (s->launchDropdownKind == 1) ? 0 : 1;
                                s->launchDropdownScripts = std::move(list);
                            }
                        } else if (i == 2) {
                            auto list = s->getFileScripts();
                            if (list.size() == 1) s->runScript(list[0]);
                            else if (list.size() > 1) {
                                s->launchDropdownKind = (s->launchDropdownKind == 2) ? 0 : 2;
                                s->launchDropdownScripts = std::move(list);
                            }
                        }
                        return;
                    }
                }
            }

            if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && s->editorOpen) {
                AppState::StatusBtnBounds leBtn, encBtn;
                s->getStatusBarButtons(leBtn, encBtn);
                if (AppState::pointInRect(mx, my, encBtn.x, encBtn.y, encBtn.w, encBtn.h)) {
                    s->encodingMenuOpen = !s->encodingMenuOpen;
                    s->lineEndingMenuOpen = false;
                    return;
                }
                if (AppState::pointInRect(mx, my, leBtn.x, leBtn.y, leBtn.w, leBtn.h)) {
                    s->lineEndingMenuOpen = !s->lineEndingMenuOpen;
                    s->encodingMenuOpen = false;
                    return;
                }
            }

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
                    s->settingsButtonBounds(bx, by, bw, bh);
                    if (AppState::pointInRect(mx, my, bx, by, bw, bh)) {
                        s->explorer.setFocused(false);
                        s->settingsModal.open(s->globalSettings, s->projectSettings, s->hasOpenProject,
                            [s](const AppSettings& gCfg, const AppSettings& lCfg) {
                                s->globalSettings = gCfg;
                                ProjectConfig::saveSettings(ProjectConfig::globalSettingsPath(), gCfg);
                                if (s->hasOpenProject) {
                                    s->projectSettings = lCfg;
                                    ProjectConfig::saveSettings(ProjectConfig::projectSettingsPath(s->openProjectRoot), lCfg);
                                }
                            },
                            s->hasOpenProject ? s->openProjectRoot : s->terminal.cwd());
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

            if (s->projectModal.isOpen()) {
                glfwSetCursor(win, nullptr);
                s->projectModal.onMouseMove(mx, my, s->fontAtlas, glfwGetTime());
                return;
            }
            if (s->settingsModal.isOpen()) {
                glfwSetCursor(win, nullptr);
                s->settingsModal.onMouseMove(mx, my, s->fontAtlas, glfwGetTime());
                return;
            }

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

            if (s->hasActiveOverlay()) {
                s->hoverExplorerEdge = false;
                s->hoverTerminalEdge = false;
                glfwSetCursor(win, nullptr);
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
            if (s->projectModal.onScroll(yoffset, s->fontAtlas)) return;
            if (s->settingsModal.onScroll(yoffset, s->fontAtlas)) return;
            if (s->hasActiveOverlay()) return;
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
            if (s->projectModal.onKey(win, key, action, mods, s->fontAtlas, now)) return;
            if (s->settingsModal.onKey(win, key, action, mods, s->fontAtlas, now)) return;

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
            if (s->projectModal.onChar(codepoint, s->fontAtlas, now)) return;
            if (s->settingsModal.onChar(codepoint, s->fontAtlas, now)) return;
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
                } else if (state.terminal.isRunning()) {
                    state.consoleBox.lockCurrentAsProtected();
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
            renderTopBars(state, renderer);
            renderResizeHandles(state, renderer);
            if (state.explorerOpen) {
                state.explorer.renderOverlay(renderer);
            }
            if (state.editorOpen) {
                state.editorBox.renderOverlay(renderer);
            }
            renderStatusPopups(state, renderer);
            renderTopDropdowns(state, renderer);
            state.projectModal.render(renderer, now);
            state.settingsModal.render(renderer, now);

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
