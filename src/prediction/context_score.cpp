#include "context_score.h"

#include <algorithm>

namespace
{
    // Words that take a past participle after them (ho mangiato, sono andato).
    constexpr std::wstring_view kAuxiliary[] = { L"ho", L"hai", L"ha", L"abbiamo", L"avete", L"hanno",
        L"ero", L"eri", L"era", L"eravamo", L"erano", L"avevo", L"avevi", L"aveva", L"avevamo", L"avevate",
        L"avevano", L"stato", L"stata", L"stati", L"state", L"sono", L"sei", L"è", L"siamo", L"siete",
        L"sarà", L"avrà", L"avrei", L"avresti", L"avrebbe", L"sarebbe", L"abbia", L"sia", L"avere",
        L"essere", L"aver" };
    constexpr std::wstring_view kParticipleEnd[] = { L"ato", L"ata", L"ati", L"ate", L"uto", L"uta", L"uti",
        L"ute", L"ito", L"ita", L"iti", L"ite", L"tto", L"tta", L"tti", L"tte", L"sso", L"ssa", L"sto", L"rto", L"so" };

    // Words that take an infinitive after them (devo scrivere, senza capire).
    constexpr std::wstring_view kBeforeInfinitive[] = { L"di", L"a", L"da", L"per", L"senza", L"devo", L"deve",
        L"devi", L"dobbiamo", L"devono", L"posso", L"può", L"puoi", L"possiamo", L"possono", L"voglio", L"vuole",
        L"vuoi", L"vogliamo", L"vogliono", L"so", L"sai", L"sa", L"vorrei", L"vorresti", L"potrei", L"dovrei",
        L"bisogna", L"basta", L"provo", L"prova", L"cerco", L"cerca" };
    constexpr std::wstring_view kInfinitiveEnd[] = { L"are", L"ere", L"ire", L"arre", L"urre", L"orre" };

    // Forms of stare that take a gerund after them (sto scrivendo).
    constexpr std::wstring_view kStaying[] = { L"sto", L"stai", L"sta", L"stiamo", L"stanno", L"stavo", L"stava", L"stavano" };
    constexpr std::wstring_view kGerundEnd[] = { L"ando", L"endo" };

    // After an auxiliary, these endings (infinitive, gerund, plain -i) are wrong too.
    constexpr std::wstring_view kNotParticipleEnd[] = { L"i", L"are", L"ere", L"ire", L"ando", L"endo" };

    // Determiners and the ending their noun or adjective takes.
    constexpr std::wstring_view kMasculineSingular[] = { L"il", L"un", L"lo", L"uno", L"questo", L"quel", L"mio", L"tuo", L"suo", L"nostro", L"vostro" };
    constexpr std::wstring_view kFeminineSingular[] = { L"la", L"una", L"questa", L"quella", L"mia", L"tua", L"sua" };
    constexpr std::wstring_view kMasculinePlural[] = { L"i", L"gli", L"questi", L"quei", L"miei", L"tuoi", L"suoi" };
    constexpr std::wstring_view kFemininePlural[] = { L"le", L"queste", L"quelle", L"mie", L"tue", L"sue" };

    template <size_t N>
    bool In(std::wstring_view word, const std::wstring_view (&list)[N])
    {
        return std::find(std::begin(list), std::end(list), word) != std::end(list);
    }

    template <size_t N>
    bool EndsIn(std::wstring_view word, const std::wstring_view (&endings)[N], size_t minLength = 0)
    {
        if (word.size() < minLength) return false;
        for (auto ending : endings)
            if (word.size() >= ending.size() && word.substr(word.size() - ending.size()) == ending) return true;
        return false;
    }

    bool EndsWith(std::wstring_view word, wchar_t letter)
    {
        return !word.empty() && word.back() == letter;
    }
}

float ContextBonus(std::wstring_view prev2, std::wstring_view prev1, std::wstring_view candidate,
    const std::function<bool(std::wstring_view)> &modelHas)
{
    if (prev1.empty() || candidate.empty()) return 0.0f;
    float bonus = 0.0f;

    // R1: after an auxiliary, a past participle; a gerund is wrong there.
    if (In(prev1, kAuxiliary))
    {
        if (EndsIn(candidate, kParticipleEnd, 5)) bonus += 0.3f;
        else if (EndsIn(candidate, kNotParticipleEnd)) bonus -= 0.1f;
    }

    // R2: after a verb or preposition that takes an infinitive, an infinitive;
    // after stare, a gerund.
    if (In(prev1, kBeforeInfinitive) && EndsIn(candidate, kInfinitiveEnd)) bonus += 0.15f;
    if (In(prev1, kStaying) && EndsIn(candidate, kGerundEnd)) bonus += 0.15f;

    // R3: the determiner before the word sets the ending of the next word.
    if (In(prev1, kMasculineSingular) && EndsWith(candidate, L'o')) bonus += 0.1f;
    if (In(prev1, kFeminineSingular) && EndsWith(candidate, L'a')) bonus += 0.1f;
    if (In(prev1, kMasculinePlural) && EndsWith(candidate, L'i')) bonus += 0.1f;
    if (In(prev1, kFemininePlural) && EndsWith(candidate, L'e')) bonus += 0.1f;

    // R4: determiner, noun or adjective, and the candidate agrees with both.
    // Plural agreement counts half: two plural nouns in a row are common ("gli amici pomeriggi").
    if (!prev2.empty())
    {
        const wchar_t last = prev1.back();
        if (In(prev2, kMasculineSingular) && last == L'o' && EndsWith(candidate, L'o')) bonus += 0.1f;
        if (In(prev2, kFeminineSingular) && last == L'a' && EndsWith(candidate, L'a')) bonus += 0.1f;
        if (In(prev2, kMasculinePlural) && last == L'i' && EndsWith(candidate, L'i')) bonus += 0.05f;
        if (In(prev2, kFemininePlural) && last == L'e' && EndsWith(candidate, L'e')) bonus += 0.05f;
    }

    // R5: the Italian context model expects the candidate after the two words.
    if (!prev2.empty() && modelHas && modelHas(candidate)) bonus += 0.2f;

    return std::clamp(bonus, kContextBonusMin, kContextBonusMax);
}

float MaxContextBonus(std::wstring_view prev2, std::wstring_view prev1, bool modelKnowsPair)
{
    // The most ContextBonus can add to any candidate after these two words:
    // the same rules without the candidate. Autocorrector prunes with it.
    if (prev1.empty()) return 0.0f;
    float bonus = 0.0f;
    if (In(prev1, kAuxiliary)) bonus += 0.3f;
    if (In(prev1, kBeforeInfinitive)) bonus += 0.15f;
    if (In(prev1, kStaying)) bonus += 0.15f;
    if (In(prev1, kMasculineSingular) || In(prev1, kFeminineSingular) || In(prev1, kMasculinePlural) || In(prev1, kFemininePlural))
        bonus += 0.1f;
    if (!prev2.empty())
    {
        const wchar_t last = prev1.back();
        if ((In(prev2, kMasculineSingular) && last == L'o') || (In(prev2, kFeminineSingular) && last == L'a') ||
            (In(prev2, kMasculinePlural) && last == L'i') || (In(prev2, kFemininePlural) && last == L'e'))
            bonus += 0.1f;
        if (modelKnowsPair) bonus += 0.2f;
    }
    return std::min(bonus, kContextBonusMax);
}
