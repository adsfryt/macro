#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include "core/FontAtlas.hpp"
#include "languages/ILanguageSupport.hpp"
#include "languages/ICompletionProvider.hpp"
#include "core/VulkanUIEngine.hpp"
#include "ui/UICompletionPopup.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct ColoredChar {
    char32_t ch = U' ';
    glm::vec4 color = hexColor(0xFFFFFF);
};

struct TextPos {
    size_t line = 0;
    size_t col = 0;

    bool operator==(const TextPos& o) const { return line == o.line && col == o.col; }
    bool operator!=(const TextPos& o) const { return !(*this == o); }
    bool operator<(const TextPos& o) const {
        return (line != o.line) ? (line < o.line) : (col < o.col);
    }
    bool operator<=(const TextPos& o) const {
        return *this < o || *this == o;
    }
    bool operator>(const TextPos& o) const {
        return o < *this;
    }
};

struct SearchMatch {
    size_t line = 0;
    size_t startCol = 0;
    size_t endCol = 0;
};

struct UndoSnapshot {
    std::vector<std::u32string> lines;
    TextPos caret;
    TextPos selAnchor;
    bool hasSelection = false;
};

struct TextBoxEditorState {
    std::deque<UndoSnapshot> undoStack;
    TextPos caret{ 0, 0 };
    TextPos selAnchor{ 0, 0 };
    bool hasSelection = false;
    float scrollX = 0.0f;
    float scrollY = 0.0f;
};

class UIConsoleTextBox {
public:
    using SubmitCallback = std::function<void(const std::string&)>;
    using HotkeyCallback = std::function<bool(int key, int mods)>;
    using ChangeCallback = std::function<void()>;

    UIConsoleTextBox() {
        lines_.emplace_back();
    }

    void setBounds(float x, float y, float width, float height) {
        x_ = x;
        y_ = y;
        width_ = width;
        height_ = height;
    }

    void setBackgroundColor(const glm::vec4& color) { bgColor_ = color; }
    void setDefaultTextColor(const glm::vec4& color) { defaultTextColor_ = color; }
    void setActiveColor(const glm::vec4& color) { activeColor_ = color; }
    void setFocused(bool focused) { focused_ = focused; }
    bool isFocused() const { return focused_; }
    bool isModified() const { return modified_; }
    void setModified(bool m) { modified_ = m; }

    void setConsoleMode(bool enabled) {
        consoleMode_ = enabled;
        hasProtectedPrefix_ = enabled;
        showLineNumbers_ = !enabled;
    }

    void setShowLineNumbers(bool enabled) {
        showLineNumbers_ = enabled;
    }

    void setSingleLineMode(bool enabled) {
        singleLineMode_ = enabled;
        if (enabled) {
            showLineNumbers_ = false;
            drawBorder_ = false;
            padding_ = 4.0f;
            scrollY_ = 0.0f;
        }
    }

    void setDrawBorder(bool enabled) {
        drawBorder_ = enabled;
    }

    void setOnSubmit(SubmitCallback cb) { onSubmit_ = std::move(cb); }
    void setOnProcessInput(SubmitCallback cb) { onProcessInput_ = std::move(cb); }
    void setProcessRunning(bool running) { processRunning_ = running; }
    void addToHistory(const std::string& cmd) {
        if (!cmd.empty() && (history_.empty() || history_.back() != cmd)) {
            history_.push_back(cmd);
        }
        historyIndex_ = history_.size();
    }
    void setOnHotkey(HotkeyCallback cb) { onHotkey_ = std::move(cb); }
    void setOnChange(ChangeCallback cb) { onChange_ = std::move(cb); }

    TextBoxEditorState exportEditorState() const {
        return { undoStack_, caret_, selAnchor_, hasSelection_, scrollX_, scrollY_ };
    }

    void restoreEditorState(const TextBoxEditorState& st) {
        undoStack_ = st.undoStack;
        caret_ = st.caret;
        selAnchor_ = st.selAnchor;
        hasSelection_ = st.hasSelection;
        scrollX_ = st.scrollX;
        scrollY_ = st.scrollY;
        if (caret_.line >= lines_.size()) caret_.line = lines_.size() - 1;
        caret_.col = std::min(caret_.col, lines_[caret_.line].size());
        if (selAnchor_.line >= lines_.size()) selAnchor_.line = lines_.size() - 1;
        selAnchor_.col = std::min(selAnchor_.col, lines_[selAnchor_.line].size());
    }

    void setSearchMatches(std::vector<SearchMatch> matches, int currentIndex) {
        searchMatches_ = std::move(matches);
        currentSearchMatch_ = currentIndex;
    }

    void clearSearchMatches() {
        searchMatches_.clear();
        currentSearchMatch_ = -1;
    }

    void scrollToMatch(int index, const FontAtlas& atlas) {
        if (index < 0 || index >= static_cast<int>(searchMatches_.size())) return;
        currentSearchMatch_ = index;
        const SearchMatch& m = searchMatches_[static_cast<size_t>(index)];
        if (m.line < lines_.size()) {
            caret_ = { m.line, std::min(m.startCol, lines_[m.line].size()) };
            clearSelection();
            ensureCaretVisible(atlas);
        }
    }

    const std::vector<std::u32string>& getLinesU32() {
        buildScratchLines();
        return scratchLines_;
    }

    void replaceMatch(const SearchMatch& m, const std::u32string& replacement, double currentTime) {
        if (m.line >= lines_.size()) return;
        pushUndo();
        auto& line = lines_[m.line];
        const size_t s = std::min(m.startCol, line.size());
        const size_t e = std::min(m.endCol, line.size());
        if (e > s) {
            line.erase(line.begin() + static_cast<ptrdiff_t>(s), line.begin() + static_cast<ptrdiff_t>(e));
        }
        for (size_t k = 0; k < replacement.size(); ++k) {
            line.insert(line.begin() + static_cast<ptrdiff_t>(s + k), { replacement[k], defaultTextColor_ });
        }
        caret_ = { m.line, s + replacement.size() };
        clearSelection();
        modified_ = true;
        markHighlightDirty(currentTime);
        if (onChange_) onChange_();
    }

    void replaceAllMatches(const std::vector<SearchMatch>& matches, const std::u32string& replacement, double currentTime) {
        if (matches.empty()) return;
        pushUndo();
        std::vector<SearchMatch> sorted = matches;
        std::sort(sorted.begin(), sorted.end(), [](const SearchMatch& a, const SearchMatch& b) {
            return (a.line != b.line) ? (a.line > b.line) : (a.startCol > b.startCol);
        });
        for (const auto& m : sorted) {
            if (m.line >= lines_.size()) continue;
            auto& line = lines_[m.line];
            const size_t s = std::min(m.startCol, line.size());
            const size_t e = std::min(m.endCol, line.size());
            if (e > s) {
                line.erase(line.begin() + static_cast<ptrdiff_t>(s), line.begin() + static_cast<ptrdiff_t>(e));
            }
            for (size_t k = 0; k < replacement.size(); ++k) {
                line.insert(line.begin() + static_cast<ptrdiff_t>(s + k), { replacement[k], defaultTextColor_ });
            }
        }
        clearSelection();
        modified_ = true;
        markHighlightDirty(currentTime);
        if (onChange_) onChange_();
    }
    void setLanguageSupport(std::shared_ptr<ILanguageSupport> lang) {
        langSupport_ = std::move(lang);
        highlightDirty_ = false;
        if (langSupport_) {
            applySyntaxHighlight();
        }
    }

    void setCompletionProvider(std::shared_ptr<ICompletionProvider> provider) {
        completionProvider_ = std::move(provider);
        completionPopup_.hide();
    }

    bool isCompletionOpen() const { return completionPopup_.isOpen(); }
    void closeCompletion() { completionPopup_.hide(); }

    void renderOverlay(UIRenderer& renderer) const {
        completionPopup_.render(renderer);
    }

    void update(double currentTime) {
        if (langSupport_ && highlightDirty_ && (currentTime - lastEditTime_) >= kHighlightDebounceSec) {
            applySyntaxHighlight();
            highlightDirty_ = false;
        }
    }

    void lockCurrentAsProtected() {
        hasProtectedPrefix_ = true;
        protectedPos_ = { lines_.size() - 1, lines_.back().size() };
        caret_ = protectedPos_;
        clearSelection();
    }

    void setInputLocked(bool locked) {
        inputLocked_ = locked;
    }

    void clear() {
        lines_.clear();
        lines_.emplace_back();
        caret_ = { 0, 0 };
        protectedPos_ = { 0, 0 };
        selAnchor_ = caret_;
        hasSelection_ = false;
        extraCursors_.clear();
        blockSelectMode_ = false;
        undoStack_.clear();
        scrollY_ = 0.0f;
        scrollX_ = 0.0f;
        modified_ = false;
    }

    void appendColoredText(std::string_view utf8, const glm::vec4& color, const FontAtlas* atlas = nullptr) {
        const std::u32string text = TextEncoding::utf8ToUtf32(utf8);
        for (char32_t cp : text) {
            if (cp == U'\r') continue;
            if (cp == U'\n') {
                lines_.emplace_back();
            } else if (cp == U'\t') {
                for (int i = 0; i < 4; ++i) {
                    lines_.back().push_back({ U' ', color });
                }
            } else {
                lines_.back().push_back({ cp, color });
            }
        }
        caret_ = { lines_.size() - 1, lines_.back().size() };
        clearSelection();
        if (atlas) ensureCaretVisible(*atlas);
    }

    void setText(std::string_view utf8) {
        clear();
        appendColoredText(utf8, defaultTextColor_);
        caret_ = { 0, 0 };
        clearSelection();
        undoStack_.clear();
        modified_ = false;
        highlightDirty_ = false;
        if (langSupport_) {
            applySyntaxHighlight();
        }
    }

    std::string getText() const {
        std::u32string out;
        for (size_t i = 0; i < lines_.size(); ++i) {
            for (const auto& c : lines_[i]) {
                out.push_back(c.ch);
            }
            if (i + 1 < lines_.size()) out.push_back(U'\n');
        }
        return TextEncoding::utf32ToUtf8(out);
    }

