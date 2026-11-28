#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Linear-time Thompson NFA regex engine for UTF-32 text (avoids std::regex backtracking).
class FastRegex {
public:
    struct Match {
        size_t start = 0;
        size_t end = 0;
    };

    bool compile(std::u32string_view pattern, bool caseSensitive) {
        states_.clear();
        caseSensitive_ = caseSensitive;
        valid_ = false;
        anchoredStart_ = false;
        anchoredEnd_ = false;
        if (pattern.empty()) return false;

        std::u32string_view pat = pattern;
        if (!pat.empty() && pat.front() == U'^') {
            anchoredStart_ = true;
            pat.remove_prefix(1);
        }
        if (!pat.empty() && pat.back() == U'$' && (pat.size() < 2 || pat[pat.size() - 2] != U'\\')) {
            anchoredEnd_ = true;
            pat.remove_suffix(1);
        }

        size_t pos = 0;
        Frag root = parseAlternation(pat, pos);
        if (!root.valid || pos != pat.size()) {
            states_.clear();
            return false;
        }

        const int matchState = addState(Op::Match);
        patch(root.out, matchState);
        startState_ = root.start;
        valid_ = true;
        return true;
    }

    bool isValid() const { return valid_; }

    std::vector<Match> findAll(std::u32string_view text) const {
        std::vector<Match> results;
        if (!valid_) return results;

        const size_t n = text.size();
        size_t pos = 0;
        while (pos <= n) {
            if (anchoredStart_ && pos > 0) break;
            const size_t endPos = matchAt(text, pos);
            if (endPos != npos) {
                if (!anchoredEnd_ || endPos == n) {
                    results.push_back({ pos, endPos });
                }
                pos = (endPos > pos) ? endPos : (pos + 1);
            } else {
                ++pos;
            }
        }
        return results;
    }

private:
    static constexpr size_t npos = static_cast<size_t>(-1);

    enum class Op {
        Char,
        Any,
        Class,
        Digit,
        NonDigit,
        Word,
        NonWord,
        Space,
        NonSpace,
        Split,
        Match
    };

    struct CharRange {
        char32_t lo;
        char32_t hi;
    };

    struct State {
        Op op = Op::Match;
        char32_t ch = 0;
        bool negated = false;
        std::vector<CharRange> ranges;
        int out = -1;
        int out1 = -1;
        uint32_t lastList = 0;
    };

    struct Frag {
        int start = -1;
        std::vector<int*> out;
        bool valid = false;
    };

    std::vector<State> states_;
    int startState_ = -1;
    bool caseSensitive_ = true;
    bool anchoredStart_ = false;
    bool anchoredEnd_ = false;
    bool valid_ = false;

    static char32_t toLowerU32(char32_t c) {
        if (c >= U'A' && c <= U'Z') return c + (U'a' - U'A');
        if (c >= 0x0410 && c <= 0x042F) return c + 0x20; // Cyrillic А-Я
        if (c == 0x0401) return 0x0451; // Ё -> ё
        return c;
    }

    static bool isWordU32(char32_t c) {
        return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') ||
               (c >= U'0' && c <= U'9') || c == U'_' ||
               (c >= 0x0400 && c <= 0x04FF);
    }

    static bool isSpaceU32(char32_t c) {
        return c == U' ' || c == U'\t' || c == U'\r' || c == U'\n';
    }

    int addState(Op op) {
        states_.push_back(State{});
        states_.back().op = op;
        return static_cast<int>(states_.size()) - 1;
    }

    static void patch(std::vector<int*>& list, int target) {
        for (int* p : list) {
            *p = target;
        }
    }

    static std::vector<int*> append(std::vector<int*> a, const std::vector<int*>& b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    }

    // Note: pointers into states_ would invalidate on push_back!
    // Use (stateIndex, field: 0=out, 1=out1) pairs instead of raw int*!
    // Let's keep a clean PatchRef vector by overriding internal helpers below.
    struct PatchRef {
        int stateIdx;
        int field; // 0 = out, 1 = out1
    };

    struct SafeFrag {
        int start = -1;
        std::vector<PatchRef> out;
        bool valid = false;
    };

    void patchSafe(const std::vector<PatchRef>& refs, int target) {
        for (const auto& r : refs) {
            if (r.field == 0) states_[static_cast<size_t>(r.stateIdx)].out = target;
            else states_[static_cast<size_t>(r.stateIdx)].out1 = target;
        }
    }

    static std::vector<PatchRef> appendSafe(std::vector<PatchRef> a, const std::vector<PatchRef>& b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    }

