# OpenCorrect sul Mac di Weero

La versione attiva è la variante locale nel ramo weero del Mac mini, compilata sul Mac di Weero con Xcode 26.6. Il pacchetto ufficiale richiede macOS 27. I sorgenti sul Mac di Weero sono in ~/ProgettiApp/OpenCorrect. La versione precedente è in ~/File Temporanei Agenti AI/opencorrect-weero/Da conservare/OpenCorrect-originale.zip.

Eseguire bash macos/build.sh sul Mac di Weero. Le forme supplementari sono l’intersezione delle forme napolux e delle frequenze italiane di FrequencyWords, con almeno cinque lettere e frequenza limitata a cinque. Le parole colloquiali sono in weero_words.txt. La generazione aggiorna gli identificativi delle previsioni e verifica che puntino alle parole originali. I dati originali restano immutati.

Se i test passano ma non si vede alcun suggerimento, verificare la tastiera attiva e provare la digitazione tramite macOS. Su macOS 26.5 InputMethodKit restituisce NSNotFound anche come lunghezza quando non esiste testo in composizione. Il controllo della sola lunghezza disattivava ogni correzione. Il test mac_client riproduce il caso. Con la versione precedente in esecuzione il controllo isolato del pacchetto non basta a verificare la registrazione. Passare alla tastiera italiana, sostituire solo il pacchetto utente, riavviare OpenCorrect e riselezionarlo. Elisioni e accenti: "laltro" diventa "l'altro" solo se il resto è una parola comune; "perche'", "gia'", "piu'" e "e'" si correggono, "puo" e "pero" (fuori da un articolo) prendono l'accento, "un po'" resta com'è.

Annullare con Esc una correzione automatica basta a fermarla: la stessa parola riscritta non viene più corretta né suggerita, e il ricordo resta nel profilo locale cifrato.

Backspace subito dopo una correzione automatica riporta la parola digitata, senza lo spazio, come Esc: la regola sta in Session.h (backUndo) e nel tasto 127 di OpenCorrect.mm. I completamenti restano esclusi, quindi lì Backspace è normale, e l'annullamento con Backspace conta come Esc per la memoria personale.

Personal è acceso di default in questo fork, come il resto del profilo: la memoria resta sul Mac e cifrata.

Punteggio di contesto: src/prediction/context_score.cpp somma un bonus (da meno 0,1 a più 0,4) al punteggio dei candidati in Autocorrector::Suggest e nel confronto tra correzione e completamento di SuggestionEngine::Suggest, usando le due parole precedenti: dopo un ausiliare vince il participio ("hai spaccarto" diventa "spaccato"), dopo "devo", "di", "a" l'infinito, dopo "sto" il gerundio, articolo e nome concordano ("un progetto nuvo" diventa "nuovo"). MaxContextBonus allenta il pruning solo se il contesto è applicabile. Tempo misurato circa 0,34 ms per tasto.

Accenti generici: Autocorrector::GenericAccentOf corregge le parole in -ità (capacita, qualita) se la gemella accentata è nel dizionario a frequenza almeno 500, e il futuro in -ero, -era, -iro, -ira (tornero, piacera) se la gemella in ò o à è più frequente della digitata. L'elenco esplicito è in ListedAccentOf (chissa, eta, daro, verra). IsListedAccent copre entrambi, così IsItalianForm lascia passare la correzione.
Doppia dimenticata: Autocorrector::DoubledLetterOf, dentro SuggestImpl, per parole digitate sotto frequenza 500 con una lettera raddoppiata a frequenza almeno 1000 e almeno 50 volte più frequente (bela, gato, sabia).
Limite noto: "fratelo" resta com'è. IsItalianForm lo legge come "frate" più il pronome "lo" e salta la correzione, e aggiungere la doppia a quel filtro porta a "fartelo", scelta non ancora risolta a valle. "dificile" non passa per lo stesso filtro. "ho fato" e "ano scorso" (correzioni nel contesto) non sono ancora fatte.
