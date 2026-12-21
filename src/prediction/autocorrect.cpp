#include "casing.h"
#include "autocorrect.h"
#include "context_score.h"
#include "letter_mask.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cwctype>

namespace
{
    // Costs in "weighted edit distance" units, not real time/probability -
    // just relative weights so keyboard-adjacent typos and transpositions
    // (by far the most common real typos) rank far closer to their target
    // than an arbitrary wrong-word substitution would. Transposition is
    // priced below even an adjacent-key substitution: swapping two adjacent
    // typed letters (same letters, same length as the intended word) is a
    // stronger, more common typo signal than a single wrong-but-nearby key
    // (e.g. "teh" should win against "the" over "ten", even though h->n is
    // also a keyboard-adjacent substitution).
    constexpr float kSubstituteAdjacentCost = 0.35f;
    constexpr float kSubstituteDefaultCost = 1.0f;
    // Deleting a character FROM the typed word (i.e. the real word is
    // shorter than what was typed) costs more than inserting one INTO it
    // (i.e. the real word is longer - still mid-completion). Typing one
    // unwanted extra letter is a rare typo pattern; not having finished
    // typing yet, or a wrong/adjacent key, are overwhelmingly more common -
    // this keeps a delete-based candidate from outranking an equally-close
    // insert/substitute one on a raw-edit-count tie (e.g. "hel" is one
    // delete from "he" and one insert from "help" - "help" should win).
    constexpr float kInsertCost = 1.0f;
    // ... but a word that is the typed one with a single letter added
    // mid-word, and nothing else changed, costs this: a letter left out is a
    // common slip in fast typing, and at 1.0 it lost to any neighbouring-key
    // slip however rare the word ("wrden" was "Erden", "macen" "Maden",
    // "auh" "ahh"). Only alone: cheaper inserts in every edit let two-change
    // corrections beat completions ("weitergef" -> "weitergeht") and reach
    // words two slips away ("Azrue" -> "Anrufe").
    constexpr float kSingleInsertCost = 0.8f;
    constexpr float kDeleteCost = 1.5f;
    constexpr float kTransposeCost = 0.2f;
    // A doubled letter typed once too often ("untill") or once too few
    // ("tomorow") is one of the most common typos - far likelier than an
    // arbitrary extra or missing letter. Without this, deleting the extra
    // "l" (1.5) lost to two adjacent-key slips: "untill" -> "unroll".
    // Measured: 0.75 fixes "untill" with every audit unchanged; 0.5 and
    // below also turned "xyzzy" into "xyz" and cost German typo fixes.
    constexpr float kDoubledLetterCost = 0.75f;
    // A letter typed without its accent, or with another one ("tambien"
    // for "tambi\u00e9n", "nino" for "ni\u00f1o"): Spanish typed on a keyboard
    // without dead keys, or in a hurry, leaves most accents out. Cheaper
    // than any slip: no other key was hit. Only where the list lacks the
    // plain form - a word typed as it is listed ("esta" next to "est\u00e1") is
    // never corrected. Umlauts aren't accents here (Casing::Base).
    constexpr float kAccentCost = 0.2f;

    // For LowerBound: which letter bits may be the same letter with or
    // without an accent. The accented vowels share the "other" bit
    // (letter_mask.h), n with tilde has its own.
    constexpr uint32_t kVowelBits = (1u << (L'a' - L'a')) | (1u << (L'e' - L'a')) | (1u << (L'i' - L'a')) |
        (1u << (L'o' - L'a')) | (1u << (L'u' - L'a')) | (1u << (L'y' - L'a'));
    constexpr uint32_t AccentTwinsOf(int bit)
    {
        if (bit == kOtherLetterBit)
            return kVowelBits | (1u << (L'c' - L'a'));
        if (bit == kTildeNBit)
            return 1u << (L'n' - L'a');
        if (bit == L'n' - L'a')
            return (1u << kTildeNBit) | (1u << kOtherLetterBit);
        if (bit < 26 && (((kVowelBits | (1u << (L'c' - L'a'))) >> bit) & 1u) != 0)
            return 1u << kOtherLetterBit;
        return 0;
    }
    constexpr auto MakeAccentTwins()
    {
        struct Table { uint32_t bits[32]; } table{};
        for (int bit = 0; bit < 32; ++bit)
            table.bits[bit] = AccentTwinsOf(bit);
        return table;
    }
    constexpr auto kAccentTwinTable = MakeAccentTwins();
    constexpr const uint32_t *kAccentTwins = kAccentTwinTable.bits;
    // The first letter is typed with more care than the rest (and read
    // first), so the same slips cost more there: a word one first-letter
    // slip away doesn't beat a completion or a mid-word slip of the same
    // kind ("hel" is "help", not "gel"), and a rare real word isn't taken
    // for one so readily ("Teuerung" isn't "Steuerung" the way "Teuerng"
    // is - see SuggestionEngine::IsRareWord, which treats what costs more
    // than one mid-word slip as unlikely).
    constexpr float kFirstSubstituteAdjacentCost = 0.5f;
    constexpr float kFirstTransposeCost = 0.35f;
    constexpr float kFirstInsertCost = 1.25f;
    constexpr float kFirstDeleteCost = 1.75f;
    // What each edit beyond the first costs in the ranking (Suggest), on top
    // of the distance - see there.
    constexpr float kExtraEditCost = 0.1f;

