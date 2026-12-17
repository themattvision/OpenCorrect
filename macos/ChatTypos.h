#pragma once
#include "../src/prediction/suggestion_engine.h"
#include "../src/prediction/casing.h"
#include <algorithm>
#include <cwctype>
#include <array>

namespace MacTyping::ChatTypos {
    // One insertion, deletion or adjacent transposition. Substitutions are
    // deliberately excluded because they create too many plausible names.
    inline bool Slip(std::wstring_view typed, std::wstring_view target) {
        if (typed == target || typed.empty() || target.empty() || typed.front() != target.front()) return false;
        if (typed.size() == target.size()) {
            size_t i = 0;
            while (i < typed.size() && typed[i] == target[i]) ++i;
            return i + 1 < typed.size() && typed[i] == target[i+1] && typed[i+1] == target[i] &&
                   typed.substr(i+2) == target.substr(i+2);
        }
        if (typed.size() + 1 == target.size()) std::swap(typed, target);
        if (typed.size() != target.size() + 1) return false;
        size_t i = 0;
        while (i < target.size() && typed[i] == target[i]) ++i;
        return typed.substr(i+1) == target.substr(i);
    }

    inline void Refine(const SuggestionEngine &engine, std::wstring_view before, Suggestions &offer) {
        if (offer.word.empty() || offer.phrase ||
            (offer.wordStart && !iswspace(before[offer.wordStart - 1])) || !engine.IsUnknownWord(offer.word) ||
            engine.IsItalianForm(offer.word)) return;
        // A capital may be a name or an acronym. Never touch structured text.
        for (auto c : offer.word) if (c < L'a' || c > L'z') return;
        std::wstring_view why(offer.why);
        if (why != L"correction" && why != L"completion" && why != L"too rare" && why != L"inner letter") return;
        auto prefix = offer.wordStart ? before.substr(0, offer.wordStart - 1) : std::wstring_view{};
        auto start = prefix.find_last_of(L" \t\r\n");
        auto previous = prefix.substr(start == prefix.npos ? 0 : start+1);
        std::wstring cue(previous);
        std::transform(cue.begin(), cue.end(), cue.begin(), Casing::Lower);
        struct Rule { std::wstring_view cue, word; };
        constexpr std::array rules = {
            Rule{L"io", L"sto"}, Rule{L"io", L"sono"}, Rule{L"io", L"voglio"},
            Rule{L"tu", L"sei"}, Rule{L"noi", L"siamo"}, Rule{L"mi", L"piace"},
            Rule{L"my", L"brother"}, Rule{L"your", L"brother"}, Rule{L"his", L"brother"},
            Rule{L"her", L"brother"}, Rule{L"the", L"brother"}
        };
        std::wstring_view match;
        // Check adjacent swaps by direct dictionary lookup, not a vocabulary scan.
        // Rare forms remain manual and an ambiguous swap never forces a choice.
        std::wstring candidate = offer.word;
        const auto &dict = engine.GetPredictor().GetDictionary();
        if (candidate.size() >= 5 && candidate.size() <= 24) {
            for (size_t i = 0; i+1 < candidate.size(); ++i) {
                std::swap(candidate[i],candidate[i+1]);
                auto id = dict.Find(candidate);
                std::swap(candidate[i],candidate[i+1]);
                if (id < 0 || dict.FrequencyAt(id) < 40) continue;
                if (!match.empty() && match != dict.WordAt(id)) return;
                match = dict.WordAt(id);
            }
        }
        for (auto rule : rules) if (cue == rule.cue && Slip(offer.word, rule.word)) {
            if (!match.empty() && match != rule.word) return;
            match = rule.word;
        }
        if (match.empty()) return;
        offer.middle = match;
        offer.middleIsActive = true;
        offer.learnIfKept = true;
        offer.mobileOnly = false;
        offer.middleOnlyAddsLetters = false;
        offer.why = L"contextual typo";
    }
}
