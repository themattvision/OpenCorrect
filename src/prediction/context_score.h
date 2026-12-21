#pragma once

#include <functional>
#include <string_view>

// The one place where the sentence decides between candidates of equal
// typing distance: "spaccato" not "spaccando" after "hai". The total stays
// between kContextBonusMin and kContextBonusMax, so it never outweighs a
// candidate one edit closer by more than a small margin.
constexpr float kContextBonusMin = -0.1f;
constexpr float kContextBonusMax = 0.4f;

// prev2 and prev1 are the two words before the candidate, lowercase; empty at
// a sentence start. modelHas tells whether the Italian context model expects
// the candidate after prev2 prev1; it is only asked when both words exist.
float ContextBonus(std::wstring_view prev2, std::wstring_view prev1, std::wstring_view candidate,
    const std::function<bool(std::wstring_view)> &modelHas = {});

// The most ContextBonus can give any candidate after prev2 prev1 (0 when no rule
// applies). modelKnowsPair: the context model has words after prev2 prev1.
float MaxContextBonus(std::wstring_view prev2, std::wstring_view prev1, bool modelKnowsPair);