    // Candidates whose length differs from the typed word by more than
    // this are skipped outright - cheap pruning, not a scoring factor.
    constexpr size_t kMaxLengthDelta = 2;

    // Suggest() requires BOTH: the normalized similarity must clear this
    // bar, AND the raw weighted distance must be small in absolute terms.
    // The second guards against e.g. a long word that's 60% similar to
    // something wildly different just by sharing a common prefix/suffix.
    constexpr float kConfidenceThreshold = 0.6f;
    constexpr float kMaxEditDistance = 2.0f;


    // Words shorter than this are never auto-corrected - too easy to
    // mistake a real short word/abbreviation for a "typo" of something else.
    constexpr size_t kMinCorrectableLength = 3;

    // Caps WeightedEditDistance's DP table to a fixed stack buffer (no
    // realistic typed word or dictionary entry is anywhere near this long).
    // Anything longer is treated as an automatic non-match rather than
    // falling back to a heap allocation.
    constexpr size_t kMaxWordLength = 31;

    constexpr float kFarAway = 1000.0f; // far past kMaxEditDistance - never picked

    // A word the dictionary has is corrected only to a one-slip word at least
    // this many times as common: "domai" (a real but rare word) -> "domani".
    // Lower it and "lana", "dato" and other real words start to change.
    constexpr float kSuspectFrequencyRatio = 1000.0f;
    // Chat spellings (resources/dictionaries/weero_words.txt) that the base list also
    // has and that sit one slip from a far commoner word: the user means them, never correct.
    constexpr std::wstring_view kChatWords[] = { L"graziee", L"grazieee", L"okk" };
    // The rest of an elided word must be a common word: "uao" is not "c'uao".
    constexpr int kElisionMinFrequency = 1000;
    // An apostrophe stands for an accent only when the accented word is common: "po'" is not "pò".
    // Set above the 6614 of "pò", so "un po'" stays; every apostrophe word of the spec is far above it.
    constexpr int kAccentMinFrequency = 10000;
    // The accented twin of a generic accent rule (GenericAccentOf) must be at least this common.
    constexpr int kGenericAccentMinFrequency = 500;
    // DoubledLetterOf: the typed word is a word only above kDoubledMaxTypedFrequency ("ano", "fato", "mama" stay).
    constexpr int kDoubledMaxTypedFrequency = 500;
    constexpr int kDoubledMinFrequency = 1000;
    constexpr int kDoubledRatio = 50;
    // Words that come before a noun: "il pero" and "la sara" stay as typed.
    constexpr std::wstring_view kDeterminers[] = { L"il", L"lo", L"la", L"i", L"gli", L"le", L"un", L"uno", L"una", L"del", L"dello", L"della", L"dei", L"degli", L"delle", L"nel", L"nello", L"nella", L"al", L"allo", L"alla", L"dal", L"dallo", L"dalla", L"sul", L"sullo", L"sulla", L"quel", L"quello", L"quella", L"questo", L"questa", L"mio", L"mia", L"tuo", L"tua", L"suo", L"sua", L"di", L"l'", L"un'" };

    // Elided forms, longest prefix first: "laltro" -> "l'altro", "unamica" -> "un'amica".
    constexpr std::wstring_view kElisionPrefixes[] = { L"dell", L"nell", L"quell", L"dall", L"sull", L"all", L"un", L"l", L"d", L"c" };

    // The accented forms an apostrophe or a missing accent can stand for.
    std::wstring_view AccentsOf(wchar_t vowel)
    {
        switch (vowel)
        {
        case L'a': return L"à";
        case L'e': return L"èé";
        case L'i': return L"ì";
        case L'o': return L"ò";
        case L'u': return L"ù";
        default: return {};
        }
    }

    // The typed word, prepared for measuring many candidates against it:
    // what substituting any letter for each of its letters costs, by the
    // letter's bit (letter_mask.h), so the table below doesn't ask the
    // keyboard per cell.
    class TypedWord
    {
    public:
        TypedWord(std::wstring_view typed, const KeyboardLayout &keyboard)
            : _typed(typed)
        {
            for (size_t i = 0; i < typed.size() && i < kMaxWordLength; ++i)
            {
                // An "e" after "i" typed once too often costs the same: "ie"
                // for "i" is how German is misspelt most ("Wiederruf" for
                // "Widerruf", "Maschiene") - one letter too many, yet no
                // stray key.
                _doubled[i] = i > 0 && (typed[i] == typed[i - 1] || (typed[i] == L'e' && typed[i - 1] == L'i'));
                for (int bit = 0; bit < 32; ++bit)
                {
                    wchar_t letter = bit < 26 ? static_cast<wchar_t>(L'a' + bit)
                        : bit < 26 + kExtraLetterCount ? kExtraLetters[bit - 26] : L'\0';
                    bool adjacent = letter != L'\0' && keyboard.AreAdjacent(typed[i], letter);
                    _substitute[i][bit] = adjacent ? kSubstituteAdjacentCost : kSubstituteDefaultCost;
                    if (i == 0)
                        _substituteFirst[bit] = adjacent ? kFirstSubstituteAdjacentCost : kSubstituteDefaultCost;
                }
            }
        }