    Frag parseAlternation(std::u32string_view pat, size_t& pos) {
        SafeFrag left = parseConcat(pat, pos);
        if (!left.valid) return {};

        while (pos < pat.size() && pat[pos] == U'|') {
            ++pos;
            SafeFrag right = parseConcat(pat, pos);
            if (!right.valid) return {};
            const int s = addState(Op::Split);
            states_[static_cast<size_t>(s)].out = left.start;
            states_[static_cast<size_t>(s)].out1 = right.start;
            left.start = s;
            left.out = appendSafe(std::move(left.out), right.out);
        }

        // Convert SafeFrag -> Frag only at the very end when states_ won't reallocate
        Frag f;
        f.start = left.start;
        f.valid = true;
        for (const auto& r : left.out) {
            f.out.push_back(r.field == 0 ? &states_[static_cast<size_t>(r.stateIdx)].out
                                         : &states_[static_cast<size_t>(r.stateIdx)].out1);
        }
        return f;
    }

    SafeFrag parseConcat(std::u32string_view pat, size_t& pos) {
        SafeFrag acc;
        bool hasAny = false;

        while (pos < pat.size() && pat[pos] != U'|' && pat[pos] != U')') {
            SafeFrag atom = parseQuantified(pat, pos);
            if (!atom.valid) return {};
            if (!hasAny) {
                acc = std::move(atom);
                hasAny = true;
            } else {
                patchSafe(acc.out, atom.start);
                acc.out = std::move(atom.out);
            }
        }

        if (!hasAny) {
            const int s = addState(Op::Split);
            acc.start = s;
            acc.out = { { s, 0 } };
            acc.valid = true;
        }
        return acc;
    }

    SafeFrag parseQuantified(std::u32string_view pat, size_t& pos) {
        SafeFrag atom = parseAtom(pat, pos);
        if (!atom.valid) return {};

        if (pos < pat.size()) {
            const char32_t q = pat[pos];
            if (q == U'*') {
                ++pos;
                if (pos < pat.size() && pat[pos] == U'?') ++pos;
                const int s = addState(Op::Split);
                states_[static_cast<size_t>(s)].out = atom.start;
                patchSafe(atom.out, s);
                return { s, { { s, 1 } }, true };
            }
            if (q == U'+') {
                ++pos;
                if (pos < pat.size() && pat[pos] == U'?') ++pos;
                const int s = addState(Op::Split);
                states_[static_cast<size_t>(s)].out = atom.start;
                patchSafe(atom.out, s);
                return { atom.start, { { s, 1 } }, true };
            }
            if (q == U'?') {
                ++pos;
                if (pos < pat.size() && pat[pos] == U'?') ++pos;
                const int s = addState(Op::Split);
                states_[static_cast<size_t>(s)].out = atom.start;
                return { s, appendSafe(std::move(atom.out), { { s, 1 } }), true };
            }
        }
        return atom;
    }

    SafeFrag parseAtom(std::u32string_view pat, size_t& pos) {
        if (pos >= pat.size()) return {};
        const char32_t c = pat[pos];

        if (c == U'(') {
            ++pos;
            SafeFrag inner = parseAlternationSafe(pat, pos);
            if (!inner.valid || pos >= pat.size() || pat[pos] != U')') return {};
            ++pos;
            return inner;
        }

        if (c == U'[') {
            return parseCharClass(pat, pos);
        }

        if (c == U'.') {
            ++pos;
            const int s = addState(Op::Any);
            return { s, { { s, 0 } }, true };
        }

        if (c == U'\\') {
            ++pos;
            if (pos >= pat.size()) return {};
            const char32_t esc = pat[pos++];
            Op op = Op::Char;
            if (esc == U'd') op = Op::Digit;
            else if (esc == U'D') op = Op::NonDigit;
            else if (esc == U'w') op = Op::Word;
            else if (esc == U'W') op = Op::NonWord;
            else if (esc == U's') op = Op::Space;
            else if (esc == U'S') op = Op::NonSpace;
            const int s = addState(op);
            if (op == Op::Char) {
                char32_t lit = esc;
                if (esc == U't') lit = U'\t';
                else if (esc == U'n') lit = U'\n';
                states_[static_cast<size_t>(s)].ch = caseSensitive_ ? lit : toLowerU32(lit);
            }
            return { s, { { s, 0 } }, true };
        }

        if (c == U'*' || c == U'+' || c == U'?' || c == U')') {
            return {};
        }

        ++pos;
        const int s = addState(Op::Char);
        states_[static_cast<size_t>(s)].ch = caseSensitive_ ? c : toLowerU32(c);
        return { s, { { s, 0 } }, true };
    }