    std::string getEditableText() const {
        if (!hasProtectedPrefix_) return getText();
        return extractRangeUtf8(protectedPos_, { lines_.size() - 1, lines_.back().size() });
    }

    void replaceEditableText(std::string_view utf8, const FontAtlas& atlas) {
        if (!hasProtectedPrefix_) return;
        const TextPos endPos{ lines_.size() - 1, lines_.back().size() };
        deleteRange(protectedPos_, endPos);
        caret_ = protectedPos_;
        const std::u32string text = TextEncoding::utf8ToUtf32(utf8);
        for (char32_t cp : text) {
            if (cp == U'\r' || cp == U'\n') continue;
            insertCharAtCaret(cp, activeColor_);
        }
        rehighlightConsoleInput();
        clearSelection();
        ensureCaretVisible(atlas);
    }

    void scrollToBottom(const FontAtlas& atlas) {
        caret_ = { lines_.size() - 1, lines_.back().size() };
        ensureCaretVisible(atlas);
    }

    bool hitTest(double mx, double my) const {
        return mx >= x_ && mx <= x_ + width_ && my >= y_ && my <= y_ + height_;
    }

    void onMouseButton(GLFWwindow* window, int button, int action, double mx, double my,
                       const FontAtlas& atlas, double currentTime) {
        if (button != GLFW_MOUSE_BUTTON_LEFT) return;

        if (action == GLFW_PRESS) {
            if (completionPopup_.isOpen()) {
                const int idx = completionPopup_.onMouseButton(button, action, mx, my, atlas);
                if (idx >= 0) {
                    if (const CompletionItem* item = completionPopup_.selectedItem()) {
                        acceptCompletion(*item, atlas, currentTime);
                    }
                    return;
                }
                completionPopup_.hide();
            }
            focused_ = hitTest(mx, my);
            if (!focused_) {
                dragging_ = false;
                return;
            }
            extraCursors_.clear();
            const bool shift = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                                glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);
            const bool alt = (glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
                              glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS);

            if (!consoleMode_ && shift && alt) {
                const TextPos rawPos = screenToBlockPos(mx, my, atlas);
                if (!blockSelectMode_) {
                    blockAnchor_ = caret_;
                    blockSelectMode_ = true;
                }
                blockEnd_ = rawPos;
                caret_ = { rawPos.line, std::min(rawPos.col, lines_[rawPos.line].size()) };
                clearSelection();
                dragging_ = true;
                resetBlink(currentTime);
                return;
            }

            blockSelectMode_ = false;
            const TextPos pos = screenToTextPos(mx, my, atlas);
            if (shift) {
                if (!hasSelection_) selAnchor_ = caret_;
                caret_ = pos;
                hasSelection_ = (caret_ != selAnchor_);
            } else {
                caret_ = pos;
                selAnchor_ = pos;
                hasSelection_ = false;
            }
            dragging_ = true;
            resetBlink(currentTime);
        } else if (action == GLFW_RELEASE) {
            dragging_ = false;
        }
    }

    void onMouseMove(double mx, double my, const FontAtlas& atlas, double currentTime) {
        mouseXLast_ = mx;
        mouseYLast_ = my;
        if (completionPopup_.isOpen()) {
            completionPopup_.onMouseMove(mx, my, atlas);
        }
        if (!dragging_ || !focused_) return;
        if (blockSelectMode_) {
            const TextPos rawPos = screenToBlockPos(mx, my, atlas);
            if (rawPos != blockEnd_) {
                blockEnd_ = rawPos;
                caret_ = { rawPos.line, std::min(rawPos.col, lines_[rawPos.line].size()) };
                resetBlink(currentTime);
            }
            return;
        }
        const TextPos pos = screenToTextPos(mx, my, atlas);
        if (pos != caret_) {
            caret_ = pos;
            hasSelection_ = (caret_ != selAnchor_);
            resetBlink(currentTime);
        }
    }

    void onScroll(GLFWwindow* window, double xoffset, double yoffset, const FontAtlas& atlas) {
        if (completionPopup_.isOpen() && completionPopup_.hitTest(mouseXLast_, mouseYLast_)) {
            completionPopup_.onScroll(yoffset);
            return;
        }
        const float stepY = atlas.lineHeight() * 3.0f;
        const float contentH = static_cast<float>(lines_.size()) * atlas.lineHeight();
        const float viewH = std::max(0.0f, height_ - 2.0f * padding_);
        const float maxScrollY = std::max(0.0f, contentH - viewH);
        const float maxSX = computeMaxScrollX(atlas);

        const bool ctrl = window && (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                                     glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS);

        if (ctrl && yoffset != 0.0) {
            scrollX_ = std::clamp(scrollX_ - static_cast<float>(yoffset) * atlas.charAdvance() * 4.0f, 0.0f, maxSX);
            return;
        }

        scrollY_ = std::clamp(scrollY_ - static_cast<float>(yoffset) * stepY, 0.0f, maxScrollY);
        scrollX_ = std::clamp(scrollX_ - static_cast<float>(xoffset) * atlas.charAdvance() * 3.0f, 0.0f, maxSX);
    }

    void onChar(uint32_t codepoint, const FontAtlas& atlas, double currentTime) {
        if (!focused_ || inputLocked_) return;
        if (codepoint < 0x20) return;

        if (!consoleMode_) {
            pushUndo();
            if (blockSelectMode_) convertBlockSelectionToMultiCursor();
            if (!extraCursors_.empty()) {
                applyMultiCursorChar(static_cast<char32_t>(codepoint));
                modified_ = true;
                markHighlightDirty(currentTime);
                if (onChange_) onChange_();
                ensureCaretVisible(atlas);
                resetBlink(currentTime);
                return;
            }
        }

        snapCaretToEditable();
        deleteEditableSelection();

        if (!consoleMode_ && langSupport_) {
            buildScratchLines();
            const AutoPairResult pair = langSupport_->onCharInput(
                static_cast<char32_t>(codepoint),
                scratchLines_[caret_.line],
                caret_.col,
                scratchLines_,
                caret_.line
            );
            if (pair.handled) {
                if (pair.replaceNextChar && caret_.col < lines_[caret_.line].size()) {
                    lines_[caret_.line].erase(lines_[caret_.line].begin() + static_cast<ptrdiff_t>(caret_.col));
                }
                if (pair.insertText.empty()) {
                    caret_.col = std::min(lines_[caret_.line].size(),
                                          caret_.col + static_cast<size_t>(std::max(0, pair.caretDelta)));
                } else {
                    const size_t baseCol = caret_.col;
                    for (char32_t pc : pair.insertText) {
                        insertCharAtCaret(pc, activeColor_);
                    }
                    caret_.col = baseCol + static_cast<size_t>(std::max(0, pair.caretDelta));
                }
                modified_ = true;
                markHighlightDirty(currentTime);
                if (onChange_) onChange_();
                ensureCaretVisible(atlas);
                resetBlink(currentTime);
                return;
            }
        }

        insertCharAtCaret(static_cast<char32_t>(codepoint), activeColor_);
        rehighlightConsoleInput();
        modified_ = true;
        markHighlightDirty(currentTime);
        if (onChange_) onChange_();
        ensureCaretVisible(atlas);
        resetBlink(currentTime);
        if (!consoleMode_ && !singleLineMode_ && showLineNumbers_) {
            char32_t cp = static_cast<char32_t>(codepoint);
            bool isIdent = (cp >= U'a' && cp <= U'z') || (cp >= U'A' && cp <= U'Z') ||
                           (cp >= U'0' && cp <= U'9') || cp == U'_';
            if (isIdent || cp == U'.' || cp == U'>' || cp == U':') {
                triggerCompletion(atlas, false);
            } else {
                completionPopup_.hide();
            }
        }
    }

    void onKey(GLFWwindow* window, int key, int action, int mods,
               const FontAtlas& atlas, double currentTime) {
        if (!focused_) return;
        if (action != GLFW_PRESS && action != GLFW_REPEAT) return;

        if (onHotkey_ && onHotkey_(key, mods)) {
            resetBlink(currentTime);
            return;
        }

        const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
        const bool shift = (mods & GLFW_MOD_SHIFT) != 0;
        const bool alt = (mods & GLFW_MOD_ALT) != 0;

        if (completionPopup_.isOpen()) {
            if (key == GLFW_KEY_UP) { completionPopup_.moveSelection(-1); return; }
            if (key == GLFW_KEY_DOWN) { completionPopup_.moveSelection(1); return; }
            if (key == GLFW_KEY_ESCAPE) { completionPopup_.hide(); return; }
            if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || (key == GLFW_KEY_TAB && !shift)) {
                if (const CompletionItem* item = completionPopup_.selectedItem()) {
                    acceptCompletion(*item, atlas, currentTime);
                    resetBlink(currentTime);
                    return;
                }
            }
        }

        if (ctrl && key == GLFW_KEY_SPACE && !consoleMode_ && completionProvider_) {
            triggerCompletion(atlas, true);
            resetBlink(currentTime);
            return;
        }

        if (key == GLFW_KEY_ESCAPE && (!extraCursors_.empty() || blockSelectMode_)) {
            extraCursors_.clear();
            blockSelectMode_ = false;
            clearSelection();
            resetBlink(currentTime);
            return;
        }

        if (ctrl && key == GLFW_KEY_Z) {
            if (!consoleMode_ && !inputLocked_) {
                undo(atlas);
                resetBlink(currentTime);
            }
            return;
        }

        if (ctrl && key == GLFW_KEY_D) {
            if (!consoleMode_ && !inputLocked_) {
                selectAllMatchingOccurrences();
                resetBlink(currentTime);
            }
            return;
        }

        if (ctrl && key == GLFW_KEY_SLASH) {
            if (!consoleMode_ && !inputLocked_) {
                toggleComment(currentTime);
                resetBlink(currentTime);
            }
            return;
        }

        if (ctrl && key == GLFW_KEY_C) {
            copyToClipboard(window);
            return;
        }
        if (ctrl && key == GLFW_KEY_V) {
            if (!inputLocked_) {
                pasteFromClipboard(window, atlas, currentTime);
            }
            return;
        }
        if (ctrl && key == GLFW_KEY_X) {
            if (!inputLocked_ && (hasSelection_ || blockSelectMode_)) {
                pushUndo();
                copyToClipboard(window);
                if (blockSelectMode_) {
                    convertBlockSelectionToMultiCursor();
                    applyMultiCursorBackspace(false);
                } else {
                    deleteEditableSelection();
                }
                rehighlightConsoleInput();
                modified_ = true;
                markHighlightDirty(currentTime);
                ensureCaretVisible(atlas);
                resetBlink(currentTime);
            }
            return;
        }
        if (ctrl && key == GLFW_KEY_A) {
            extraCursors_.clear();
            blockSelectMode_ = false;
            selAnchor_ = hasProtectedPrefix_ ? protectedPos_ : TextPos{ 0, 0 };
            caret_ = { lines_.size() - 1, lines_.back().size() };
            hasSelection_ = (caret_ != selAnchor_);
            resetBlink(currentTime);
            return;
        }

        if (!consoleMode_ && shift && alt &&
            (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT || key == GLFW_KEY_UP ||
             key == GLFW_KEY_DOWN || key == GLFW_KEY_HOME || key == GLFW_KEY_END)) {
            handleBlockSelectKey(key);
            ensureCaretVisible(atlas);
            resetBlink(currentTime);
            return;
        }

        if (consoleMode_ && !inputLocked_) {
            if (key == GLFW_KEY_UP) {
                navigateHistory(-1, atlas);
                resetBlink(currentTime);
                return;
            }
            if (key == GLFW_KEY_DOWN) {
                navigateHistory(1, atlas);
                resetBlink(currentTime);
                return;
            }
        }

        switch (key) {
        case GLFW_KEY_LEFT:
            extraCursors_.clear();
            blockSelectMode_ = false;
            moveCaretHorizontal(-1, ctrl, shift);
            break;
        case GLFW_KEY_RIGHT:
            extraCursors_.clear();
            blockSelectMode_ = false;
            moveCaretHorizontal(1, ctrl, shift);
            break;
        case GLFW_KEY_UP:
            extraCursors_.clear();
            blockSelectMode_ = false;
            moveCaretVertical(-1, shift);
            break;
        case GLFW_KEY_DOWN:
            extraCursors_.clear();
            blockSelectMode_ = false;
            moveCaretVertical(1, shift);
            break;
        case GLFW_KEY_HOME: {
            extraCursors_.clear();
            blockSelectMode_ = false;
            const size_t minCol = (hasProtectedPrefix_ && caret_.line == protectedPos_.line)
                ? protectedPos_.col : 0;
            moveCaretTo({ caret_.line, minCol }, shift);
            break;
        }
        case GLFW_KEY_END:
            extraCursors_.clear();
            blockSelectMode_ = false;
            moveCaretTo({ caret_.line, lines_[caret_.line].size() }, shift);
            break;
        case GLFW_KEY_ENTER:
        case GLFW_KEY_KP_ENTER:
            if (inputLocked_) return;
            if (consoleMode_) {
                if (processRunning_) {
                    std::string lineIn = getEditableText();
                    replaceEditableText("", atlas);
                    if (onProcessInput_) onProcessInput_(lineIn + "\r");
                    return;
                }
                std::string cmd = getEditableText();
                if (!cmd.empty()) {
                    if (history_.empty() || history_.back() != cmd) {
                        history_.push_back(cmd);
                    }
                    historyIndex_ = history_.size();
                }
                caret_ = { lines_.size() - 1, lines_.back().size() };
                clearSelection();
                appendColoredText("\n", defaultTextColor_, &atlas);
                lockCurrentAsProtected();
                if (onSubmit_) onSubmit_(cmd);
            } else if (singleLineMode_) {
                if (onSubmit_) onSubmit_(getText());
                return;
            } else {
                pushUndo();
                if (blockSelectMode_) convertBlockSelectionToMultiCursor();
                if (!extraCursors_.empty()) {
                    applyMultiCursorNewline();
                } else {
                    deleteEditableSelection();
                    insertSmartNewlineAtCaret();
                }
                modified_ = true;
                markHighlightDirty(currentTime);
            }
            break;
        case GLFW_KEY_TAB:
            if (inputLocked_ || consoleMode_) return;
            pushUndo();
            if (shift) {
                unindentSelectionOrLine();
            } else if (hasSelection_ && selAnchor_.line != caret_.line) {
                indentSelectionLines();
            } else {
                if (blockSelectMode_) convertBlockSelectionToMultiCursor();
                if (!extraCursors_.empty()) {
                    for (int i = 0; i < 4; ++i) applyMultiCursorChar(U' ');
                } else {
                    snapCaretToEditable();
                    deleteEditableSelection();
                    for (int i = 0; i < 4; ++i) {
                        insertCharAtCaret(U' ', activeColor_);
                    }
                }
            }
            modified_ = true;
            markHighlightDirty(currentTime);
            if (onChange_) onChange_();
            break;
        case GLFW_KEY_BACKSPACE:
            if (inputLocked_) return;
            if (!consoleMode_) pushUndo();
            if (blockSelectMode_) convertBlockSelectionToMultiCursor();
            if (!extraCursors_.empty()) {
                applyMultiCursorBackspace(true);
                modified_ = true;
                markHighlightDirty(currentTime);
            } else if (hasSelection_) {
                deleteEditableSelection();
                rehighlightConsoleInput();
                modified_ = true;
                markHighlightDirty(currentTime);
            } else if (!hasProtectedPrefix_ || caret_ > protectedPos_) {
                if (!consoleMode_ && langSupport_ && caret_.col > 0 && caret_.col < lines_[caret_.line].size()) {
                    std::u32string lineStr;
                    lineStr.reserve(lines_[caret_.line].size());
                    for (const auto& cc : lines_[caret_.line]) lineStr.push_back(cc.ch);
                    if (langSupport_->onBackspacePair(lineStr, caret_.col)) {
                        lines_[caret_.line].erase(
                            lines_[caret_.line].begin() + static_cast<ptrdiff_t>(caret_.col - 1),
                            lines_[caret_.line].begin() + static_cast<ptrdiff_t>(caret_.col + 1)
                        );
                        --caret_.col;
                        modified_ = true;
                        markHighlightDirty(currentTime);
                        break;
                    }
                }
                backspaceAtCaret();
                rehighlightConsoleInput();
                modified_ = true;
                markHighlightDirty(currentTime);
            }
            break;
        case GLFW_KEY_DELETE:
            if (inputLocked_) return;
            if (!consoleMode_) pushUndo();
            if (blockSelectMode_) convertBlockSelectionToMultiCursor();
            if (!extraCursors_.empty()) {
                applyMultiCursorDelete();
                modified_ = true;
                markHighlightDirty(currentTime);
            } else if (hasSelection_) {
                deleteEditableSelection();
                rehighlightConsoleInput();
                modified_ = true;
                markHighlightDirty(currentTime);
            } else if (!hasProtectedPrefix_ || !(caret_ < protectedPos_)) {
                deleteAtCaret();
                rehighlightConsoleInput();
                modified_ = true;
                markHighlightDirty(currentTime);
            }
            break;
        default:
            return;
        }

        if (onChange_) onChange_();
        ensureCaretVisible(atlas);
        resetBlink(currentTime);
    }

    void render(UIRenderer& renderer, double currentTime) const {
        const FontAtlas& atlas = renderer.atlas();
        const float lineH = atlas.lineHeight();
        const float charW = atlas.charAdvance();
        const float ascent = atlas.ascent();

        renderer.drawRect(x_, y_, width_, height_, bgColor_);
        if (drawBorder_) {
            renderer.drawRectOutline(x_, y_, width_, height_, 1.0f,
                                     focused_ ? focusedBorderColor_ : borderColor_);
        }

        const float gW = gutterWidth(atlas);
        const float innerX = x_ + gW + padding_;
        const float innerY = singleLineMode_
            ? std::round(y_ + (height_ - lineH) * 0.5f)
            : (y_ + padding_);
        const float innerW = std::max(0.0f, width_ - gW - 2.0f * padding_);
        const float innerH = singleLineMode_
            ? height_
            : std::max(0.0f, height_ - 2.0f * padding_);

        const size_t firstVisibleLine = static_cast<size_t>(std::max(0.0f, std::floor(scrollY_ / lineH)));
        const size_t lastVisibleLine = std::min(
            lines_.size(),
            static_cast<size_t>(std::ceil((scrollY_ + innerH) / lineH)) + 1
        );

        if (gW > 0.0f) {
            renderer.drawRect(x_ + 1.0f, y_ + 1.0f, gW - 1.0f, std::max(0.0f, height_ - 2.0f), hexColor(0x220618));
            renderer.drawRect(x_ + gW, y_ + 1.0f, 1.0f, std::max(0.0f, height_ - 2.0f), hexColor(0x52183F));

            renderer.setScissor(
                static_cast<int32_t>(std::floor(x_ + 1.0f)),
                static_cast<int32_t>(std::floor(innerY)),
                static_cast<uint32_t>(std::max(0.0f, gW - 2.0f)),
                static_cast<uint32_t>(std::ceil(innerH))
            );
            for (size_t row = firstVisibleLine; row < lastVisibleLine; ++row) {
                const float lineY = innerY + static_cast<float>(row) * lineH - scrollY_;
                const float baselineY = lineY + ascent;
                const std::string numStr = std::to_string(row + 1);
                const float numW = static_cast<float>(numStr.size()) * charW;
                const float numX = std::round(x_ + gW - 10.0f - numW);
                const glm::vec4 numColor = (row == caret_.line) ? hexColor(0xF1FA8C) : hexColor(0x8C587A);
                renderer.drawText(TextEncoding::utf8ToUtf32(numStr), numX, baselineY, numColor);
            }
            renderer.resetScissor();
        }

        renderer.setScissor(
            static_cast<int32_t>(std::floor(innerX)),
            static_cast<int32_t>(std::floor(singleLineMode_ ? y_ : innerY)),
            static_cast<uint32_t>(std::ceil(innerW)),
            static_cast<uint32_t>(std::ceil(innerH))
        );

        TextPos selStart{}, selEnd{};
        if (hasSelection_) {
            selStart = std::min(selAnchor_, caret_);
            selEnd = std::max(selAnchor_, caret_);
        }

        size_t blkMinRow = 0, blkMaxRow = 0, blkMinCol = 0, blkMaxCol = 0;
        if (blockSelectMode_) {
            blkMinRow = std::min(blockAnchor_.line, blockEnd_.line);
            blkMaxRow = std::max(blockAnchor_.line, blockEnd_.line);
            blkMinCol = std::min(blockAnchor_.col, blockEnd_.col);
            blkMaxCol = std::max(blockAnchor_.col, blockEnd_.col);
        }

        const bool caretVisible = focused_ && !inputLocked_ &&
            (std::fmod(currentTime - blinkEpoch_, kBlinkPeriodSec * 2.0) < kBlinkPeriodSec);

        for (size_t row = firstVisibleLine; row < lastVisibleLine; ++row) {
            const float lineY = innerY + static_cast<float>(row) * lineH - scrollY_;
            const float baselineY = lineY + ascent;
            const auto& line = lines_[row];

            // Read-only search match highlights (cannot be overwritten as a multi-selection)
            for (size_t mi = 0; mi < searchMatches_.size(); ++mi) {
                const SearchMatch& m = searchMatches_[mi];
                if (m.line == row && m.endCol > m.startCol) {
                    const float mx0 = innerX + static_cast<float>(m.startCol) * charW - scrollX_;
                    const float mw = static_cast<float>(m.endCol - m.startCol) * charW;
                    const bool isCurr = (static_cast<int>(mi) == currentSearchMatch_);
                    renderer.drawRect(mx0, lineY, mw, lineH,
                                      isCurr ? glm::vec4(0.85f, 0.55f, 0.15f, 0.55f)
                                             : glm::vec4(0.65f, 0.42f, 0.12f, 0.32f));
                }
            }

            if (blockSelectMode_) {
                if (row >= blkMinRow && row <= blkMaxRow) {
                    const size_t c0 = std::min(blkMinCol, line.size());
                    const size_t c1 = std::min(blkMaxCol, line.size());
                    if (c1 > c0) {
                        const float sx = innerX + static_cast<float>(c0) * charW - scrollX_;
                        const float sw = static_cast<float>(c1 - c0) * charW;
                        renderer.drawRect(sx, lineY, sw, lineH, selectionColor_);
                    }
                    if (caretVisible) {
                        const size_t cc = std::min(blockEnd_.col, line.size());
                        const float cx = innerX + static_cast<float>(cc) * charW - scrollX_;
                        renderer.drawRect(cx, lineY, charW, lineH, caretColor_);
                    }
                }
            } else {
                if (hasSelection_ && row >= selStart.line && row <= selEnd.line) {
                    const size_t c0 = (row == selStart.line) ? selStart.col : 0;
                    const size_t c1 = (row == selEnd.line) ? selEnd.col : (line.size() + 1);
                    if (c1 > c0) {
                        const float sx = innerX + static_cast<float>(c0) * charW - scrollX_;
                        const float sw = static_cast<float>(c1 - c0) * charW;
                        renderer.drawRect(sx, lineY, sw, lineH, selectionColor_);
                    }
                }

                for (const auto& ec : extraCursors_) {
                    if (ec.hasSelection) {
                        const TextPos es = std::min(ec.selAnchor, ec.caret);
                        const TextPos ee = std::max(ec.selAnchor, ec.caret);
                        if (row >= es.line && row <= ee.line) {
                            const size_t c0 = (row == es.line) ? es.col : 0;
                            const size_t c1 = (row == ee.line) ? ee.col : (line.size() + 1);
                            if (c1 > c0) {
                                const float sx = innerX + static_cast<float>(c0) * charW - scrollX_;
                                const float sw = static_cast<float>(c1 - c0) * charW;
                                renderer.drawRect(sx, lineY, sw, lineH, selectionColor_);
                            }
                        }
                    }
                }

                if (caretVisible && row == caret_.line) {
                    const float cx = innerX + static_cast<float>(caret_.col) * charW - scrollX_;
                    renderer.drawRect(cx, lineY, charW, lineH, caretColor_);
                }
                for (const auto& ec : extraCursors_) {
                    if (caretVisible && row == ec.caret.line) {
                        const float cx = innerX + static_cast<float>(ec.caret.col) * charW - scrollX_;
                        renderer.drawRect(cx, lineY, charW, lineH, caretColor_);
                    }
                }
            }

            for (size_t col = 0; col < line.size(); ++col) {
                const float gx = innerX + static_cast<float>(col) * charW - scrollX_;
                if (gx + charW < innerX || gx > innerX + innerW) continue;

                bool underCaret = false;
                if (caretVisible) {
                    if (blockSelectMode_) {
                        underCaret = (row >= blkMinRow && row <= blkMaxRow &&
                                      col == std::min(blockEnd_.col, line.size()));
                    } else {
                        underCaret = (row == caret_.line && col == caret_.col);
                        if (!underCaret) {
                            for (const auto& ec : extraCursors_) {
                                if (row == ec.caret.line && col == ec.caret.col) {
                                    underCaret = true;
                                    break;
                                }
                            }
                        }
                    }
                }
                const glm::vec4 color = underCaret ? caretTextColor_ : line[col].color;
                renderer.drawChar(static_cast<uint32_t>(line[col].ch), gx, baselineY, color);
            }
        }

        renderer.resetScissor();
    }