        // Restricted Damerau-Levenshtein: standard insert/delete/substitute
        // DP plus an adjacent-transposition case, all with tunable costs
        // instead of uniform 1s. Gives up, returning something above
        // maxDistance, as soon as the distance is known to exceed it.
        //
        // The DP table is a fixed-size stack buffer, not a heap-allocated
        // vector<vector<float>> or even a single vector<float> - Suggest()
        // calls this against every dictionary word on each lookup
        // (hundreds of calls), and each heap allocation measurably added
        // up: ~4ms/call with nested vectors, ~2.3ms with one flat vector,
        // both well outside "near-instant". A word/candidate longer than
        // the buffer is treated as an automatic non-match rather than
        // falling back to allocating.
        float DistanceTo(std::wstring_view b, float maxDistance, int &edits) const
        {
            const std::wstring_view a = _typed;
            const size_t n = a.size();
            const size_t m = b.size();
            edits = 99;
            if (n > kMaxWordLength || m > kMaxWordLength)
                return kFarAway;

            // Alongside each cost, how many edits that cheapest way takes
            // (of equally cheap ways, the fewer): Suggest ranks by it too,
            // and SuggestionEngine tells a slip from two by it (IsRareWord).
            const size_t stride = m + 1;
            float d[(kMaxWordLength + 1) * (kMaxWordLength + 1)];
            int e[(kMaxWordLength + 1) * (kMaxWordLength + 1)];
            auto at = [&](size_t i, size_t j) -> float & { return d[i * stride + j]; };
            auto editsAt = [&](size_t i, size_t j) -> int & { return e[i * stride + j]; };

            // Row i, column j: the first i letters of a against the first j
            // of b. Deleting a letter of a (i), inserting one of b (j): the
            // first letter of either word is the dearer first-letter slip.
            at(0, 0) = 0.0f;
            editsAt(0, 0) = 0;
            for (size_t i = 1; i <= n; ++i)
            {
                at(i, 0) = kFirstDeleteCost + static_cast<float>(i - 1) * kDeleteCost;
                editsAt(i, 0) = static_cast<int>(i);
            }
            for (size_t j = 1; j <= m; ++j)
            {
                at(0, j) = kFirstInsertCost + static_cast<float>(j - 1) * kInsertCost;
                editsAt(0, j) = static_cast<int>(j);
            }

            // Only cells near the diagonal can stay within maxDistance: a
            // cell |i - j| off it needs that many insertions or deletions,
            // kDoubledLetterCost each at the least. The cells just outside
            // that band are set far away before they're read.
            const size_t band = (std::min)(static_cast<size_t>(maxDistance / kDoubledLetterCost), kMaxWordLength);
            if ((n > m ? n - m : m - n) > band)
                return kFarAway;

            float previousRowMin = 0.0f; // row 0 has at(0, 0) = 0
            for (size_t i = 1; i <= n; ++i)
            {
                const size_t low = i > band ? i - band : 1;
                const size_t high = (std::min)(m, i + band);
                if (low > 1)
                {
                    at(i, low - 1) = kFarAway;
                    editsAt(i, low - 1) = 99;
                }
                if (i > 1 && high == i + band)
                {
                    at(i - 1, high) = kFarAway;
                    editsAt(i - 1, high) = 99;
                }
                const float *substitute = i == 1 ? _substituteFirst : _substitute[i - 1];
                const float deleteStep = i == 1 ? kFirstDeleteCost : _doubled[i - 1] ? kDoubledLetterCost : kDeleteCost;
                float rowMin = at(i, 0);
                for (size_t j = low; j <= high; ++j)
                {
                    bool same = a[i - 1] == b[j - 1];
                    float bestCost = at(i - 1, j - 1) +
                        (same ? 0.0f
                            : Casing::Base(a[i - 1]) == Casing::Base(b[j - 1]) ? kAccentCost
                            : (i == 1 && j > 1 ? _substitute[0] : substitute)[LetterBitIndex(b[j - 1])]);
                    int bestEdits = editsAt(i - 1, j - 1) + (same ? 0 : 1);
                    auto offer = [&](float cost, int count)
                    {
                        if (cost < bestCost || (cost == bestCost && count < bestEdits))
                        {
                            bestCost = cost;
                            bestEdits = count;
                        }
                    };
                    offer(at(i - 1, j) + deleteStep, editsAt(i - 1, j) + 1);
                    offer(at(i, j - 1) + (j == 1 ? kFirstInsertCost : (b[j - 1] == b[j - 2]) ? kDoubledLetterCost : kInsertCost),
                        editsAt(i, j - 1) + 1);
                    if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                        offer(at(i - 2, j - 2) + (i == 2 && j == 2 ? kFirstTransposeCost : kTransposeCost), editsAt(i - 2, j - 2) + 1);

                    at(i, j) = bestCost;
                    editsAt(i, j) = bestEdits;
                    rowMin = (std::min)(rowMin, bestCost);
                }
                // Every cell of a later row costs at least some cell of this
                // row or the one before it (a transposition reaches back two
                // rows; the row's own first cell, i deletions, is past any
                // limit by here) - so once both rows are past maxDistance,
                // the result is too. Most candidates share little more than
                // a first letter with the typed word and are given up after
                // a few rows.
                if (rowMin > maxDistance && previousRowMin > maxDistance)
                    return rowMin;
                previousRowMin = rowMin;
            }
            edits = editsAt(n, m);
            return at(n, m);
        }

