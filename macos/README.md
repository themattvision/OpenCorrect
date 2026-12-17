# OpenCorrect Italiano per Mac

Questa variante per Apple Silicon è stata compilata e provata su macOS 26.5 con Xcode 26.6.
Dal menu della tastiera puoi togliere la spunta a «Mostra suggerimenti mentre scrivo». La barra sparisce e le correzioni restano attive. La stessa scelta è disponibile nelle impostazioni e viene salvata sul Mac.
È una sorgente di input di macOS. Funziona solo quando viene selezionata e il campo di testo supporta le operazioni richieste.

Per il pacchetto già compilato usa [la guida di installazione](../docs/INSTALL.it.md#macos) o [le istruzioni in inglese](../docs/INSTALL.md#macos). Il codice qui sotto serve a chi vuole compilare l’app sul proprio Mac.

## Prova locale

La Preview 4 aggiunge «Regole e statistiche…» e «Revisione del testo…» nelle impostazioni. Vedi la [guida alle regole offline](../docs/PREVIEW4.it.md).

1. Su un Mac con Xcode 26.6 e gli strumenti da riga di comando, esegui `bash macos/build.sh` dalla radice del progetto. La procedura compila, esegue i test e crea `dist/OpenCorrect-Weero-macOS-arm64.zip` e il file SHA-256. Non attiva la sorgente.
2. Estrai lo ZIP. Sposta **OpenCorrect.app** nella cartella utente `~/Library/Input Methods/` dal Finder (Vai → Vai alla cartella). Se esiste già una copia, conserva quella precedente separatamente. La firma ad hoc non identifica uno sviluppatore verificato. Se Gatekeeper blocca il pacchetto scaricato, usa la compilazione locale. Lascia attive le protezioni di macOS.
3. Esci e rientra nell'account Mac dopo aver salvato il lavoro. In **Impostazioni di Sistema → Tastiera → Inserimento testo → Modifica** aggiungi OpenCorrect Italiano con **+**. Mantieni disponibile anche la tastiera abituale. Seleziona OpenCorrect dal menu di input.
4. Dal menu di input apri **Impostazioni OpenCorrect…**. Puoi attivare correzioni, barra dei suggerimenti, completamento con Spazio e memoria personale. Per disattivare subito il servizio passa alla tastiera originale.
5. Per rimuoverlo seleziona un'altra sorgente, rimuovi OpenCorrect dall'elenco e sposta la sola app fuori da Input Methods. Esci e rientra nell'account. Azzera prima la memoria se vuoi eliminare anche le preferenze apprese.

## Prove manuali prima di una release

Usa un nuovo documento in TextEdit con le correzioni automatiche dell'editor disattivate per isolare il test. Ripeti in Note e in un editor di terze parti.

- Digita `voglio anch` e premi Spazio. Verifica `voglio anche ` e premi subito Esc per tornare a `voglio anch`.
- Ripeti e premi il punto dopo Spazio. Verifica `voglio anche.`. Backspace dopo Spazio deve togliere lo spazio.
- Scrivi `Buona ` e scegli **giornata**. Prova il cambio di finestra, gli accenti, il layout italiano, Command+V, una selezione e lo spostamento del cursore prima di un clic.
- Attiva la memoria. Annulla due volte la stessa sostituzione con Esc. Controlla la proposta passiva anche dopo un nuovo accesso. Verifica disattivazione e azzeramento.
- Verifica che il servizio si fermi durante l'inserimento protetto usando solo testo inventato.

## Dati e limiti

Il motore elabora localmente una finestra di massimo 96 unità UTF-16 prima del cursore. Non usa gli appunti o un monitor globale. La memoria facoltativa conserva negli UserDefaults fino a 256 coppie di identificativi hash e contatori, senza salvare le frasi. Gli hash non sono cifrati. Disattivare la memoria conserva i dati, azzerarla rimuove il profilo. Nessuna sincronizzazione con Windows.

I test di sessione verificano anche le vocali accentate a fine parola, come in `qual’è`, senza cambiare la lingua del processo. I test automatici controllano il motore, un client simulato, un editor NSTextView e il pacchetto. Il workflow su un Mac temporaneo verifica anche la registrazione della sorgente senza selezionarla. La prima compilazione su GitHub ha usato macOS 27.0.1 e Xcode 27.1. Il funzionamento in applicazioni reali, il menu di input, il layout e l'attivazione dopo il login richiedono una sessione grafica interattiva. Il porting è solo in italiano. Le opzioni avanzate e i temi Windows restano separati.

[Codice GPL-3.0](../LICENSE) · [Dati e licenze](../THIRD_PARTY_NOTICES.md) · [InputMethodKit](https://developer.apple.com/documentation/inputmethodkit)
