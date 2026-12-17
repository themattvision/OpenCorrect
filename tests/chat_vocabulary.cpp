#include "../macos/Session.h"
#include <fstream>
#include <iostream>
#include <chrono>
int main(int argc, char **argv) {
    SuggestionEngine engine;
    if(argc != 3 || !engine.Load(Utf8ToWide(argv[1]), L"it_IT")) return 1;
    MacTyping::Session session;
    TypingMemory::Profile profile;
    auto apply = [&](std::wstring text) {
        session.update(engine,profile,text,text.size(),true);
        auto edit=session.key(L' ');
        return text.substr(0,text.size()-edit.remove)+edit.insert;
    };
    std::ifstream input(argv[2]);
    std::string word;
    int total=0, changed=0, fixed=0, probes=0;
    auto start=std::chrono::steady_clock::now();
    while(input>>word) {
        auto w=Utf8ToWide(word);
        auto text=L"oggi "+w;
        if(apply(text)!=text+L" ") {
            if(changed++<15) std::cerr<<word<<" -> "<<WideToUtf8(apply(text))<<"\n";
        }
        ++total;
        if(w.size()<5) continue;
        for(size_t i=1;i+1<w.size();++i) {
            auto typo=w;
            std::swap(typo[i],typo[i+1]);
            if(typo==w || engine.GetPredictor().GetDictionary().Contains(typo)) continue;
            ++probes;
            if(apply(L"oggi "+typo)==text+L" ") ++fixed;
        }
    }
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start);
    std::cout<<total<<" checked, "<<changed<<" altered, "<<fixed<<"/"<<probes<<" adjacent swaps fixed in "<<ms.count()<<" ms\n";
    return !total || changed || !fixed;
}