    private:
        std::wstring_view _typed;
        float _substitute[kMaxWordLength][32] = {};
        float _substituteFirst[32] = {}; // the first letter against the candidate's first
        bool _doubled[kMaxWordLength] = {};
    };
}

float WeightedEditDistance(std::wstring_view a, std::wstring_view b, const KeyboardLayout &keyboard, float maxDistance)
{
    int edits = 0;
    return TypedWord(a, keyboard).DistanceTo(b, maxDistance, edits);
}

Autocorrector::Autocorrector(const Dictionary &dictionary)
    : _dictionary(dictionary)
{
    SetKeyboardLayout(KeyboardLayout());
}

void Autocorrector::SetKeyboardLayout(const KeyboardLayout &keyboard)
{
    _keyboard = keyboard;
    // For LowerBound: each letter's own bit and its neighbours' bits.
    for (int bit = 0; bit < 32; ++bit)
    {
        _nearMask[bit] = 0;
        if (bit >= kOtherLetterBit)
            continue;
        wchar_t letter = bit < 26 ? static_cast<wchar_t>(L'a' + bit) : kExtraLetters[bit - 26];
        _nearMask[bit] = 1u << bit;
        for (wchar_t neighbor : _keyboard.NeighborsOf(letter))
            _nearMask[bit] |= 1u << LetterBitIndex(neighbor);
    }
}

float Autocorrector::LowerBound(uint32_t letters, size_t length, uint32_t otherLetters, size_t otherLength) const
{
    // What the distance is at least, from the letters alone - no order, no
    // counts: a letter of one word that the other doesn't have must be
    // substituted or deleted/inserted (kDoubledLetterCost at the least),
    // one that the other has only a neighbouring key of must at least be
    // substituted for it (kSubstituteAdjacentCost); a swap changes no
    // letters. Each letter needs an edit of its own, on either side, so the
    // dearer side is the bound - and the length difference, in insertions
    // or deletions, too. Most of a bucket is further away than any
    // candidate may be, and this says so in a few dozen operations.
    // A letter that may be an accented form of one the other word has
    // (or the plain form of one) may cost as little as kAccentCost.
    auto cost = [&](uint32_t mine, uint32_t others)
    {
        float total = 0.0f;
        for (uint32_t rest = mine & ~others; rest != 0; rest &= rest - 1)
        {
            int bit = std::countr_zero(rest);
            total += (others & kAccentTwins[bit]) != 0 ? kAccentCost
                : (others & _nearMask[bit]) != 0 ? kSubstituteAdjacentCost : kDoubledLetterCost;
        }
        return total;
    };
    float bound = (std::max)(cost(letters, otherLetters), cost(otherLetters, letters));
    return (std::max)(bound, kDoubledLetterCost * static_cast<float>(
        otherLength > length ? otherLength - length : length - otherLength));
}

std::optional<Autocorrector::Suggestion> Autocorrector::Suggest(std::wstring_view typed, std::wstring_view previous,
    std::wstring_view before, const std::function<bool(std::wstring_view)> &inModel, bool modelKnowsPair) const
{
    return SuggestImpl(typed, true, previous, before, inModel, modelKnowsPair);
}