private:
    struct ExtraCursor {
        TextPos caret;
        TextPos selAnchor;
        bool hasSelection = false;
    };

    static constexpr double kBlinkPeriodSec = 0.53;
    static constexpr double kHighlightDebounceSec = 0.18;
    static constexpr size_t kMaxUndoDepth = 64;

    float x_ = 0.0f;
    float y_ = 0.0f;
    float width_ = 800.0f;
    float height_ = 500.0f;
    float padding_ = 16.0f;

    glm::vec4 bgColor_ = hexColor(0x2E0922);
    glm::vec4 borderColor_ = hexColor(0x52183F);
    glm::vec4 focusedBorderColor_ = hexColor(0x8C3270);
    glm::vec4 defaultTextColor_ = hexColor(0xFFFFFF);
    glm::vec4 activeColor_ = hexColor(0xFFFFFF);
    glm::vec4 selectionColor_ = glm::vec4(0.75f, 0.30f, 0.62f, 0.45f);
    glm::vec4 caretColor_ = hexColor(0xFFFFFF);
    glm::vec4 caretTextColor_ = hexColor(0x2E0922);

    std::vector<std::vector<ColoredChar>> lines_;
    TextPos caret_{ 0, 0 };
    TextPos selAnchor_{ 0, 0 };
    TextPos protectedPos_{ 0, 0 };
    bool hasProtectedPrefix_ = false;
    bool consoleMode_ = false;
    bool processRunning_ = false;
    bool singleLineMode_ = false;
    bool drawBorder_ = true;
    bool showLineNumbers_ = false;
    bool inputLocked_ = false;
    bool hasSelection_ = false;
    bool focused_ = true;
    bool dragging_ = false;
    bool modified_ = false;

    std::vector<ExtraCursor> extraCursors_;
    bool blockSelectMode_ = false;
    TextPos blockAnchor_{ 0, 0 };
    TextPos blockEnd_{ 0, 0 };
    std::deque<UndoSnapshot> undoStack_;

    float scrollX_ = 0.0f;
    float scrollY_ = 0.0f;
    double blinkEpoch_ = 0.0;

    std::vector<std::string> history_;
    size_t historyIndex_ = 0;

    SubmitCallback onSubmit_;
    SubmitCallback onProcessInput_;
    HotkeyCallback onHotkey_;
    ChangeCallback onChange_;
    std::vector<SearchMatch> searchMatches_;
    int currentSearchMatch_ = -1;
    std::shared_ptr<ILanguageSupport> langSupport_;
    std::shared_ptr<ICompletionProvider> completionProvider_;
    UICompletionPopup completionPopup_;
    std::string completionPrefix_;
    double mouseXLast_ = 0.0;
    double mouseYLast_ = 0.0;
    bool highlightDirty_ = false;

    void unindentSelectionOrLine() {
        size_t rStart = caret_.line;
        size_t rEnd = caret_.line;
        if (hasSelection_) {
            const TextPos s = std::min(selAnchor_, caret_);
            const TextPos e = std::max(selAnchor_, caret_);
            rStart = s.line;
            rEnd = (e.col == 0 && e.line > s.line) ? (e.line - 1) : e.line;
        }
        for (size_t r = rStart; r <= rEnd && r < lines_.size(); ++r) {
            auto& line = lines_[r];
            size_t removed = 0;
            if (!line.empty() && line[0].ch == U'\t') {
                line.erase(line.begin());
                removed = 1;
            } else {
                while (removed < 4 && removed < line.size() && line[removed].ch == U' ') {
                    ++removed;
                }
                if (removed > 0) {
                    line.erase(line.begin(), line.begin() + static_cast<ptrdiff_t>(removed));
                }
            }
            if (removed > 0) {
                if (caret_.line == r) caret_.col = (caret_.col >= removed) ? (caret_.col - removed) : 0;
                if (selAnchor_.line == r) selAnchor_.col = (selAnchor_.col >= removed) ? (selAnchor_.col - removed) : 0;
            }
        }
    }

    void indentSelectionLines() {
        const TextPos s = std::min(selAnchor_, caret_);
        const TextPos e = std::max(selAnchor_, caret_);
        const size_t rStart = s.line;
        const size_t rEnd = (e.col == 0 && e.line > s.line) ? (e.line - 1) : e.line;
        for (size_t r = rStart; r <= rEnd && r < lines_.size(); ++r) {
            auto& line = lines_[r];
            for (int k = 0; k < 4; ++k) {
                line.insert(line.begin(), { U' ', activeColor_ });
            }
            if (caret_.line == r) caret_.col += 4;
            if (selAnchor_.line == r) selAnchor_.col += 4;
        }
    }

    void triggerCompletion(const FontAtlas& atlas, bool explicitTrigger) {
        if (!completionProvider_ || consoleMode_) return;
        buildScratchLines();
        auto items = completionProvider_->getCompletions(
            scratchLines_, caret_.line, caret_.col, explicitTrigger, completionPrefix_);
        if (items.empty()) {
            completionPopup_.hide();
            return;
        }
        const float gW = gutterWidth(atlas);
        const float innerX = x_ + gW + padding_;
        const float innerY = y_ + padding_;
        const float anchorX = innerX + static_cast<float>(caret_.col) * atlas.charAdvance() - scrollX_;
        const float anchorY = innerY + static_cast<float>(caret_.line + 1) * atlas.lineHeight() - scrollY_;
        completionPopup_.show(std::move(items), anchorX, anchorY, y_, y_ + height_, x_ + width_, atlas);
    }

    void acceptCompletion(const CompletionItem& item, const FontAtlas& atlas, double currentTime) {
        pushUndo();
        const size_t eraseCount = std::min(completionPrefix_.size(), caret_.col);
        if (eraseCount > 0) {
            auto& line = lines_[caret_.line];
            line.erase(line.begin() + static_cast<ptrdiff_t>(caret_.col - eraseCount),
                       line.begin() + static_cast<ptrdiff_t>(caret_.col));
            caret_.col -= eraseCount;
        }

        // Preserve current line indentation for multi-line snippets
        std::u32string baseIndent;
        for (const auto& cc : lines_[caret_.line]) {
            if (cc.ch == U' ' || cc.ch == U'\t') baseIndent.push_back(cc.ch);
            else break;
        }

        const std::u32string insU32 = TextEncoding::utf8ToUtf32(item.insertText);
        TextPos finalCaret = caret_;
        bool hasPlaceholder = false;

        for (size_t i = 0; i < insU32.size(); ++i) {
            if (insU32[i] == U'$' && i + 1 < insU32.size() && insU32[i + 1] == U'0') {
                finalCaret = caret_;
                hasPlaceholder = true;
                ++i;
                continue;
            }
            if (insU32[i] == U'\n') {
                insertNewlineAtCaret();
                for (char32_t ic : baseIndent) insertCharAtCaret(ic, activeColor_);
            } else {
                insertCharAtCaret(insU32[i], activeColor_);
            }
        }
        if (hasPlaceholder) {
            caret_ = finalCaret;
        }
        clearSelection();
        completionPopup_.hide();
        modified_ = true;
        markHighlightDirty(currentTime);
        if (onChange_) onChange_();
        ensureCaretVisible(atlas);
    }
    double lastEditTime_ = 0.0;
    std::vector<std::u32string> scratchLines_;
    std::vector<std::vector<glm::vec4>> scratchColors_;

    void pushUndo() {
        UndoSnapshot snap;
        snap.lines.resize(lines_.size());
        for (size_t r = 0; r < lines_.size(); ++r) {
            snap.lines[r].reserve(lines_[r].size());
            for (const auto& cc : lines_[r]) snap.lines[r].push_back(cc.ch);
        }
        snap.caret = caret_;
        snap.selAnchor = selAnchor_;
        snap.hasSelection = hasSelection_;
        if (undoStack_.size() >= kMaxUndoDepth) {
            undoStack_.pop_front();
        }
        undoStack_.push_back(std::move(snap));
    }

    void undo(const FontAtlas& atlas) {
        if (undoStack_.empty()) return;
        UndoSnapshot snap = std::move(undoStack_.back());
        undoStack_.pop_back();

        lines_.resize(snap.lines.size());
        for (size_t r = 0; r < snap.lines.size(); ++r) {
            lines_[r].resize(snap.lines[r].size());
            for (size_t c = 0; c < snap.lines[r].size(); ++c) {
                lines_[r][c] = { snap.lines[r][c], defaultTextColor_ };
            }
        }
        caret_ = snap.caret;
        selAnchor_ = snap.selAnchor;
        hasSelection_ = snap.hasSelection;
        extraCursors_.clear();
        blockSelectMode_ = false;
        modified_ = true;
        highlightDirty_ = false;
        if (langSupport_) applySyntaxHighlight();
        if (onChange_) onChange_();
        ensureCaretVisible(atlas);
    }

    void markHighlightDirty(double currentTime) {
        if (!consoleMode_ && langSupport_) {
            highlightDirty_ = true;
            lastEditTime_ = currentTime;
        }
    }

    void buildScratchLines() {
        scratchLines_.resize(lines_.size());
        for (size_t r = 0; r < lines_.size(); ++r) {
            auto& dst = scratchLines_[r];
            dst.resize(lines_[r].size());
            for (size_t c = 0; c < lines_[r].size(); ++c) {
                dst[c] = lines_[r][c].ch;
            }
        }
    }

    void applySyntaxHighlight() {
        if (!langSupport_) return;
        buildScratchLines();
        langSupport_->highlightDocument(scratchLines_, scratchColors_, defaultTextColor_);
        const size_t nRows = std::min(lines_.size(), scratchColors_.size());
        for (size_t r = 0; r < nRows; ++r) {
            const size_t nCols = std::min(lines_[r].size(), scratchColors_[r].size());
            for (size_t c = 0; c < nCols; ++c) {
                lines_[r][c].color = scratchColors_[r][c];
            }
        }
    }

    float gutterWidth(const FontAtlas& atlas) const {
        if (!showLineNumbers_) return 0.0f;
        size_t n = std::max<size_t>(1, lines_.size());
        size_t digits = 0;
        while (n > 0) {
            ++digits;
            n /= 10;
        }
        digits = std::max<size_t>(3, digits);
        return std::round(static_cast<float>(digits) * atlas.charAdvance() + 20.0f);
    }

    float computeMaxScrollX(const FontAtlas& atlas) const {
        size_t maxCols = 0;
        for (const auto& line : lines_) {
            maxCols = std::max(maxCols, line.size());
        }
        const float viewW = std::max(0.0f, width_ - gutterWidth(atlas) - 2.0f * padding_);
        const float contentW = (static_cast<float>(maxCols) + 2.0f) * atlas.charAdvance();
        return std::max(0.0f, contentW - viewW);
    }

    void resetBlink(double currentTime) {
        blinkEpoch_ = currentTime;
    }

    void clearSelection() {
        selAnchor_ = caret_;
        hasSelection_ = false;
    }

    void snapCaretToEditable() {
        if (hasProtectedPrefix_ && caret_ < protectedPos_) {
            caret_ = { lines_.size() - 1, lines_.back().size() };
        }
    }

    void navigateHistory(int dir, const FontAtlas& atlas) {
        if (history_.empty()) return;
        if (dir < 0 && historyIndex_ > 0) {
            --historyIndex_;
            replaceEditableText(history_[historyIndex_], atlas);
        } else if (dir > 0) {
            if (historyIndex_ + 1 < history_.size()) {
                ++historyIndex_;
                replaceEditableText(history_[historyIndex_], atlas);
            } else {
                historyIndex_ = history_.size();
                replaceEditableText("", atlas);
            }
        }
    }

    TextPos screenToTextPos(double mx, double my, const FontAtlas& atlas) const {
        const float relX = static_cast<float>(mx) - (x_ + gutterWidth(atlas) + padding_) + scrollX_;
        const float relY = static_cast<float>(my) - (y_ + padding_) + scrollY_;

        const int rawRow = static_cast<int>(std::floor(relY / atlas.lineHeight()));
        const size_t row = static_cast<size_t>(std::clamp(rawRow, 0, static_cast<int>(lines_.size()) - 1));

        const int rawCol = static_cast<int>(std::floor(relX / atlas.charAdvance() + 0.35f));
        const size_t col = static_cast<size_t>(std::clamp(rawCol, 0, static_cast<int>(lines_[row].size())));
        return { row, col };
    }

    TextPos screenToBlockPos(double mx, double my, const FontAtlas& atlas) const {
        const float relX = static_cast<float>(mx) - (x_ + gutterWidth(atlas) + padding_) + scrollX_;
        const float relY = static_cast<float>(my) - (y_ + padding_) + scrollY_;

        const int rawRow = static_cast<int>(std::floor(relY / atlas.lineHeight()));
        const size_t row = static_cast<size_t>(std::clamp(rawRow, 0, static_cast<int>(lines_.size()) - 1));
        const int rawCol = static_cast<int>(std::floor(relX / atlas.charAdvance() + 0.35f));
        const size_t col = static_cast<size_t>(std::max(0, rawCol));
        return { row, col };
    }

    void handleBlockSelectKey(int key) {
        if (!blockSelectMode_) {
            blockAnchor_ = caret_;
            blockEnd_ = caret_;
            blockSelectMode_ = true;
            extraCursors_.clear();
            clearSelection();
        }
        if (key == GLFW_KEY_LEFT && blockEnd_.col > 0) --blockEnd_.col;
        else if (key == GLFW_KEY_RIGHT) ++blockEnd_.col;
        else if (key == GLFW_KEY_UP && blockEnd_.line > 0) --blockEnd_.line;
        else if (key == GLFW_KEY_DOWN && blockEnd_.line + 1 < lines_.size()) ++blockEnd_.line;
        else if (key == GLFW_KEY_HOME) blockEnd_.col = 0;
        else if (key == GLFW_KEY_END) blockEnd_.col = lines_[blockEnd_.line].size();

        caret_ = { blockEnd_.line, std::min(blockEnd_.col, lines_[blockEnd_.line].size()) };
    }

    void convertBlockSelectionToMultiCursor() {
        if (!blockSelectMode_) return;
        const size_t minRow = std::min(blockAnchor_.line, blockEnd_.line);
        const size_t maxRow = std::max(blockAnchor_.line, blockEnd_.line);
        const size_t minCol = std::min(blockAnchor_.col, blockEnd_.col);
        const size_t maxCol = std::max(blockAnchor_.col, blockEnd_.col);

        extraCursors_.clear();
        bool primarySet = false;
        for (size_t r = minRow; r <= maxRow; ++r) {
            const size_t c0 = std::min(minCol, lines_[r].size());
            const size_t c1 = std::min(maxCol, lines_[r].size());
            const TextPos anchor{ r, c0 };
            const TextPos cur{ r, c1 };
            if (!primarySet) {
                selAnchor_ = anchor;
                caret_ = cur;
                hasSelection_ = (c1 > c0);
                primarySet = true;
            } else {
                extraCursors_.push_back({ cur, anchor, c1 > c0 });
            }
        }
        blockSelectMode_ = false;
    }

    void selectAllMatchingOccurrences() {
        std::u32string needle;
        TextPos primaryStart{}, primaryEnd{};

        if (hasSelection_ && selAnchor_.line == caret_.line) {
            primaryStart = std::min(selAnchor_, caret_);
            primaryEnd = std::max(selAnchor_, caret_);
            for (size_t c = primaryStart.col; c < primaryEnd.col; ++c) {
                needle.push_back(lines_[primaryStart.line][c].ch);
            }
        } else {
            const auto& line = lines_[caret_.line];
            if (line.empty()) return;
            size_t s = std::min(caret_.col, line.size());
            if (s == line.size() && s > 0) --s;
            if (LangUtils::isIdentChar(line[s].ch)) {
                size_t e = s + 1;
                while (s > 0 && LangUtils::isIdentChar(line[s - 1].ch)) --s;
                while (e < line.size() && LangUtils::isIdentChar(line[e].ch)) ++e;
                primaryStart = { caret_.line, s };
                primaryEnd = { caret_.line, e };
                for (size_t c = s; c < e; ++c) needle.push_back(line[c].ch);
            } else if (line[s].ch != U' ' && line[s].ch != U'\t') {
                primaryStart = { caret_.line, s };
                primaryEnd = { caret_.line, s + 1 };
                needle.push_back(line[s].ch);
            }
        }

        if (needle.empty()) return;

        selAnchor_ = primaryStart;
        caret_ = primaryEnd;
        hasSelection_ = true;
        extraCursors_.clear();
        blockSelectMode_ = false;

        for (size_t r = 0; r < lines_.size(); ++r) {
            const auto& line = lines_[r];
            if (line.size() < needle.size()) continue;
            for (size_t c = 0; c + needle.size() <= line.size(); ) {
                bool match = true;
                for (size_t k = 0; k < needle.size(); ++k) {
                    if (line[c + k].ch != needle[k]) { match = false; break; }
                }
                if (match) {
                    const TextPos mStart{ r, c };
                    const TextPos mEnd{ r, c + needle.size() };
                    if (mStart != primaryStart) {
                        extraCursors_.push_back({ mEnd, mStart, true });
                    }
                    c += needle.size();
                } else {
                    ++c;
                }
            }
        }
    }

    struct IndexedCursor {
        size_t id; // 0 = primary, 1..N = extraCursors_[id-1]
        TextPos caret;
        TextPos selAnchor;
        bool hasSelection;
    };

    std::vector<IndexedCursor> collectSortedCursorsDesc() const {
        std::vector<IndexedCursor> all;
        all.reserve(1 + extraCursors_.size());
        all.push_back({ 0, caret_, selAnchor_, hasSelection_ });
        for (size_t i = 0; i < extraCursors_.size(); ++i) {
            all.push_back({ i + 1, extraCursors_[i].caret, extraCursors_[i].selAnchor, extraCursors_[i].hasSelection });
        }
        std::sort(all.begin(), all.end(), [](const IndexedCursor& a, const IndexedCursor& b) {
            const TextPos pa = a.hasSelection ? std::min(a.selAnchor, a.caret) : a.caret;
            const TextPos pb = b.hasSelection ? std::min(b.selAnchor, b.caret) : b.caret;
            return pb < pa;
        });
        return all;
    }

    void writeBackCursors(const std::vector<IndexedCursor>& all) {
        for (const auto& ic : all) {
            if (ic.id == 0) {
                caret_ = ic.caret;
                selAnchor_ = ic.selAnchor;
                hasSelection_ = ic.hasSelection;
            } else {
                extraCursors_[ic.id - 1] = { ic.caret, ic.selAnchor, ic.hasSelection };
            }
        }
    }

    void applyMultiCursorChar(char32_t ch) {
        auto all = collectSortedCursorsDesc();
        for (auto& ic : all) {
            if (ic.hasSelection) {
                const TextPos s = std::min(ic.selAnchor, ic.caret);
                const TextPos e = std::max(ic.selAnchor, ic.caret);
                deleteRange(s, e);
                ic.caret = s;
                ic.hasSelection = false;
            }
            auto& line = lines_[ic.caret.line];
            line.insert(line.begin() + static_cast<ptrdiff_t>(ic.caret.col), { ch, activeColor_ });
            ++ic.caret.col;
            ic.selAnchor = ic.caret;
        }
        writeBackCursors(all);
    }

    void applyMultiCursorBackspace(bool deleteWhenEmpty) {
        auto all = collectSortedCursorsDesc();
        for (auto& ic : all) {
            if (ic.hasSelection) {
                const TextPos s = std::min(ic.selAnchor, ic.caret);
                const TextPos e = std::max(ic.selAnchor, ic.caret);
                deleteRange(s, e);
                ic.caret = s;
                ic.hasSelection = false;
            } else if (deleteWhenEmpty) {
                if (ic.caret.col > 0) {
                    auto& line = lines_[ic.caret.line];
                    line.erase(line.begin() + static_cast<ptrdiff_t>(ic.caret.col - 1));
                    --ic.caret.col;
                } else if (ic.caret.line > 0) {
                    const size_t prevLen = lines_[ic.caret.line - 1].size();
                    auto& prev = lines_[ic.caret.line - 1];
                    auto& curr = lines_[ic.caret.line];
                    prev.insert(prev.end(), curr.begin(), curr.end());
                    lines_.erase(lines_.begin() + static_cast<ptrdiff_t>(ic.caret.line));
                    --ic.caret.line;
                    ic.caret.col = prevLen;
                }
            }
            ic.selAnchor = ic.caret;
        }
        writeBackCursors(all);
    }

    void applyMultiCursorDelete() {
        auto all = collectSortedCursorsDesc();
        for (auto& ic : all) {
            if (ic.hasSelection) {
                const TextPos s = std::min(ic.selAnchor, ic.caret);
                const TextPos e = std::max(ic.selAnchor, ic.caret);
                deleteRange(s, e);
                ic.caret = s;
                ic.hasSelection = false;
            } else {
                auto& line = lines_[ic.caret.line];
                if (ic.caret.col < line.size()) {
                    line.erase(line.begin() + static_cast<ptrdiff_t>(ic.caret.col));
                } else if (ic.caret.line + 1 < lines_.size()) {
                    auto& next = lines_[ic.caret.line + 1];
                    line.insert(line.end(), next.begin(), next.end());
                    lines_.erase(lines_.begin() + static_cast<ptrdiff_t>(ic.caret.line + 1));
                }
            }
            ic.selAnchor = ic.caret;
        }
        writeBackCursors(all);
    }

    void applyMultiCursorNewline() {
        auto all = collectSortedCursorsDesc();
        for (auto& ic : all) {
            if (ic.hasSelection) {
                const TextPos s = std::min(ic.selAnchor, ic.caret);
                const TextPos e = std::max(ic.selAnchor, ic.caret);
                deleteRange(s, e);
                ic.caret = s;
                ic.hasSelection = false;
            }
            auto& line = lines_[ic.caret.line];
            std::vector<ColoredChar> tail(
                line.begin() + static_cast<ptrdiff_t>(ic.caret.col),
                line.end()
            );
            line.erase(line.begin() + static_cast<ptrdiff_t>(ic.caret.col), line.end());
            lines_.insert(lines_.begin() + static_cast<ptrdiff_t>(ic.caret.line + 1), std::move(tail));
            ++ic.caret.line;
            ic.caret.col = 0;
            ic.selAnchor = ic.caret;
        }
        writeBackCursors(all);
    }

    void toggleComment(double currentTime) {
        if (!langSupport_) return;
        const CommentStyle style = langSupport_->commentStyle();
        if (style.linePrefix.empty() && style.blockStart.empty()) return;

        pushUndo();

        const std::u32string linePref = TextEncoding::utf8ToUtf32(style.linePrefix);
        const std::u32string blkStart = TextEncoding::utf8ToUtf32(style.blockStart);
        const std::u32string blkEnd = TextEncoding::utf8ToUtf32(style.blockEnd);

        const TextPos selS = hasSelection_ ? std::min(selAnchor_, caret_) : caret_;
        const TextPos selE = hasSelection_ ? std::max(selAnchor_, caret_) : caret_;

        const bool isPartialSingleLine =
            hasSelection_ && selS.line == selE.line &&
            (selS.col > 0 || selE.col < lines_[selS.line].size());

        // Inline block comment for partial selection (when supported by language)
        if ((isPartialSingleLine || style.linePrefix.empty()) && !blkStart.empty() && !blkEnd.empty()) {
            if (hasSelection_ && selS.line == selE.line) {
                auto& line = lines_[selS.line];
                const size_t len = selE.col - selS.col;
                bool wrapped = len >= blkStart.size() + blkEnd.size();
                if (wrapped) {
                    for (size_t k = 0; k < blkStart.size(); ++k) {
                        if (line[selS.col + k].ch != blkStart[k]) { wrapped = false; break; }
                    }
                    for (size_t k = 0; wrapped && k < blkEnd.size(); ++k) {
                        if (line[selE.col - blkEnd.size() + k].ch != blkEnd[k]) { wrapped = false; break; }
                    }
                }
                if (wrapped) {
                    line.erase(line.begin() + static_cast<ptrdiff_t>(selE.col - blkEnd.size()),
                               line.begin() + static_cast<ptrdiff_t>(selE.col));
                    line.erase(line.begin() + static_cast<ptrdiff_t>(selS.col),
                               line.begin() + static_cast<ptrdiff_t>(selS.col + blkStart.size()));
                    selAnchor_ = selS;
                    caret_ = { selS.line, selE.col - blkStart.size() - blkEnd.size() };
                } else {
                    for (size_t k = 0; k < blkEnd.size(); ++k) {
                        line.insert(line.begin() + static_cast<ptrdiff_t>(selE.col + k), { blkEnd[k], activeColor_ });
                    }
                    for (size_t k = 0; k < blkStart.size(); ++k) {
                        line.insert(line.begin() + static_cast<ptrdiff_t>(selS.col + k), { blkStart[k], activeColor_ });
                    }
                    selAnchor_ = selS;
                    caret_ = { selS.line, selE.col + blkStart.size() + blkEnd.size() };
                }
                modified_ = true;
                markHighlightDirty(currentTime);
                return;
            }
        }

        if (linePref.empty()) {
            // Line-level fallback using block comments (e.g. HTML/XML/CSS without selection)
            auto& line = lines_[caret_.line];
            size_t ws = 0;
            while (ws < line.size() && (line[ws].ch == U' ' || line[ws].ch == U'\t')) ++ws;
            bool wrapped = (line.size() >= ws + blkStart.size() + blkEnd.size());
            if (wrapped) {
                for (size_t k = 0; k < blkStart.size(); ++k) {
                    if (line[ws + k].ch != blkStart[k]) { wrapped = false; break; }
                }
                for (size_t k = 0; wrapped && k < blkEnd.size(); ++k) {
                    if (line[line.size() - blkEnd.size() + k].ch != blkEnd[k]) { wrapped = false; break; }
                }
            }
            if (wrapped) {
                line.erase(line.end() - static_cast<ptrdiff_t>(blkEnd.size()), line.end());
                line.erase(line.begin() + static_cast<ptrdiff_t>(ws),
                           line.begin() + static_cast<ptrdiff_t>(ws + blkStart.size()));
            } else {
                for (char32_t c : blkEnd) line.push_back({ c, activeColor_ });
                for (size_t k = 0; k < blkStart.size(); ++k) {
                    line.insert(line.begin() + static_cast<ptrdiff_t>(ws + k), { blkStart[k], activeColor_ });
                }
            }
            modified_ = true;
            markHighlightDirty(currentTime);
            return;
        }

        size_t rStart = selS.line;
        size_t rEnd = selE.line;
        if (hasSelection_ && selE.col == 0 && rEnd > rStart) {
            --rEnd;
        }

        bool allCommented = true;
        bool anyNonEmpty = false;
        size_t minIndent = std::string::npos;

        for (size_t r = rStart; r <= rEnd; ++r) {
            const auto& l = lines_[r];
            size_t ws = 0;
            while (ws < l.size() && (l[ws].ch == U' ' || l[ws].ch == U'\t')) ++ws;
            if (ws == l.size()) continue;
            anyNonEmpty = true;
            minIndent = std::min(minIndent, ws);
            if (l.size() < ws + linePref.size()) {
                allCommented = false;
            } else {
                for (size_t k = 0; k < linePref.size(); ++k) {
                    if (l[ws + k].ch != linePref[k]) { allCommented = false; break; }
                }
            }
        }
        if (!anyNonEmpty) minIndent = 0;

        for (size_t r = rStart; r <= rEnd; ++r) {
            auto& l = lines_[r];
            size_t ws = 0;
            while (ws < l.size() && (l[ws].ch == U' ' || l[ws].ch == U'\t')) ++ws;
            if (ws == l.size() && anyNonEmpty) continue;

            if (allCommented) {
                size_t removeLen = linePref.size();
                if (ws + removeLen < l.size() && l[ws + removeLen].ch == U' ') ++removeLen;
                l.erase(l.begin() + static_cast<ptrdiff_t>(ws),
                        l.begin() + static_cast<ptrdiff_t>(ws + removeLen));
                if (caret_.line == r && caret_.col > ws) {
                    caret_.col = (caret_.col >= ws + removeLen) ? (caret_.col - removeLen) : ws;
                }
            } else {
                const size_t insCol = std::min(minIndent, l.size());
                for (size_t k = 0; k < linePref.size(); ++k) {
                    l.insert(l.begin() + static_cast<ptrdiff_t>(insCol + k), { linePref[k], activeColor_ });
                }
                l.insert(l.begin() + static_cast<ptrdiff_t>(insCol + linePref.size()), { U' ', activeColor_ });
                if (caret_.line == r && caret_.col >= insCol) {
                    caret_.col += linePref.size() + 1;
                }
            }
        }

        modified_ = true;
        markHighlightDirty(currentTime);
    }

    void insertSmartNewlineAtCaret() {
        const auto& line = lines_[caret_.line];
        std::u32string baseIndent;
        for (size_t i = 0; i < caret_.col && i < line.size(); ++i) {
            if (line[i].ch == U' ' || line[i].ch == U'\t') {
                baseIndent.push_back(line[i].ch);
            } else {
                break;
            }
        }

        std::u32string before;
        before.reserve(caret_.col);
        for (size_t i = 0; i < caret_.col; ++i) before.push_back(line[i].ch);

        std::u32string after;
        after.reserve(line.size() - caret_.col);
        for (size_t i = caret_.col; i < line.size(); ++i) after.push_back(line[i].ch);

        const bool usesTabs = (baseIndent.find(U'\t') != std::u32string::npos);
        const std::u32string indentUnit = usesTabs ? std::u32string(U"\t") : std::u32string(U"    ");

        const bool betweenPair = langSupport_ && langSupport_->supportsAutoIndent() &&
                                 langSupport_->isBetweenIndentPair(before, after);
        const bool increaseIndent = langSupport_ && langSupport_->supportsAutoIndent() &&
                                    langSupport_->shouldIncreaseIndent(before);

        insertNewlineAtCaret();
        if (betweenPair) {
            const std::u32string innerIndent = baseIndent + indentUnit;
            for (char32_t c : innerIndent) insertCharAtCaret(c, activeColor_);
            const TextPos savedCaret = caret_;
            insertNewlineAtCaret();
            for (char32_t c : baseIndent) insertCharAtCaret(c, activeColor_);
            caret_ = savedCaret;
        } else {
            const std::u32string nextIndent = increaseIndent ? (baseIndent + indentUnit) : baseIndent;
            for (char32_t c : nextIndent) insertCharAtCaret(c, activeColor_);
        }
    }

    void ensureCaretVisible(const FontAtlas& atlas) {
        const float viewW = std::max(1.0f, width_ - gutterWidth(atlas) - 2.0f * padding_);
        const float viewH = std::max(1.0f, height_ - 2.0f * padding_);
        const float charW = atlas.charAdvance();
        const float lineH = atlas.lineHeight();

        const float cx = static_cast<float>(caret_.col) * charW;
        if (cx < scrollX_) {
            scrollX_ = cx;
        } else if (cx + charW > scrollX_ + viewW) {
            scrollX_ = cx + charW - viewW;
        }

        if (!singleLineMode_) {
            const float cy = static_cast<float>(caret_.line) * lineH;
            if (cy < scrollY_) {
                scrollY_ = cy;
            } else if (cy + lineH > scrollY_ + viewH) {
                scrollY_ = cy + lineH - viewH;
            }
        } else {
            scrollY_ = 0.0f;
        }
    }

    void moveCaretTo(TextPos pos, bool extendSelection) {
        if (!extendSelection && hasProtectedPrefix_ && pos < protectedPos_) {
            pos = protectedPos_;
        }
        if (extendSelection) {
            if (!hasSelection_) selAnchor_ = caret_;
            caret_ = pos;
            hasSelection_ = (caret_ != selAnchor_);
        } else {
            caret_ = pos;
            clearSelection();
        }
    }

    static bool isWordChar(char32_t ch) {
        return ch != U' ' && ch != U'\t';
    }

    void moveCaretHorizontal(int dir, bool byWord, bool extendSelection) {
        TextPos pos = caret_;
        if (dir < 0) {
            if (byWord) {
                if (pos.col == 0 && pos.line > 0) {
                    --pos.line;
                    pos.col = lines_[pos.line].size();
                } else {
                    while (pos.col > 0 && !isWordChar(lines_[pos.line][pos.col - 1].ch)) --pos.col;
                    while (pos.col > 0 && isWordChar(lines_[pos.line][pos.col - 1].ch)) --pos.col;
                }
            } else {
                if (pos.col > 0) {
                    --pos.col;
                } else if (pos.line > 0) {
                    --pos.line;
                    pos.col = lines_[pos.line].size();
                }
            }
        } else {
            const size_t lineLen = lines_[pos.line].size();
            if (byWord) {
                if (pos.col >= lineLen && pos.line + 1 < lines_.size()) {
                    ++pos.line;
                    pos.col = 0;
                } else {
                    while (pos.col < lineLen && isWordChar(lines_[pos.line][pos.col].ch)) ++pos.col;
                    while (pos.col < lineLen && !isWordChar(lines_[pos.line][pos.col].ch)) ++pos.col;
                }
            } else {
                if (pos.col < lineLen) {
                    ++pos.col;
                } else if (pos.line + 1 < lines_.size()) {
                    ++pos.line;
                    pos.col = 0;
                }
            }
        }
        moveCaretTo(pos, extendSelection);
    }

    void moveCaretVertical(int dir, bool extendSelection) {
        TextPos pos = caret_;
        if (dir < 0 && pos.line > 0) {
            --pos.line;
            pos.col = std::min(pos.col, lines_[pos.line].size());
        } else if (dir > 0 && pos.line + 1 < lines_.size()) {
            ++pos.line;
            pos.col = std::min(pos.col, lines_[pos.line].size());
        }
        moveCaretTo(pos, extendSelection);
    }

    void insertCharAtCaret(char32_t ch, const glm::vec4& color) {
        auto& line = lines_[caret_.line];
        line.insert(line.begin() + static_cast<ptrdiff_t>(caret_.col), { ch, color });
        ++caret_.col;
    }

    void insertNewlineAtCaret() {
        auto& line = lines_[caret_.line];
        std::vector<ColoredChar> tail(
            line.begin() + static_cast<ptrdiff_t>(caret_.col),
            line.end()
        );
        line.erase(line.begin() + static_cast<ptrdiff_t>(caret_.col), line.end());
        lines_.insert(lines_.begin() + static_cast<ptrdiff_t>(caret_.line + 1), std::move(tail));
        ++caret_.line;
        caret_.col = 0;
    }

    void backspaceAtCaret() {
        if (caret_.col > 0) {
            auto& line = lines_[caret_.line];
            line.erase(line.begin() + static_cast<ptrdiff_t>(caret_.col - 1));
            --caret_.col;
        } else if (caret_.line > 0) {
            const size_t prevLen = lines_[caret_.line - 1].size();
            auto& prev = lines_[caret_.line - 1];
            auto& curr = lines_[caret_.line];
            prev.insert(prev.end(), curr.begin(), curr.end());
            lines_.erase(lines_.begin() + static_cast<ptrdiff_t>(caret_.line));
            --caret_.line;
            caret_.col = prevLen;
        }
    }

    void deleteAtCaret() {
        auto& line = lines_[caret_.line];
        if (caret_.col < line.size()) {
            line.erase(line.begin() + static_cast<ptrdiff_t>(caret_.col));
        } else if (caret_.line + 1 < lines_.size()) {
            auto& next = lines_[caret_.line + 1];
            line.insert(line.end(), next.begin(), next.end());
            lines_.erase(lines_.begin() + static_cast<ptrdiff_t>(caret_.line + 1));
        }
    }

    void deleteRange(TextPos start, TextPos end) {
        if (!(start < end)) return;
        if (start.line == end.line) {
            auto& line = lines_[start.line];
            line.erase(
                line.begin() + static_cast<ptrdiff_t>(start.col),
                line.begin() + static_cast<ptrdiff_t>(end.col)
            );
        } else {
            auto& first = lines_[start.line];
            auto& last = lines_[end.line];
            first.erase(first.begin() + static_cast<ptrdiff_t>(start.col), first.end());
            first.insert(first.end(), last.begin() + static_cast<ptrdiff_t>(end.col), last.end());
            lines_.erase(
                lines_.begin() + static_cast<ptrdiff_t>(start.line + 1),
                lines_.begin() + static_cast<ptrdiff_t>(end.line + 1)
            );
        }
    }

    void deleteEditableSelection() {
        if (!hasSelection_) return;
        TextPos start = std::min(selAnchor_, caret_);
        TextPos end = std::max(selAnchor_, caret_);
        if (hasProtectedPrefix_) {
            if (end <= protectedPos_) {
                caret_ = protectedPos_;
                clearSelection();
                return;
            }
            if (start < protectedPos_) {
                start = protectedPos_;
            }
        }
        deleteRange(start, end);
        caret_ = start;
        clearSelection();
    }

    std::string extractRangeUtf8(TextPos start, TextPos end) const {
        if (!(start < end)) return {};
        std::u32string out;
        for (size_t row = start.line; row <= end.line; ++row) {
            const auto& line = lines_[row];
            const size_t c0 = (row == start.line) ? start.col : 0;
            const size_t c1 = (row == end.line) ? end.col : line.size();
            for (size_t col = c0; col < c1; ++col) {
                out.push_back(line[col].ch);
            }
            if (row < end.line) out.push_back(U'\n');
        }
        return TextEncoding::utf32ToUtf8(out);
    }

    std::string getSelectedUtf8() const {
        if (blockSelectMode_) {
            const size_t minRow = std::min(blockAnchor_.line, blockEnd_.line);
            const size_t maxRow = std::max(blockAnchor_.line, blockEnd_.line);
            const size_t minCol = std::min(blockAnchor_.col, blockEnd_.col);
            const size_t maxCol = std::max(blockAnchor_.col, blockEnd_.col);
            std::u32string out;
            for (size_t r = minRow; r <= maxRow; ++r) {
                const auto& line = lines_[r];
                const size_t c0 = std::min(minCol, line.size());
                const size_t c1 = std::min(maxCol, line.size());
                for (size_t c = c0; c < c1; ++c) out.push_back(line[c].ch);
                if (r < maxRow) out.push_back(U'\n');
            }
            return TextEncoding::utf32ToUtf8(out);
        }
        if (!hasSelection_) return {};
        return extractRangeUtf8(std::min(selAnchor_, caret_), std::max(selAnchor_, caret_));
    }

    void copyToClipboard(GLFWwindow* window) const {
        if (!hasSelection_ && !blockSelectMode_) return;
        const std::string utf8 = getSelectedUtf8();
        if (!utf8.empty()) {
            glfwSetClipboardString(window, utf8.c_str());
        }
    }

    void pasteFromClipboard(GLFWwindow* window, const FontAtlas& atlas, double currentTime) {
        const char* clip = glfwGetClipboardString(window);
        if (!clip || *clip == '\0') return;

        if (!consoleMode_) pushUndo();
        if (blockSelectMode_) convertBlockSelectionToMultiCursor();

        if (!consoleMode_ && !extraCursors_.empty()) {
            const std::u32string text = TextEncoding::utf8ToUtf32(clip);
            auto all = collectSortedCursorsDesc();
            for (auto& ic : all) {
                if (ic.hasSelection) {
                    const TextPos s = std::min(ic.selAnchor, ic.caret);
                    const TextPos e = std::max(ic.selAnchor, ic.caret);
                    deleteRange(s, e);
                    ic.caret = s;
                    ic.hasSelection = false;
                }
                for (char32_t cp : text) {
                    if (cp == U'\r') continue;
                    if (cp == U'\n') {
                        auto& line = lines_[ic.caret.line];
                        std::vector<ColoredChar> tail(line.begin() + static_cast<ptrdiff_t>(ic.caret.col), line.end());
                        line.erase(line.begin() + static_cast<ptrdiff_t>(ic.caret.col), line.end());
                        lines_.insert(lines_.begin() + static_cast<ptrdiff_t>(ic.caret.line + 1), std::move(tail));
                        ++ic.caret.line;
                        ic.caret.col = 0;
                    } else if (cp >= 0x20) {
                        auto& line = lines_[ic.caret.line];
                        line.insert(line.begin() + static_cast<ptrdiff_t>(ic.caret.col), { cp, activeColor_ });
                        ++ic.caret.col;
                    }
                }
                ic.selAnchor = ic.caret;
            }
            writeBackCursors(all);
            modified_ = true;
            markHighlightDirty(currentTime);
            ensureCaretVisible(atlas);
            resetBlink(currentTime);
            return;
        }

        if (consoleMode_ && processRunning_) {
            std::string normalized;
            normalized.reserve(std::strlen(clip) + 8);
            for (const char* p = clip; *p; ++p) {
                if (*p == '\r') {
                    normalized.push_back('\r');
                    if (*(p + 1) == '\n') ++p;
                } else if (*p == '\n') {
                    normalized.push_back('\r');
                } else {
                    normalized.push_back(*p);
                }
            }
            if (onProcessInput_) onProcessInput_(normalized);
            resetBlink(currentTime);
            return;
        }

        snapCaretToEditable();
        deleteEditableSelection();
        const std::u32string text = TextEncoding::utf8ToUtf32(clip);
        for (char32_t cp : text) {
            if (cp == U'\r') continue;
            if (cp == U'\n') {
                if (!consoleMode_) insertNewlineAtCaret();
                else insertCharAtCaret(U' ', activeColor_);
            } else if (cp == U'\t') {
                for (int i = 0; i < 4; ++i) {
                    insertCharAtCaret(U' ', activeColor_);
                }
            } else if (cp >= 0x20) {
                insertCharAtCaret(cp, activeColor_);
            }
        }
        modified_ = true;
        markHighlightDirty(currentTime);
        rehighlightConsoleInput();
        if (onChange_) onChange_();
        ensureCaretVisible(atlas);
        resetBlink(currentTime);
    }

    void rehighlightConsoleInput() {
        if (!consoleMode_ || !hasProtectedPrefix_) return;
        if (protectedPos_.line >= lines_.size()) return;
        auto& line = lines_[protectedPos_.line];
        const size_t startCol = std::min(protectedPos_.col, line.size());
        const size_t n = line.size();
        if (startCol >= n) return;

        const glm::vec4 colCmd = hexColor(0x50FA7B);
        const glm::vec4 colArg = hexColor(0xFFFFFF);
        const glm::vec4 colFlag = hexColor(0xFFB86C);
        const glm::vec4 colStr = hexColor(0xF1FA8C);
        const glm::vec4 colOp = hexColor(0xFF79C6);
        const glm::vec4 colVar = hexColor(0xBD93F9);

        bool expectCommand = true;
        size_t i = startCol;
        while (i < n) {
            const char32_t c = line[i].ch;
            if (c == U' ' || c == U'\t') {
                line[i].color = colArg;
                ++i;
                continue;
            }

            if (c == U'|' || c == U'&' || c == U';' || c == U'>' || c == U'<') {
                while (i < n && (line[i].ch == U'|' || line[i].ch == U'&' ||
                                 line[i].ch == U';' || line[i].ch == U'>' || line[i].ch == U'<')) {
                    line[i].color = colOp;
                    ++i;
                }
                expectCommand = true;
                continue;
            }

            if (c == U'"' || c == U'\'') {
                const char32_t quote = c;
                line[i].color = colStr;
                ++i;
                while (i < n && line[i].ch != quote) {
                    line[i].color = colStr;
                    ++i;
                }
                if (i < n) {
                    line[i].color = colStr;
                    ++i;
                }
                expectCommand = false;
                continue;
            }

            const size_t tokStart = i;
            while (i < n) {
                const char32_t tc = line[i].ch;
                if (tc == U' ' || tc == U'\t' || tc == U'|' || tc == U'&' ||
                    tc == U';' || tc == U'>' || tc == U'<') {
                    break;
                }
                ++i;
            }

            glm::vec4 tokColor = colArg;
            if (expectCommand) {
                tokColor = colCmd;
                expectCommand = false;
            } else if (line[tokStart].ch == U'-' || line[tokStart].ch == U'/') {
                tokColor = colFlag;
            } else if (line[tokStart].ch == U'$' ||
                       (line[tokStart].ch == U'%' && i - tokStart > 2 && line[i - 1].ch == U'%')) {
                tokColor = colVar;
            }

            for (size_t k = tokStart; k < i; ++k) {
                line[k].color = tokColor;
            }
        }
    }
};
