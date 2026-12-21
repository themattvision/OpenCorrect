#include "../macos/Session.h"
#include <iostream>
#include <cstdlib>
using namespace MacTyping;

static int passed;
static void check(bool result, const char *test)
{
    if (!result) {
        std::cerr << "FAIL " << test << '\n';
        std::exit(1);
    }
    ++passed;
}

int main(int argc, char **argv)
{
    SuggestionEngine engine;
    check(argc == 2 && engine.Load(Utf8ToWide(argv[1]), L"it_IT"), "dictionary");
    check(engine.NextItalian(L"Abbiamo ").at(0) == L"bisogno", "public model");
    check(engine.NextItalian(L"Ci becchiamo ").at(0) == L"dopo", "chat context");
    check(engine.NextItalian(L"Un caro ").at(0) == L"saluto", "greeting context");
    check(engine.NextItalian(L"Le confermo ").at(0) == L"che", "formal context");
    TypingMemory::Profile memory;
    Session s;
    auto show = [&](std::wstring text, bool mobile = true) {
        s.update(engine, memory, text, text.size(), mobile);
    };
    s.update(engine, memory, L"anch", 120, true);
    check(!s.active && s.labels[1].empty(), "do not replace partial words on truncated reads");
    show(L"voglio anch");
    check(s.labels[1] == L"anche" && s.active, "center");
    check(!s.matches(L"voglio anca", 11) && !s.matches(L"voglio anch", 15), "stale snapshot");
    auto change = s.key(L' ');
    check(change.remove == 4 && change.insert == L"anche ", "space");
    show(L"voglio anche ");
    s.applied(change);
    check(s.key(L'.').remove == 1 && s.key(L'.').insert == L".", "punctuation");
    auto undo = s.key(27);
    check(undo.remove == 6 && undo.insert == L"anch" && undo.learn, "undo");
    memory.Add(undo.learn);
    show(L"voglio anch");
    check(!s.active && s.key(L' ').insert == L" ", "one undo is enough");
    memory = {};
    show(L"voglio anch", false);
    check(!s.active, "completion disabled");
    show(L"1 perche");
    check(s.key(L' ').insert == L"perch\u00e9 ", "accent");
    show(L"Buona ");
    check(s.labels[1] == L"giornata" && s.key(L' ').insert == L" ", "next is click only");
    auto pick = s.pick(0);
    check(pick.insert == L"serata " && pick.learn, "explicit choice");
    memory.Add(pick.learn);
    memory.Add(pick.learn);
    show(L"Buona ");
    check(s.labels[1] == L"serata", "personal ranking");
    show(L"Buona");
    auto mark = s.key(L'!');
    check(mark.learn != 0, "valid punctuation");
    for (int i=0; i<3; ++i) memory.Add(mark.learn);
    show(L"Buona ");
    check(s.pick(2).insert == L"! " && s.pick(2).remove == 1, "mark replaces blank");
    for (auto [input, original, target] : {
        std::array<std::wstring,3>{L"Ho un amica", L"un amica", L"un'amica"},
        {L"Ho visto il il", L"il il", L"il"},
        {L"Io o fatto", L"Io o fatto", L"Io ho fatto"},
        {L"Ciao,come", L"Ciao,come", L"Ciao, come"}}) {
        show(input);
        check(!s.active && s.labels[1] == target && s.key(L' ').insert == L" ", "phrase click only");
        auto correction = s.pick(1);
        check(correction.remove == original.size() && correction.insert == target+L" ", "phrase range");
        check(s.pick(0).original.empty(), "keep literal does not arm undo");
        show(input.substr(0,input.size()-original.size()) + correction.insert);
        s.applied(correction);
        check(s.key(27).remove == correction.insert.size() && s.key(27).insert == original, "undo phrase click");
        show(L"edited");
        check(s.key(27).insert.empty(), "cannot undo stale phrase");
    }
    check(FindWordStart(L"Non so qual\u2019\u00e8") == 7 &&
          FindWordStart(L"Perch\u00e9") == 0 && FindWordStart(L"perch\u00e9.") == 7,
          "accented word boundaries in the default locale");
    show(L"Qual'\u00e8");
    auto automatic = s.key(L' ');
    check(s.active && automatic.remove == 6 && automatic.insert == L"Qual \u00e8 ", "automatic spelling phrase");
    show(automatic.insert);
    s.applied(automatic);
    check(s.key(27).insert == L"Qual'\u00e8", "undo automatic spelling phrase");
    auto rejectedPhrase = s.key(27).learn;
    check(rejectedPhrase != 0, "phrase rejection key");
    memory.Add(rejectedPhrase);
    memory.Add(rejectedPhrase);
    show(L"Qual'\u00e8");
    check(!s.active && s.labels[1] == L"Qual \u00e8", "phrase memory makes correction passive");
    memory = {};
    show(L"ciao come stai io stao");
    check(s.active && s.key(L' ').insert == L"sto ", "contextual Italian insertion");
    auto typo = s.key(L' ');
    show(L"io sto ");
    s.applied(typo);
    auto typoUndo = s.key(27);
    check(typoUndo.insert == L"stao" && typoUndo.learn, "contextual typo undo");
    memory.Add(typoUndo.learn);
    memory.Add(typoUndo.learn);
    show(L"io stao");
    check(!s.active, "contextual typo memory");
    memory = {};
    show(L"my brotehr");
    check(s.active && s.key(L' ').insert == L"brother ", "contextual English transposition");
    show(L"my brothr");
    check(s.active && s.key(L' ').insert == L"brother ", "contextual English omission");
    show(L"ciao come stai io sto bene brotehr");
    check(s.active && s.key(L' ').insert == L"brother ", "English typo in conversation");
    show(L"brotehr");
    check(s.active && s.key(L' ').insert == L"brother ", "English transposition alone");
    show(L"io sto");
    check(!s.active || s.key(L' ').insert == L" ", "known word protected");
    show(L"my Example.brotehr");
    check(!s.active, "contextual URL protected");
    show(L"my Matteo");
    check(!s.active, "contextual name protected");
    for (auto [input,expected] : std::initializer_list<std::pair<std::wstring,std::wstring>>{
        {L"qui non ha lavoraot",L"lavorato "}, {L"sia andra",L"andrà "},
        {L"ac perche",L"perché "}, {L"che prender eun",L"prendere un "},
        {L"devo mandar ela",L"mandare la "},{L"rosso corca troia",L"porca troia "}}) {
        show(input);
        if (s.key(L' ').insert != expected) std::cerr << WideToUtf8(input) << " got " << WideToUtf8(s.key(L' ').insert) << "\n";
        check(s.key(L' ').insert == expected,"chat regression");
    }
    Writing::Options custom;
    check(Writing::Parse(L"un esempio => prova\n@org.example.app=off",L"org.example.app",custom), "profile");
    engine.SetWriting(custom);
    show(L"Buona ");
    check(s.labels[1].empty() && !s.active, "disabled app also hides next words");
    check(Writing::Parse(L"un esempio => prova\n@org.example.app=off",L"org.example.other",custom), "other app");
    engine.SetWriting(custom);
    show(L"Scrivo un esempio");
    check(s.pick(1).insert == L"prova " && !s.active, "literal rule stays click only");
    engine.SetWriting(Writing::Options{});
    show(L"nome@anch");
    check(!s.active && !s.key(L',').learn, "structured input");
    show(L"Oggi \u00e8 una splendida giorn");
    check(s.labels[1] == L"giornata", "phrase");
    // Backspace right after a correction restores the typed word; completions keep plain Backspace.
    show(L"ac perche");
    auto fix = s.key(L' ');
    check(fix.insert == L"perché ", "backspace correction");
    show(L"ac perché ");
    s.applied(fix);
    auto restore = s.key(127);
    check(restore.remove == fix.insert.size() && restore.insert == L"perche" && restore.reverted && restore.learn,
          "backspace restores typed word");
    show(L"ac perché x");
    check(s.key(127).insert.empty(), "backspace after typing again is plain");
    show(L"voglio anch");
    auto done = s.key(L' ');
    show(L"voglio anche ");
    s.applied(done);
    auto completionUndo = s.key(127);
    check(completionUndo.remove == done.insert.size() && completionUndo.insert == L"anch" && completionUndo.reverted &&
          completionUndo.learn, "backspace restores completed word");
    memory.Add(completionUndo.learn);
    show(L"voglio anch");
    check(!s.active && s.key(L' ').insert == L" ", "reverted completion is not applied again");
    // A short word stays as typed on Space: "omi" is not completed to "omicidio".
    show(L"ciao omi");
    check(!s.active && s.key(L' ').remove == 0 && s.key(L' ').insert == L" ", "short word is not completed by space");
    show(L"ciao");
    check(s.key(127).remove == 0 && s.key(127).insert.empty(), "backspace without correction is plain");
    s = {};
    check(!s.matches(L"", 0) && s.pick(1).insert.empty() && s.key(27).insert.empty(), "focus loss");
    std::cout << passed << " macOS session checks passed\n";
}