std::optional<Autocorrector::Suggestion> Autocorrector::AccentFor(std::wstring_view lower) const
{
    if (lower.size() < 2 || (lower.back() != L'\'' && lower.back() != L'’'))
        return std::nullopt;
    const std::wstring_view accents = AccentsOf(lower[lower.size() - 2]);
    const std::wstring stem(lower.substr(0, lower.size() - 2));
    std::optional<Suggestion> best;
    int bestFrequency = 0;
    for (wchar_t accent : accents)
    {
        std::wstring candidate = stem + accent;
        int64_t index = _dictionary.Find(candidate);
        // Words in -tà (libertà, verità, città) are rare in the dictionary, but their accent is certain.
        bool taWord = candidate.ends_with(L"tà");
        if (index >= 0 && (taWord || _dictionary.FrequencyAt(static_cast<uint32_t>(index)) >= kAccentMinFrequency) &&
            (!best || _dictionary.FrequencyAt(static_cast<uint32_t>(index)) > bestFrequency))
        {
            bestFrequency = _dictionary.FrequencyAt(static_cast<uint32_t>(index));
            best = Suggestion{ candidate, 0.9f, 1, true };
        }
    }
    return best;
}

std::optional<Autocorrector::Suggestion> Autocorrector::ListedAccentOf(std::wstring_view lower, std::wstring_view previous) const
{
    // Mid-sentence only: a previous word must exist.
    if (previous.empty())
        return std::nullopt;
    // Written without their accent in most typing. A fixed list, not frequency:
    // "xke" is a word and "xké" a common twin, and "graziee" must stay.
    struct Accent { std::wstring_view typed, accented; };
    static constexpr Accent kAccents[] = {
        { L"puo", L"può" }, { L"gia", L"già" }, { L"piu", L"più" }, { L"cosi", L"così" },
        { L"citta", L"città" }, { L"perche", L"perché" }, { L"poiche", L"poiché" },
        { L"finche", L"finché" }, { L"benche", L"benché" }, { L"cioe", L"cioè" },
        { L"universita", L"università" }, { L"verita", L"verità" }, { L"liberta", L"libertà" },
        { L"caffe", L"caffè" }, { L"sara", L"sarà" }, { L"saro", L"sarò" }, { L"fara", L"farà" },
        { L"dara", L"darà" }, { L"andro", L"andrò" }, { L"vorro", L"vorrò" }, { L"potra", L"potrà" },
        { L"dovra", L"dovrà" }, { L"avra", L"avrà" }, { L"pero", L"però" },
        { L"chissa", L"chissà" }, { L"eta", L"età" }, { L"maesta", L"maestà" }, { L"daro", L"darò" },
        { L"verra", L"verrà" }, { L"verro", L"verrò" }, { L"stara", L"starà" }, { L"staro", L"starò" },
        { L"vedra", L"vedrà" }, { L"vedro", L"vedrò" }, { L"sapra", L"saprà" }, { L"sapro", L"saprò" },
        { L"dira", L"dirà" }, { L"diro", L"dirò" }, { L"avro", L"avrò" },
    };
    for (const Accent &accent : kAccents)
    {
        if (lower != accent.typed)
            continue;
        // "il pero" is the pear and "la sara" is not a verb form: after a determiner these stay.
        if (lower == L"pero" || lower == L"sara")
        {
            std::wstring before(previous);
            for (auto &ch : before)
                ch = static_cast<wchar_t>(Casing::Lower(ch));
            for (std::wstring_view determiner : kDeterminers)
                if (before == determiner)
                    return std::nullopt;
        }
        return Suggestion{ std::wstring(accent.accented), 0.9f, 1, true };
    }
    return std::nullopt;
}

std::optional<Autocorrector::Suggestion> Autocorrector::GenericAccentOf(std::wstring_view lower, std::wstring_view previous) const
{
    // Only whole lowercase words of six letters or more. "-ità" (capacità) and the future in
    // "-erò", "-arà", "-irò" (tornerò, darò) where the accented form is a common word.
    if (lower.size() < 6)
        return std::nullopt;
    const bool future = lower.ends_with(L"ero") || lower.ends_with(L"iro") || lower.ends_with(L"era") || lower.ends_with(L"ira");
    if (!future && !lower.ends_with(L"ita"))
        return std::nullopt;
    if (future)
    {
        // "il tornero" is not a verb form: after a determiner the word stays.
        std::wstring before(previous);
        for (auto &ch : before)
            ch = static_cast<wchar_t>(Casing::Lower(ch));
        for (std::wstring_view determiner : kDeterminers)
            if (before == determiner)
                return std::nullopt;
    }
    const std::wstring candidate = std::wstring(lower.substr(0, lower.size() - 1)) + (lower.ends_with(L"ero") || lower.ends_with(L"iro") ? L'ò' : L'à');
    const int64_t index = _dictionary.Find(candidate);
    if (index < 0)
        return std::nullopt;
    const int frequency = _dictionary.FrequencyAt(static_cast<uint32_t>(index));
    if (frequency < kGenericAccentMinFrequency)
        return std::nullopt;
    // The typed word, when it is itself a dictionary word, must be rarer than its accented twin. Unaccented
    // futures sit close to the twin ("tornero" 5411, "tornerò" 5952), so no multiplier: "tira" 9260 vs "tirò" 248 is blocked by the floor.
    const int64_t typedIndex = future ? _dictionary.Find(lower) : -1;
    if (typedIndex >= 0 && _dictionary.FrequencyAt(static_cast<uint32_t>(typedIndex)) >= frequency)
        return std::nullopt;
    return Suggestion{ candidate, 0.9f, 1, true };
}

