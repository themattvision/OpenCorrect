#include "writing.h"
#include "suggestion_engine.h"
#include "casing.h"
#include <algorithm>

namespace Writing {
namespace {
using View = std::wstring_view;
bool letter(wchar_t c) {
    auto lower = Casing::Base(Casing::Lower(c));
    return lower >= L'a' && lower <= L'z';
}
bool boundary(View text, size_t start, bool full) {
    return start == 0 ? full : View(L" \t\r\n(\u00ab\"").find(text[start-1]) != View::npos;
}
std::wstring fold(View text) {
    std::wstring result(text);
    for (auto &c : result) c = c == 0x2019 ? L'\'' : Casing::Lower(c);
    return result;
}
struct Rule { View from, to; const wchar_t *id; bool automatic=false; };
constexpr Rule rules[] = {
    {L"qual'è",L"qual è",L"qual",true},
    {L"qual'e",L"qual è",L"qual"},
    {L"qualè",L"qual è",L"qual"},
    {L"un amica",L"un'amica",L"elisione"},
    {L"un altra",L"un'altra",L"elisione"},
    {L"un occasione",L"un'occasione",L"elisione"},
    {L"un idea",L"un'idea",L"elisione"},
    {L"un ora",L"un'ora",L"elisione"},
    {L"un opportunità",L"un'opportunità",L"elisione"},
    {L"un azienda",L"un'azienda",L"elisione"},
    {L"mi ai chiamato",L"mi hai chiamato",L"hai"},
    {L"mi ai detto",L"mi hai detto",L"hai"},
    {L"lo visto",L"l'ho visto",L"pronome"},
    {L"lo fatto",L"l'ho fatto",L"pronome"},
    {L"ce qualcuno",L"c'è qualcuno",L"esserci"},
    {L"ce qualcosa",L"c'è qualcosa",L"esserci"},
    {L"non centra niente",L"non c'entra niente",L"entrare"},
    {L"se e vero",L"se è vero",L"essere"},
    {L"che e stato",L"che è stato",L"essere"},
    {L"non e possibile",L"non è possibile",L"essere"},
    {L"non e vero",L"non è vero",L"essere"},
    {L"lui e stato",L"lui è stato",L"essere"},
    {L"lei e stata",L"lei è stata",L"essere"}
};
constexpr Rule auxiliaries[] = {
    {L"io o",L"io ho",L"ho"}, {L"tu ai",L"tu hai",L"hai"},
    {L"lui a",L"lui ha",L"ha"}, {L"lei a",L"lei ha",L"ha"},
    {L"loro anno",L"loro hanno",L"hanno"}
};
constexpr View participles[] = {L"fatto",L"visto",L"detto",L"chiesto",L"preso",L"capito",L"avuto",
    L"parlato",L"risposto",L"comprato",L"mandato",L"chiamato",L"scritto",L"ricevuto",L"letto",L"finito",
    L"mangiato",L"inviato",L"trovato",L"potuto",L"deciso",L"cercato",L"dato",L"lasciato",L"pensato"};
constexpr View intentional[] = {L"piano",L"poco",L"così",L"via",L"quasi",L"molto",L"bene",L"forte",
    L"già",L"no",L"sì",L"si",L"proprio",L"ciao",L"dai",L"vero",L"mai",L"subito",L"tanto",L"ancora"};
}

bool Options::Enabled(View id) const {
    return mode!=Mode::Off && std::find(disabled.begin(),disabled.end(),id)==disabled.end();
}
bool Options::Protected(View word) const {
    return std::find(protectedWords.begin(),protectedWords.end(),word)!=protectedWords.end();
}

// Parse a bounded list of literal directives. Never interpret regex, paths or executable content.
bool Parse(View config, View app, Options &result) {
    if (config.size()>4096 || config.find(L'\0')!=View::npos) return false;
    Options parsed;
    const auto name=fold(app);
    auto matches=[&](std::initializer_list<View> names){
        return std::find(names.begin(),names.end(),name)!=names.end();
    };
    if (matches({L"code.exe",L"devenv.exe",L"com.microsoft.vscode",L"com.apple.dt.xcode"})) parsed.mode=Mode::Technical;
    if (matches({L"whatsapp.exe",L"telegram.exe",L"slack.exe",L"net.whatsapp.whatsapp",L"ru.keepcoder.telegram",L"com.tinyspeck.slackmacgap"})) parsed.mode=Mode::Chat;
    if (matches({L"outlook.exe",L"olk.exe",L"thunderbird.exe",L"com.apple.mail",L"com.microsoft.outlook"})) parsed.mode=Mode::Professional;
    if (matches({L"winword.exe",L"soffice.bin",L"com.microsoft.word",L"com.apple.iwork.pages"})) parsed.mode=Mode::Document;
    if (matches({L"cmd.exe",L"powershell.exe",L"pwsh.exe",L"windowsterminal.exe",L"com.apple.terminal",L"com.googlecode.iterm2"})) parsed.mode=Mode::Off;

    auto valid=[](View s){
        return !s.empty() && s.size()<=40 && letter(s.front()) && letter(s.back()) &&
            s.find(L"  ")==View::npos && std::all_of(s.begin(),s.end(),[](wchar_t c){
                return letter(c) || c==L' ' || c==L'\'' || c==0x2019;
            });
    };
    size_t count=0;
    while (!config.empty()) {
        auto sep=config.find(L'\n');
        auto line=config.substr(0,sep);
        config=sep==View::npos ? View{} : config.substr(sep+1);
        if (line.ends_with(L'\r')) line.remove_suffix(1);
        if (line.empty()) continue;
        if (++count>64 || line.size()>128) return false;
        if (line.front()==L'@') {
            auto eq=line.find(L'=');
            if (eq==View::npos || eq<2) return false;
            auto id=fold(line.substr(1,eq-1));
            if (!std::all_of(id.begin(),id.end(),[](auto c){return letter(c) || (c>=L'0' && c<=L'9') ||
                    c==L'.' || c==L'-' || c==L'_';})) return false;
            constexpr View names[]={L"generale",L"chat",L"professionale",L"documento",L"tecnico",L"off"};
            auto mode=std::find(std::begin(names),std::end(names),line.substr(eq+1));
            if (mode==std::end(names)) return false;
            if (id==name) parsed.mode=static_cast<Mode>(mode-std::begin(names));
        } else if (line.starts_with(L"-parola ")) {
            auto word=line.substr(8);
            if (!valid(word) || word.find(L' ')!=View::npos) return false;
            parsed.protectedWords.push_back(fold(word));
        } else if (line.front()==L'-') {
            auto id=line.substr(1);
            auto has=[&](auto &list) {
                return std::any_of(std::begin(list),std::end(list),[&](auto &r){return r.id==id || r.from==id;});
            };
            if (id!=L"ripetizione" && id!=L"spazi" && !has(rules) && !has(auxiliaries)) return false;
            parsed.disabled.emplace_back(id);
        } else {
            auto pos=line.find(L" => ");
            if (pos==View::npos) return false;
            auto from=fold(line.substr(0,pos));
            auto to=line.substr(pos+4);
            if (!valid(from) || !valid(to) || from==fold(to)) return false;
            for (auto &entry : parsed.custom) if (entry.first==from) return false;
            parsed.custom.emplace_back(from,to);
        }
    }
    std::stable_sort(parsed.custom.begin(),parsed.custom.end(),[](auto &a,auto &b){return a.first.size()>b.first.size();});
    // Do not feed draft or settings edits back into the native typing service.
    if (name==L"predictiveinputtray.exe") parsed.mode=Mode::Off;
    result=std::move(parsed);
    return true;
}

std::wstring Help() {
    return L"Una regola per riga, fino a 64. Esempi\n"
           L"buon giorno => buongiorno   (solo clic)\n"
           L"-ripetizione   oppure   -spazi   oppure   -parola piu\n"
           L"@outlook.exe=professionale   oppure   @com.apple.mail=professionale\n"
           L"Modalità disponibili   generale, chat, professionale, documento, tecnico, off";
}

void Refine(View text, bool full, Suggestions &s, const Options &options) {
    if (s.word.size()>32) return;
    if (s.word.empty()) {
        if (text.size()<3 || text[text.size()-2]!=L' ' || View(L".,;:!?").find(text.back())==View::npos ||
            options.mode==Mode::Chat || options.mode==Mode::Technical || !options.Enabled(L"spazi")) return;
        auto end=text.size()-2, start=end;
        while (start && end-start<24 && letter(text[start-1])) --start;
        if (start==end || !boundary(text,start,full)) return;
        s.wordStart=start;
        s.word=text.substr(start);
        s.middle=std::wstring(text.substr(start,end-start))+text.back();
        s.phrase=true;
        s.why=L"spazi";
        return;
    }
    auto tail = text.substr(text.size()>64 ? text.size()-64 : 0);
    auto lower = fold(tail);
    auto eligible = [&](View suffix) {
        return lower.ends_with(suffix) && boundary(text,text.size()-suffix.size(),full);
    };
    auto offer = [&](size_t n, std::wstring replacement, const wchar_t *id, bool automatic=false) {
        const auto start = text.size()-n;
        auto typed = text.substr(start);
        if (typed.empty() || replacement.empty() || typed==replacement) return;
        if (Casing::Lower(typed.front())!=typed.front()) replacement[0]=Casing::Upper(replacement[0]);
        if (std::all_of(typed.begin(),typed.end(),[](auto c){return c==Casing::Upper(c);}))
            std::transform(replacement.begin(),replacement.end(),replacement.begin(),Casing::Upper);
        s = {};
        s.wordStart=start;
        s.word=typed;
        s.middle=std::move(replacement);
        s.middleIsActive=automatic;
        s.phrase=true;
        s.why=id;
    };
    for (auto &entry : options.custom) {
        if (eligible(entry.first)) {
            offer(entry.first.size(),entry.second,L"personalizzata");
            return;
        }
    }
    if (options.mode==Mode::Technical || options.mode==Mode::Off) return;
    if (options.Enabled(L"spazi") && !options.Protected(s.word)) {
        // A space one key early, as in "prender eun" or "mandar ela".
        auto cut = tail.rfind(L' ');
        if (cut != View::npos && cut > 0) {
            auto prev = tail.rfind(L' ',cut-1);
            auto start = prev==View::npos ? 0 : prev+1;
            auto left = tail.substr(start,cut-start), right = tail.substr(cut+1);
            if (left.size()>=4 && left.ends_with(L'r') && right.starts_with(L'e') &&
                boundary(text,text.size()-tail.size()+start,full) &&
                std::all_of(left.begin(),left.end(),letter) && !options.Protected(left)) {
                constexpr View suffixes[] = {L"un",L"una",L"uno",L"la",L"il",L"le",L"lo",L"gli",L"dei",L"del",L"della"};
                for (auto article:suffixes) if (right.substr(1)==article &&
                    (left.ends_with(L"ar") || left.ends_with(L"er") || left.ends_with(L"ir"))) {
                    offer(tail.size()-start,std::wstring(left)+L"e "+std::wstring(article),L"spazi",true);
                    return;
                }
            }
        }
    }
    if (options.Enabled(L"accenti") && s.word==L"andra" && eligible(L"andra") && !options.Protected(s.word)) {
        offer(5,L"andrà",L"accenti",true);
        return;
    }
    if (options.Enabled(L"refusi") && eligible(L"corca troia") &&
        !options.Protected(L"corca") && !options.Protected(L"troia")) {
        offer(11,L"porca troia",L"refusi",true);
        return;
    }
    for (auto &rule : rules) {
        if (!options.Enabled(rule.id) || !options.Enabled(rule.from)) continue;
        if (!eligible(rule.from)) continue;
        offer(rule.from.size(),std::wstring(rule.to),rule.id,rule.automatic);
        return;
    }
    if (s.wordStart<2 || !std::all_of(s.word.begin(),s.word.end(),letter)) return;
    auto last = fold(s.word);
    if (std::find(std::begin(participles),std::end(participles),last)!=std::end(participles)) {
        auto prefix = View(lower).substr(0,lower.size()-last.size());
        for (auto &rule : auxiliaries) {
            if (!options.Enabled(rule.id) || !options.Enabled(rule.from)) continue;
            auto n = rule.from.size()+1+last.size();
            if (prefix.ends_with(L' ') && prefix.substr(0,prefix.size()-1).ends_with(rule.from)
                && boundary(text,text.size()-n,full)) {
                offer(n,std::wstring(rule.to)+L" "+s.word,rule.id);
                return;
            }
        }
    }

    // Only inspect two alphabetic words. No matching across lines, URLs, numbers or paths.
    size_t end = s.wordStart;
    while (end && text[end-1]==L' ' && s.wordStart-end<3) --end;
    if (end>=3 && text.substr(end-3,3)==L"...") end-=3;
    else if (end && View(L",;:!?").find(text[end-1])!=View::npos) {
        --end;
        if (end && text[end-1]==L' ') --end;
    }
    size_t start=end;
    while (start && end-start<24 && letter(text[start-1])) --start;
    if (start==end || !boundary(text,start,full)) return;
    auto left=text.substr(start,end-start), gap=text.substr(end,s.wordStart-end);
    if (options.mode==Mode::Chat) return;
    if (options.Enabled(L"ripetizione") && gap==L" " && last.size()>1 && fold(left)==last &&
        std::find(std::begin(intentional),std::end(intentional),last)==std::end(intentional)) {
        offer(text.size()-start,std::wstring(left),L"ripetizione");
        return;
    }
    if (!options.Enabled(L"spazi")) return;
    auto mark = gap.find_first_of(L",;:!?");
    if (gap==L" " && (options.mode==Mode::Professional || options.mode==Mode::Document) &&
        (left==L"Buongiorno" || left==L"Buonasera") && s.word[0]!=Casing::Lower(s.word[0]))
        offer(text.size()-start,std::wstring(left)+L", "+s.word,L"spazi");
    else if (gap==L"...")
        offer(text.size()-start,std::wstring(left)+L"... "+s.word,L"spazi");
    else if (mark!=View::npos && (mark!=0 || gap.size()!=2))
        offer(text.size()-start,std::wstring(left)+gap[mark]+L" "+s.word,L"spazi");
    else if (gap==L"  " || gap==L"   ")
        offer(text.size()-start,std::wstring(left)+L" "+s.word,L"spazi");
}
}
