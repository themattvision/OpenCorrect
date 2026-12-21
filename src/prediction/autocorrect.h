#pragma once

#include "dictionary.h"
#include "keyboard_layout.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

// Confidence-thresholded fuzzy correction against the dictionary. Never
// touches a word that's already valid; only suggests when the best match
// clears both a distance and a confidence bar (see autocorrect.cpp for the
// exact numbers; they are hand-picked, not tuned against a corpus).
class Autocorrector
{
public:
    struct Suggestion
    {
        std::wstring text;
        float confidence;
        // How many edits the typed word is from it (the cheapest way; of
        // equally cheap ways, the fewest): one slip, or more.
        int edits = 1;
        // A fixed rule (accent, apostrophe, elision), not a guess: it beats a completion.
        bool certain = false;
    };

    // dictionary must outlive this object.
    explicit Autocorrector(const Dictionary &dictionary);

    // previous: the word before it, lowercase, empty at a sentence start.
    // before: the word before that (context_score.h); inModel asks the
    // Italian context model whether a candidate follows before previous.
    // modelKnowsPair: the context model has words after before previous (lets the
    // pruning allow for the model's bonus, see MaxContextBonus).
    std::optional<Suggestion> Suggest(std::wstring_view typed, std::wstring_view previous = {},
        std::wstring_view before = {}, const std::function<bool(std::wstring_view)> &inModel = {},
        bool modelKnowsPair = false) const;
    // Whether the word is on the list of words typed without their accent ("puo").
    // Also the generic accent words. Not the doubled letters: "fratelo" would then reach a wrong "fartelo".
    bool IsListedAccent(std::wstring_view lower) const
    {
        return ListedAccentOf(lower, L"-").has_value() || GenericAccentOf(lower, L"-").has_value();
    }

    // Ranking among candidates: confidence plus this times log10(frequency)
    // - see Suggest. Measured, not guessed: on German typos, 0 fixed 96.6%,
    // 0.02 98.5%, 0.03 98.7%, 0.05 no better. SuggestionEngine weighs
    // completions against corrections with the same term.
    static constexpr float kFrequencyWeight = 0.03f;
    // The same for a candidate one finger slip away (see Suggest): measured
    // on the 2,000 most common words, a left-out letter is fixed 4 to 8
    // points more often. A stronger weight, or this one for every candidate,
    // also changed more words typed on purpose.
    static constexpr float kSlipFrequencyWeight = 0.06f;

    // The physical keyboard typos are judged against (default US QWERTY).
    void SetKeyboardLayout(const KeyboardLayout &keyboard);

    // What the last Suggest() did, for measuring (prediction_tests.exe
    // --suggest): candidates looked at, how many the cheap bound ruled out,
    // how many had their distance computed.
    struct Stats
    {
        uint32_t considered = 0;
        uint32_t boundedOut = 0;
        uint32_t computed = 0;
    };
    const Stats &LastStats() const { return _stats; }

private:
    // Suggest() without the elision step when allowElision is false: an
    // elided word's rest is looked up once, never elided again.
    std::optional<Suggestion> SuggestImpl(std::wstring_view typed, bool allowElision, std::wstring_view previous,
        std::wstring_view before = {}, const std::function<bool(std::wstring_view)> &inModel = {},
        bool modelKnowsPair = false) const;
    // "perche'" -> "perche" with an accent, "puo'" -> "pu" + "o" accented.
    std::optional<Suggestion> AccentFor(std::wstring_view lower) const;
    // Listed words written without their accent, mid-sentence: "puo" -> "può".
    std::optional<Suggestion> ListedAccentOf(std::wstring_view lower, std::wstring_view previous) const;
    // By ending, at any position: "capacita" -> "capacità", "tornero" -> "tornerò". The accented form must be common.
    std::optional<Suggestion> GenericAccentOf(std::wstring_view lower, std::wstring_view previous) const;
    // A letter forgotten in the doubled form: "fratelo" -> "fratello". The typed word must be rare or absent.
    std::optional<Suggestion> DoubledLetterOf(std::wstring_view lower) const;
    // "laltro" -> "l'altro": a prefix, an apostrophe and a word.
    std::optional<Suggestion> ElisionOf(std::wstring_view lower) const;

    // At least how far two words are from each other, from their letters
    // (as bits, letter_mask.h) and lengths alone - cheap, so that most of a
    // bucket never needs the real distance.
    float LowerBound(uint32_t letters, size_t length, uint32_t otherLetters, size_t otherLength) const;

    const Dictionary &_dictionary;
    KeyboardLayout _keyboard;
    uint32_t _nearMask[32] = {}; // per letter bit: the letter and its neighbouring keys
    mutable Stats _stats;
};

// Exposed for predictor_bench and unit testing - the weighted (restricted)
// Damerau-Levenshtein distance Suggest() ranks candidates by. Gives up as
// soon as the distance is known to exceed maxDistance, returning some value
// above it - Suggest() only wants to know that for most candidates.
float WeightedEditDistance(std::wstring_view a, std::wstring_view b, const KeyboardLayout &keyboard,
    float maxDistance = 1000.0f);