std::optional<Autocorrector::Suggestion> Autocorrector::DoubledLetterOf(std::wstring_view lower) const
{
    if (lower.size() < 4)
        return std::nullopt;
    const int64_t typedIndex = _dictionary.Find(lower);
    const int typedFrequency = typedIndex >= 0 ? _dictionary.FrequencyAt(static_cast<uint32_t>(typedIndex)) : 0;
    if (typedFrequency >= kDoubledMaxTypedFrequency)
        return std::nullopt;
    std::optional<Suggestion> best;
    int bestFrequency = 0;
    for (size_t i = 0; i < lower.size(); ++i)
    {
        // The letter at i written twice: "fratelo" -> "fratello", "dificile" -> "difficile".
        std::wstring candidate(lower.substr(0, i + 1));
        candidate += lower.substr(i);
        const int64_t index = _dictionary.Find(candidate);
        if (index < 0)
            continue;
        const int frequency = _dictionary.FrequencyAt(static_cast<uint32_t>(index));
        if (frequency < kDoubledMinFrequency || frequency < kDoubledRatio * (std::max)(1, typedFrequency))
            continue;
        if (!best || frequency > bestFrequency)
        {
            bestFrequency = frequency;
            best = Suggestion{ candidate, 0.9f, 1, true };
        }
    }
    return best;
}

