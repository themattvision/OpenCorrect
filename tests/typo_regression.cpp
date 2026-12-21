// Regressione sugli errori di battitura comuni: ogni caso (digitato, atteso) deve
// essere corretto, e ogni parola giusta digitata deve restare com'e.
// Uso: typo_regression <cartella dizionari>
#include "../macos/Session.h"
#include <iostream>
#include <string>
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
    {L"capacita", L"capacità"}, {L"qualita", L"qualità"}, {L"felicita", L"felicità"},
    {L"possibilita", L"possibilità"}, {L"realta", L"realtà"},
    {L"posibile", L"possibile"}, {L"atenzione", L"attenzione"}, {L"bela", L"bella"},
    {L"ofrire", L"offrire"}, {L"pizeria", L"pizzeria"}, {L"ragaza", L"ragazza"},
    {L"tuto", L"tutto"}, {L"caminare", L"camminare"}, {L"apuntamento", L"appuntamento"},
};

// Parole giuste: digitate cosi come sono, non devono cambiare.
static const wchar_t *untouched[] = {
    L"lago", L"lana", L"luna", L"dato", L"dopo", L"dalla", L"cane", L"cosa", L"undici", L"unico",
    L"Lucia", L"Lavoro", L"casa", L"anno", L"ora", L"altro", L"amico", L"amica", L"acqua", L"estate",
    L"amore", L"isola", L"tutto", L"bene", L"bello", L"oggi", L"ciao", L"grazie", L"mamma", L"fatto",
    L"tutti", L"scuola", L"sole", L"libro", L"mare", L"Roma", L"Milano", L"perché", L"così", L"più",
    L"città", L"è", L"può", L"ancora", L"la", L"si", L"da", L"li", L"ne", L"te", L"se", L"l'altro",
    L"dell'amico", L"un'amica", L"lunedì", L"dono", L"sono", L"lavoro", L"lupo", L"lama", L"dormire",
    L"pensiero", L"mistero", L"visita", L"capita", L"esita", L"sospira", L"respiro", L"fato", L"ano", L"pala",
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

// Spazio non completa una parola corta (omi non diventa omicidio), ma completa le parole
// sensate (anch, buongior). Ogni frase è digitata parola per parola.
static int ShortWordCheck(const SuggestionEngine &engine) {
    struct Phrase { const wchar_t *typed, *expected; };
    static const Phrase phrases[] = {
        // Typed at the start of the text, so the first word gets its sentence capital.
        {L"ciao omi come stai", L"Ciao omi come stai"},
        {L"ciao dom", L"Ciao dom"},
        {L"il sol splende", L"Il sol splende"},
        {L"un mar profondo", L"Un mar profondo"},
        {L"la cas", L"La cas"},
        {L"voglio anch", L"Voglio anche"},
        {L"ciao anch", L"Ciao anche"},
        {L"buongior", L"Buongiorno"},
    };
    int failed = 0;
    for (const auto &p : phrases) {
        auto result = Trim(Type(engine, Split(p.typed)));
        if (result != p.expected) {
            ++failed;
            std::cerr << "PAROLA CORTA " << WideToUtf8(p.typed) << " -> " << WideToUtf8(result)
                      << " (atteso " << WideToUtf8(p.expected) << ")\n";
        }
    }
    return failed;
}

// Frase intera digitata parola per parola: la parola all'indice (dalla prima, da zero)
// deve essere quella del senso della frase, non solo la piu vicina alla battitura.
struct Sentence { const wchar_t *typed; size_t index; const wchar_t *expected; };

static const Sentence contextual[] = {
    {L"broder devo dire che laltro giorno hai spaccarto", 7, L"spaccato"},
    {L"hai mangiat", 1, L"mangiato"},
    {L"ho scrito", 1, L"scritto"},
    {L"devo scrivre", 1, L"scrivere"},
    {L"sto scrivedo", 1, L"scrivendo"},
    {L"un progetto nuvo", 2, L"nuovo"},
    {L"la casa nuva", 2, L"nuova"},
    {L"i miei amcii", 2, L"amici"},
    // Limite noto: "fratelo" (doppia dimenticata) non arriva alla correzione, IsItalianForm lo legge come "frate"+"lo".
    {L"ho gia finito", 1, L"già"},
    {L"ti dico che io daro", 4, L"darò"}, {L"ti dico che verra", 3, L"verrà"},
    {L"ti dico che io verro", 4, L"verrò"}, {L"ti dico che lui stara", 4, L"starà"},
    {L"ti dico che io sapro", 4, L"saprò"}, {L"ti dico che lui dira", 4, L"dirà"},
    {L"ti dico che io avro", 4, L"avrò"}, {L"oggi lui chissa", 2, L"chissà"},
    {L"la mia eta", 2, L"età"}, {L"non so se tornero domani", 3, L"tornerò"},
    {L"quando portero il pane", 1, L"porterò"}, {L"ti dico che lui piacera", 4, L"piacerà"},
    {L"ti dico che lui finira", 4, L"finirà"},
};

// The word at index n of a space-separated text, or empty.
static std::wstring NthWord(const std::wstring &text, size_t n) {
    size_t pos = 0;
    for (size_t k = 0;; ++k) {
        size_t next = text.find(L' ', pos);
        if (k == n) return text.substr(pos, next == std::wstring::npos ? std::wstring::npos : next - pos);
        if (next == std::wstring::npos) return {};
        pos = next + 1;
    }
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
    for (const auto &s : contextual) {
        auto result = Trim(Type(engine, Split(std::wstring(s.typed))));
        auto word = NthWord(result, s.index);
        if (word != s.expected) {
            ++failed;
            std::cerr << "CONTESTO " << WideToUtf8(s.typed) << " -> " << WideToUtf8(result)
                      << " (parola " << s.index << ": atteso " << WideToUtf8(s.expected) << ")\n";
        }
    }
    failed += UndoCheck(engine);
    failed += ShortWordCheck(engine);
    std::cout << "typo_regression: " << std::size(corrections) << " correzioni, "
              << std::size(untouched) << " parole giuste, " << failed << " errori\n";
    return failed == 0 ? 0 : 1;
}
