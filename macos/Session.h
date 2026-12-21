#pragma once
#include "../src/common/typing_memory.h"
#include "../src/prediction/utf8.h"
#include "../src/prediction/casing.h"
#include <algorithm>
#include "ChatTypos.h"

namespace MacTyping
{
    // One wchar_t per UTF-16 code unit on both platforms. Ranges stay in
    // Cocoa coordinates even when the previous word contains an emoji.
    struct Edit {
        size_t remove = 0;
        std::wstring insert;
        uint64_t learn = 0;
        std::wstring original{};
        bool reverted = false;
    };

    class Session {
        Suggestions offer;
        std::wstring before;
        size_t caret = std::wstring::npos;
        bool next = false;
        std::wstring markWord;
        Edit undo;
        // Backspace right after a correction (not a completion) restores the typed word, like Esc.
        Edit backUndo;
    public:
        std::array<std::wstring,3> labels{};
        bool active = false;

        bool matches(std::wstring_view text, size_t position) const {
            return caret != std::wstring::npos && caret == position && before == text;
        }

        void update(const SuggestionEngine &engine, const TypingMemory::Profile &profile,
                    std::wstring text, size_t position, bool mobile) {
            *this = {};
            if (engine.WritingOff() || text.empty() || text.size() > position) return;
            before = std::move(text);
            caret = position;
            offer = engine.Suggest(before, caret == before.size(), mobile);
            // The context window may start halfway through a long token.
            if (caret > before.size() && offer.wordStart == 0 && !offer.word.empty()) return;
            ChatTypos::Refine(engine, before, offer);
            profile.Protect(offer);
            if (!offer.word.empty() && before.ends_with(offer.word)) {
                if (!offer.middle.empty() || !offer.right.empty())
                    labels = {offer.word, offer.middle, offer.right};
                active = offer.middleIsActive && !offer.middle.empty();
            } else if (mobile && before.back() == L' ') {
                auto candidates = engine.NextItalian(before);
                if (candidates.size() == 3) {
                    profile.Rank(before, candidates);
                    labels = {candidates[1], candidates[0], candidates[2]};
                    next = true;
                }
            }
            auto word = before.back() == L' ' ? std::wstring(TypingMemory::LastWord(before)) : offer.word;
            auto offset = before.size() - (before.back() == L' ' ? 1 : 0);
            if (word.size() > offset) return;
            offset -= word.size();
            if (offset && !iswspace(before[offset-1])) return;
            std::transform(word.begin(), word.end(), word.begin(), Casing::Lower);
            if (!word.empty() && engine.GetPredictor().GetDictionary().Contains(word)) markWord = word;
        }

        // Arm Esc only after the client confirms the edit and its caret.
        void applied(const Edit &edit) {
            if (edit.original.empty() || !before.ends_with(edit.insert)) return;
            auto replacement = edit.insert.substr(0, edit.insert.size()-1);
            undo = {edit.insert.size(), edit.original,
                    TypingMemory::Key(TypingMemory::Kind::Undo, edit.original, replacement), {}, true};
            auto lower = [](std::wstring text) {
                std::transform(text.begin(), text.end(), text.begin(), Casing::Lower);
                return text;
            };
            bool completion = replacement.size() > edit.original.size() &&
                              lower(replacement).starts_with(lower(edit.original));
            backUndo = completion ? Edit{} : undo;
        }

        Edit key(wchar_t c) const {
            if (c == 27) return undo;
            if (c == 127) return backUndo;
            std::wstring typed(1, c);
            auto mark = TypingMemory::IsMark(typed) ?
                TypingMemory::Key(TypingMemory::Kind::Mark, markWord, typed) : 0;
            if (active && (c == L' ' || SuggestionEngine::AppliesOnPunctuation(offer, c)))
                return {offer.word.size(), offer.middle + typed, mark, offer.word};
            if (!undo.insert.empty() && before.ends_with(L' ') && SuggestionEngine::ReplacesSpaceAfterCorrection(c))
                return {1, typed, mark};
            return {0, typed, mark};
        }

        Edit pick(size_t i) const {
            if (i >= labels.size() || labels[i].empty()) return {};
            auto &value = labels[i];
            if (!next) {
                // A phrase replaces an entire suffix. Arm Esc on explicit
                // acceptance too, only after the client confirms the edit.
                if (i == 1 && offer.phrase)
                    return {offer.word.size(), value + L" ", 0, offer.word};
                return {offer.word.size(), value + L" "};
            }
            bool mark = TypingMemory::IsMark(value);
            auto id = TypingMemory::Key(mark ? TypingMemory::Kind::Mark : TypingMemory::Kind::Choice,
                                        TypingMemory::LastWord(before), value);
            return {mark ? 1u : 0u, value + L" ", id};
        }
    };
}