    SafeFrag parseAlternationSafe(std::u32string_view pat, size_t& pos) {
        SafeFrag left = parseConcat(pat, pos);
        if (!left.valid) return {};
        while (pos < pat.size() && pat[pos] == U'|') {
            ++pos;
            SafeFrag right = parseConcat(pat, pos);
            if (!right.valid) return {};
            const int s = addState(Op::Split);
            states_[static_cast<size_t>(s)].out = left.start;
            states_[static_cast<size_t>(s)].out1 = right.start;
            left.start = s;
            left.out = appendSafe(std::move(left.out), right.out);
        }
        return left;
    }

    SafeFrag parseCharClass(std::u32string_view pat, size_t& pos) {
        ++pos; // skip '['
        if (pos >= pat.size()) return {};
        const int s = addState(Op::Class);
        State& st = states_[static_cast<size_t>(s)];
        if (pat[pos] == U'^') {
            st.negated = true;
            ++pos;
        }
        while (pos < pat.size() && pat[pos] != U']') {
            char32_t lo = pat[pos++];
            if (lo == U'\\' && pos < pat.size()) lo = pat[pos++];
            if (pos + 1 < pat.size() && pat[pos] == U'-' && pat[pos + 1] != U']') {
                ++pos;
                char32_t hi = pat[pos++];
                if (hi == U'\\' && pos < pat.size()) hi = pat[pos++];
                if (!caseSensitive_) { lo = toLowerU32(lo); hi = toLowerU32(hi); }
                if (lo > hi) std::swap(lo, hi);
                st.ranges.push_back({ lo, hi });
            } else {
                if (!caseSensitive_) lo = toLowerU32(lo);
                st.ranges.push_back({ lo, lo });
            }
        }
        if (pos >= pat.size() || pat[pos] != U']') return {};
        ++pos;
        return { s, { { s, 0 } }, true };
    }

    bool matchesState(const State& st, char32_t ch) const {
        const char32_t c = caseSensitive_ ? ch : toLowerU32(ch);
        switch (st.op) {
        case Op::Char: return c == st.ch;
        case Op::Any: return ch != U'\n';
        case Op::Digit: return ch >= U'0' && ch <= U'9';
        case Op::NonDigit: return !(ch >= U'0' && ch <= U'9');
        case Op::Word: return isWordU32(ch);
        case Op::NonWord: return !isWordU32(ch);
        case Op::Space: return isSpaceU32(ch);
        case Op::NonSpace: return !isSpaceU32(ch);
        case Op::Class: {
            bool hit = false;
            for (const auto& r : st.ranges) {
                if (c >= r.lo && c <= r.hi) { hit = true; break; }
            }
            return st.negated ? !hit : hit;
        }
        default: return false;
        }
    }

    void addEpsilon(std::vector<int>& list, std::vector<uint32_t>& marks, uint32_t listId, int s) const {
        if (s < 0 || marks[static_cast<size_t>(s)] == listId) return;
        marks[static_cast<size_t>(s)] = listId;
        const State& st = states_[static_cast<size_t>(s)];
        if (st.op == Op::Split) {
            addEpsilon(list, marks, listId, st.out);
            addEpsilon(list, marks, listId, st.out1);
        } else {
            list.push_back(s);
        }
    }

    size_t matchAt(std::u32string_view text, size_t startPos) const {
        std::vector<uint32_t> marks(states_.size(), 0);
        uint32_t listId = 1;
        std::vector<int> curr;
        std::vector<int> next;
        addEpsilon(curr, marks, listId, startState_);

        size_t lastMatchEnd = npos;
        for (int s : curr) {
            if (states_[static_cast<size_t>(s)].op == Op::Match) {
                lastMatchEnd = startPos;
                break;
            }
        }

        for (size_t i = startPos; i < text.size() && !curr.empty(); ++i) {
            ++listId;
            next.clear();
            const char32_t ch = text[i];
            for (int s : curr) {
                const State& st = states_[static_cast<size_t>(s)];
                if (st.op != Op::Match && matchesState(st, ch)) {
                    addEpsilon(next, marks, listId, st.out);
                }
            }
            curr.swap(next);
            for (int s : curr) {
                if (states_[static_cast<size_t>(s)].op == Op::Match) {
                    lastMatchEnd = i + 1;
                    break;
                }
            }
        }
        return lastMatchEnd;
    }
};
