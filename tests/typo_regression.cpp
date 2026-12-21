// Regressione sugli errori di battitura comuni: ogni caso (digitato, atteso) deve
// essere corretto, e ogni parola giusta digitata deve restare com'e.
// Uso: typo_regression <cartella dizionari>
#include "../macos/Session.h"
#include <iostream>
#include <vector>

using namespace MacTyping;

struct Case { const wchar_t *typed, *expected; };

static const Case corrections[] = {
    {L"laltro", L"l'altro"},
    {L"laltor", L"l'altro"},
    {L"lultimo", L"l'ultimo"},
    {L"lalbero", L"l'albero"},
    {L"lanno", L"l'anno"},
    {L"lamico", L"l'amico"},
    {L"lamica", L"l'amica"},
    {L"lacqua", L"l'acqua"},
    {L"lestate", L"l'estate"},
    {L"lamore", L"l'amore"},
    {L"Laltro", L"L'altro"},
    {L"dellamico", L"dell'amico"},
    {L"dellaltro", L"dell'altro"},
    {L"dallaltro", L"dall'altro"},
    {L"sullaltro", L"sull'altro"},
    {L"nellaltro", L"nell'altro"},
    {L"quellaltro", L"quell'altro"},
    {L"unamica", L"un'amica"},
    {L"unaltra", L"un'altra"},
    {L"dellora", L"dell'ora"},
    {L"cosi'", L"così"},
    {L"gia'", L"già"},
    {L"piu'", L"più"},
    {L"citta'", L"città"},
    {L"verita'", L"verità"},
    {L"liberta'", L"libertà"},
    {L"perche'", L"perché"},
    {L"beene", L"bene"},
    {L"cossa", L"cosa"},
    {L"alora", L"allora"},
    {L"ogi", L"oggi"},
    {L"belo", L"bello"},
    {L"bebe", L"bene"},
    {L"comuqnue", L"comunque"},
    {L"qaundo", L"quando"},
    {L"semrpe", L"sempre"},
    {L"cuao", L"ciao"},
    {L"domanni", L"domani"},
    {L"domatina", L"domattina"},
    {L"ristorant", L"ristorante"},
    {L"naturalmnte", L"naturalmente"},
    {L"sbagiato", L"sbagliato"},
    {L"contnuare", L"continuare"},
    {L"bisongo", L"bisogno"},
    {L"ocme", L"come"},
    {L"vorrie", L"vorrei"},
};

// Parole giuste: digitate cosi come sono, non devono cambiare.
static const wchar_t *untouched[] = {
    L"lago", L"lana", L"luna", L"dato", L"dopo", L"dalla", L"cane", L"cosa", L"undici", L"unico",
    L"Lucia", L"Lavoro", L"casa", L"anno", L"ora", L"altro", L"amico", L"amica", L"acqua", L"estate",
    L"amore", L"isola", L"tutto", L"bene", L"bello", L"oggi", L"ciao", L"grazie", L"mamma", L"fatto",
    L"tutti", L"scuola", L"sole", L"libro", L"mare", L"Roma", L"Milano", L"perché", L"così", L"più",
    L"città", L"è", L"può", L"ancora", L"la", L"si", L"da", L"li", L"ne", L"te", L"se", L"l'altro",
    L"dell'amico", L"un'amica", L"lunedì", L"dono", L"sono", L"lavoro", L"lupo", L"lama", L"dormire",
};

static std::vector<std::wstring> Split(const std::wstring &s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L' ') { if (!cur.empty()) out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

static std::wstring Trim(std::wstring s) {
    while (!s.empty() && s.back() == L' ') s.pop_back();
    return s;
}

// Digita ogni parola carattere per carattere e preme Spazio, come l'app.
static std::wstring Type(const SuggestionEngine &engine, const std::vector<std::wstring> &tokens) {
    Session session;
    TypingMemory::Profile memory;
    std::wstring buffer;
    for (const auto &token : tokens) {
        for (size_t k = 1; k <= token.size(); ++k) {
            auto text = buffer + token.substr(0, k);
            session.update(engine, memory, text, text.size(), true);
        }
        auto text = buffer + token;
        auto edit = session.key(L' ');
        auto result = text.substr(0, text.size() - edit.remove) + edit.insert;
        session.update(engine, memory, result, result.size(), true);
        session.applied(edit);
        buffer = result;
    }
    return buffer;
}

// Esc dopo una correzione automatica: la parola torna com'era digitata, e alla
// riscrittura con Spazio non viene piu corretta ne suggerita (una sola annullata basta).
static int UndoCheck(const SuggestionEngine &engine) {
    Session session;
    TypingMemory::Profile memory;
    const std::wstring ctx = L"Ciao come stai io sto bene ";
    auto typeWord = [&](const std::wstring &buffer, const std::wstring &token) {
        for (size_t k = 1; k <= token.size(); ++k) {
            auto text = buffer + token.substr(0, k);
            session.update(engine, memory, text, text.size(), true);
        }
        auto text = buffer + token;
        auto edit = session.key(L' ');
        auto result = text.substr(0, text.size() - edit.remove) + edit.insert;
        session.update(engine, memory, result, result.size(), true);
        session.applied(edit);
        return result;
    };
    int failed = 0;
    auto corrected = typeWord(ctx, L"tuto");
    if (corrected != ctx + L"tutto ") { ++failed; std::cerr << "UNDO: prima correzione assente\n"; }
    auto undo = session.key(27);
    memory.Add(undo.learn);
    auto restored = corrected.substr(0, corrected.size() - undo.remove) + undo.insert;
    if (restored != ctx + L"tuto") { ++failed; std::cerr << "UNDO: Esc non ripristina\n"; }
    session.update(engine, memory, restored, restored.size(), true);
    if (session.active) { ++failed; std::cerr << "UNDO: ancora sottolineata\n"; }
    auto again = typeWord(ctx, L"tuto");
    if (again != ctx + L"tuto ") { ++failed; std::cerr << "UNDO: riscritta ancora corretta in " << WideToUtf8(again) << "\n"; }
    return failed;
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    SuggestionEngine engine;
    if (!engine.Load(Utf8ToWide(argv[1]), L"it_IT")) { std::cerr << "load failed\n"; return 1; }
    const std::wstring ctx = L"Ciao come stai io sto bene ";
    int failed = 0;
    for (const auto &c : corrections) {
        auto buffer = Type(engine, Split(ctx + c.typed));
        auto result = Trim(buffer.substr(ctx.size()));
        if (result != c.expected) {
            ++failed;
            std::cerr << "CORREZIONE " << WideToUtf8(c.typed) << " -> " << WideToUtf8(result)
                      << " (atteso " << WideToUtf8(c.expected) << ")\n";
        }
    }
    for (const wchar_t *word : untouched) {
        auto buffer = Type(engine, Split(ctx + word));
        auto result = Trim(buffer.substr(ctx.size()));
        if (result != word) {
            ++failed;
            std::cerr << "MODIFICATA " << WideToUtf8(word) << " -> " << WideToUtf8(result) << '\n';
        }
    }
    failed += UndoCheck(engine);
    std::cout << "typo_regression: " << std::size(corrections) << " correzioni, "
              << std::size(untouched) << " parole giuste, " << failed << " errori\n";
    return failed == 0 ? 0 : 1;
}