std::optional<Autocorrector::Suggestion> Autocorrector::ElisionOf(std::wstring_view lower) const
{
    // Longest first, so "dellaltro" takes "dell" and not "d".
    const int64_t typedIndex = _dictionary.Find(lower);
    const int typedFrequency = typedIndex >= 0 ? _dictionary.FrequencyAt(static_cast<uint32_t>(typedIndex)) : 0;
    for (std::wstring_view prefix : kElisionPrefixes)
    {
        if (!lower.starts_with(prefix) || lower.size() < prefix.size() + kMinCorrectableLength)
            continue;
        const std::wstring_view rest = lower.substr(prefix.size());
        if (rest.find_first_of(L"aeiou") != 0 || (prefix == L"un" && rest.back() != L'a'))
            continue;
        const std::wstring elided = std::wstring(prefix) + L'\'';
        const int64_t restIndex = _dictionary.Find(rest);
        if (restIndex >= 0)
        {
            // "lora" -> "l'ora", but a common word is never elided: "lana" stays.
            const int restFrequency = _dictionary.FrequencyAt(static_cast<uint32_t>(restIndex));
            if (restFrequency >= kElisionMinFrequency && typedFrequency * kSuspectFrequencyRatio < restFrequency)
                return Suggestion{ elided + std::wstring(rest), 0.9f, 1, true };
            return std::nullopt;
        }
        // A word that is not in the dictionary is corrected through its rest
        // only one slip away, and "d" and "c" never ("domanni" is not "d'osanni").
        if (typedIndex >= 0 || prefix == L"d" || prefix == L"c")
            return std::nullopt;
        if (auto inner = SuggestImpl(rest, false, {}); inner && inner->edits == 1)
            return Suggestion{ elided + inner->text, inner->confidence, inner->edits, true };
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<Autocorrector::Suggestion> Autocorrector::SuggestImpl(std::wstring_view typed, bool allowElision, std::wstring_view previous,
    std::wstring_view before, const std::function<bool(std::wstring_view)> &inModel, bool modelKnowsPair) const
{
    // Casing of the typed word goes to the suggestion: "Laltro" -> "L'altro".
    auto done = [&](std::optional<Suggestion> found)
    {
        if (found && std::iswupper(typed[0]))
            found->text[0] = static_cast<wchar_t>(std::towupper(found->text[0]));
        return found;
    };
    // "e'" is "è", too short for the rule below.
    if (typed.size() == 2 && (typed[1] == L'\'' || typed[1] == L'’') && (typed[0] == L'e' || typed[0] == L'E'))
        return done(Suggestion{ typed[0] == L'E' ? L"È" : L"è", 0.9f, 1, true });

    std::wstring lower(typed);
    for (auto &ch : lower)
        ch = static_cast<wchar_t>(Casing::Lower(ch));

    // Short words are skipped, except the listed three-letter accents ("puo", "gia").
    if (typed.size() < kMinCorrectableLength && !(lower == typed && ListedAccentOf(lower, previous)))
        return std::nullopt;

    if (auto accent = AccentFor(lower))
        return done(accent);
    if (lower == typed)
    {
        if (auto listed = ListedAccentOf(lower, previous))
            return done(listed);
        if (auto generic = GenericAccentOf(lower, previous))
            return done(generic);
    }
    if (auto doubled = DoubledLetterOf(lower))
        return done(doubled);

    // A word the dictionary has is not corrected, except to a one-slip word
    // that is far more common (see suspectFloor below): "domai" -> "domani".
    if (std::find(std::begin(kChatWords), std::end(kChatWords), lower) != std::end(kChatWords))
        return std::nullopt;
    const bool suspect = _dictionary.Contains(lower);
    if (allowElision)
    {
        if (auto elided = ElisionOf(lower))
            return done(elided);
    }

    const int64_t typedIndex = suspect ? _dictionary.Find(lower) : -1;
    const float suspectFloor = typedIndex >= 0
        ? kSuspectFrequencyRatio * static_cast<float>((std::max)(1, _dictionary.FrequencyAt(static_cast<uint32_t>(typedIndex))))
        : 0.0f;

    bool haveBest = false;
    uint32_t best = 0;
    float bestScore = 0.0f;
    float minFrequency = 0.0f;
    // The most the sentence can add to any candidate here (0 with no context rule).
    const float maxBonus = MaxContextBonus(before, previous, modelKnowsPair);
    float bestConfidence = -1.0f;
    int bestEdits = 1;

    // An apostrophe is typed on purpose (Shift+# on a German keyboard), not
    // by slipping onto a neighboring key, so a word that has one is only
    // ever corrected to another word that has one too ("didn'" ->
    // "didn't"). Without this, edit distance happily traded it away: "it's"
    // -> "Iris", "we're" -> "weird", "didn't" -> "disney" (before the
    // dictionary had "didn't" at all), German "geht's" -> "gehts".
    bool typedHasApostrophe = lower.find(L'\'') != std::wstring::npos;

    // One candidate. It's in the running only if it clears both bars: the
    // weighted distance in absolute terms, and the confidence - the
    // distance relative to the longer of the two words. Confidence (not
    // raw distance) ranks them: two candidates can tie on raw distance
    // (e.g. "hel" is one delete from "he" and one insert from "help")
    // while differing a lot in how *relatively* close they are once
    // length is accounted for - "help" (0.75 confidence) is a much better
    // match for "hel" than "he" (0.67) even though both are a single edit
    // away. Comparing raw distance let whichever got scanned first
    // (shorter candidates, scanned first) win ties it shouldn't have.
    const uint32_t typedMask = LetterMask(lower);
    const TypedWord typedWord(lower, _keyboard);
    _stats = {};
    auto consider = [&](uint32_t index, float sourceLimit)
    {
        ++_stats.considered;
        // Even a perfect match cannot score above 1 + the largest
        // frequency bonus. Recompute the inverse bound only on a new
        // winner. Leave slack for float rounding and preserve tie order.
        if (_dictionary.FrequencyAt(index) < minFrequency)
        {
            ++_stats.boundedOut;
            return;
        }
        std::wstring_view candidate = _dictionary.WordAt(index);
        if (typedHasApostrophe && candidate.find(L'\'') == std::wstring_view::npos)
            return;
        float candidateMaxLen = static_cast<float>((std::max)(lower.size(), candidate.size()));
        // The distance past which the candidate fails one bar or the other
        // (or the limit its source sets) - the cheap bound rules most
        // candidates out, and WeightedEditDistance gives up there for the
        // rest (a little leeway, so rounding never loses a candidate right
        // at the bar).
        float limit = (std::min)({ kMaxEditDistance, (1.0f - kConfidenceThreshold) * candidateMaxLen, sourceLimit }) + 0.01f;
        if (LowerBound(typedMask, lower.size(), _dictionary.LettersAt(index), candidate.size()) > limit)
        {
            ++_stats.boundedOut;
            return;
        }
        ++_stats.computed;
        int edits = 0;
        float distance = typedWord.DistanceTo(candidate, limit, edits);
        if (edits == 1 && candidate.size() == lower.size() + 1 && std::abs(distance - kInsertCost) < 0.001f)
            distance = kSingleInsertCost;
        float candidateConfidence = 1.0f - (distance / candidateMaxLen);
        if (candidateConfidence < kConfidenceThreshold || distance > kMaxEditDistance || distance > sourceLimit + 0.01f)
            return;
        // How common the word is breaks near-ties: "übet" is one
        // transposed pair from the rare "übte" (144) and one adjacent
        // key from "über" (196,855) - the slightly closer match must not
        // beat the far likelier word. Logarithmic and small, so a clearly closer match still
        // wins ("wnat" stays "want", not the more common "what"). An
        // exact tie keeps the candidate seen first: the typed first
        // letter's own bucket comes before the slipped ones, and within a
        // bucket the more frequent word (file order).
        // And every edit beyond the first counts against it, whatever the
        // word's length: the confidence spreads a second slip's cost over
        // the whole word, so that a common word two cheap slips away kept
        // beating the word one letter away ("Abbld": "bald" over "Abbild",
        // "Momnte": "konnte" over "Momente").
        // One slip of a finger (a neighbouring key, a swapped pair, a letter
        // doubled or left out, also the first one) leaves the word itself
        // open, and then how common the word is decides much more: "haten"
        // is "hatten", not "Hafen", "falche" "falsche", not "flache", "eisst"
        // "weisst", not the rare "wisst". Not for an extra letter (deleting
        // one costs more for a reason: "Gibtr" isn't "gibt"), not for a key
        // far from the right one (no slip: "fpt" isn't "fit"), not for two
        // changes ("bewrtung" isn't "Bewegung").
        bool oneSlip = edits == 1 && distance <= kFirstInsertCost + 0.001f &&
            std::abs(distance - kSubstituteDefaultCost) > 0.001f;
        if (suspect && (!oneSlip || _dictionary.FrequencyAt(index) < suspectFloor))
            return;
        float score = candidateConfidence +
            (oneSlip ? kSlipFrequencyWeight : kFrequencyWeight) * std::log10(static_cast<float>((std::max)(1, _dictionary.FrequencyAt(index)))) -
            kExtraEditCost * static_cast<float>(edits - 1);
        // The sentence breaks ties only: the bonus is added after the bars, and the
        // frequency bound below allows for its largest value.
        score += ContextBonus(before, previous, candidate, inModel);
        if (!haveBest || score > bestScore)
        {
            haveBest = true;
            bestScore = score;
            minFrequency = std::pow(10.0f, (score - 1.001f - maxBonus) / kSlipFrequencyWeight);
            best = index;
            bestConfidence = candidateConfidence;
            bestEdits = edits;
        }
    };

    // Which words to measure against. Only words within kMaxLengthDelta of
    // the typed word can pass the bars, and real typos overwhelmingly keep
    // the first letter, so the list is bucketed by first letter and length
    // (Dictionary::WordsBucket) and the typed letter's buckets are the main
    // scan - O(a few buckets) per keystroke, not O(the whole list).
    constexpr float kNoLimit = 1000.0f;
    const size_t n = lower.size();
    for (size_t len = n > kMaxLengthDelta ? n - kMaxLengthDelta : 0; len <= n + kMaxLengthDelta; ++len)
    {
        for (uint32_t index : _dictionary.WordsBucket(lower[0], len))
            consider(index, kNoLimit);
    }

    // The slips a first letter does suffer put the word under another
    // letter, so those are looked at too - the ones a slip reaches, not
    // every letter: "lch" doesn't become "ich", a first letter that's simply
    // wrong is no slip. A neighbouring key ("winnvoll" -> "sinnvoll"), or
    // the first two letters swapped ("hte" -> "the"): then the rest of the
    // word may have one cheap slip of its own ("winvoll") and no more - a
    // word further away than that, under another letter, is guesswork. So
    // its second letter is one of a few (the typed one, a key next to it,
    // the third letter if the two were swapped, the first doubled), which is
    // what keeps these scans small (Dictionary::WordsBucket by two letters).
    // One letter too many in front ("xsinnvoll") or too few ("chnell" ->
    // "schnell"): by direct lookup, since that letter could be any key.
    const float firstSlipLimit = kFirstSubstituteAdjacentCost + kDoubledLetterCost;
    std::wstring seconds(1, lower[1]);
    for (wchar_t second : std::wstring(_keyboard.NeighborsOf(lower[1])) + lower[2])
    {
        if (seconds.find(second) == std::wstring::npos)
            seconds += second;
    }
    const size_t minSlipLen = n > 1 ? n - 1 : 1;
    auto scanPair = [&](wchar_t first, wchar_t second, float sourceLimit)
    {
        for (size_t len = minSlipLen; len <= n + 1; ++len)
        {
            for (uint32_t index : _dictionary.WordsBucket(first, second, len))
                consider(index, sourceLimit);
        }
    };
    std::wstring_view neighbors = _keyboard.NeighborsOf(lower[0]);
    for (wchar_t neighbor : neighbors)
    {
        for (wchar_t second : seconds)
            scanPair(neighbor, second, firstSlipLimit);
        if (seconds.find(neighbor) == std::wstring::npos)
            scanPair(neighbor, neighbor, firstSlipLimit);
    }
    if (neighbors.find(lower[1]) == std::wstring_view::npos)
        scanPair(lower[1], lower[0], kFirstTransposeCost + kDoubledLetterCost);
    int64_t shorter = _dictionary.Find(std::wstring_view(lower).substr(1));
    if (shorter >= 0)
        consider(static_cast<uint32_t>(shorter), kNoLimit);
    std::wstring longer = L" " + lower;
    for (wchar_t key : _keyboard.Keys())
    {
        longer[0] = key;
        int64_t index = _dictionary.Find(longer);
        if (index >= 0)
            consider(static_cast<uint32_t>(index), kNoLimit);
    }

    if (!haveBest)
        return std::nullopt;

    // The dictionary's index is lowercase - restore real casing (e.g.
    // German nouns like "Haus") for the actual suggestion text.
    return Suggestion{ _dictionary.CanonicalCasingOf(std::wstring(_dictionary.WordAt(best))), bestConfidence, bestEdits };
}
