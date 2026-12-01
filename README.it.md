# AD Capture

[English](README.md)

Un piccolo strumento gratuito per catturare lo schermo su Windows. Premi un tasto, scegli un'area su
qualunque monitor, e la cattura finisce negli appunti, in un file PNG e in una finestra mobile che
puoi trascinare dove ti serve. Al momento della cattura parte una breve animazione (si può spegnere).

![Selezione su più schermi, scuriti](docs/screenshots/selection-dimmed.png)

![Il foglio mobile con l'immagine catturata](docs/screenshots/floating-sheet.png)

![Finestra delle impostazioni](docs/screenshots/settings.png)

## Funzioni

- **Cattura su più monitor:** scegli quali schermi usare; durante la selezione gli schermi vengono
  congelati e scuriti.
- **Overlay di selezione** su tutti gli schermi scelti; **Esc** annulla.
- **Scorciatoia globale:** il tasto **Stamp** (Print Screen) avvia la cattura da qualunque punto.
- **Icona nell'area di notifica:** il programma resta in ascolto lì; clicca l'icona per riaprire le impostazioni.
- **Appunti:** ogni cattura viene copiata anche negli appunti come immagine.
- **Salvataggio PNG:** le catture si salvano in PNG nella cartella che scegli (predefinita: `Immagini\AD_Capture`).
- **Finestre mobili:** l'immagine catturata appare in una finestra mobile da trascinare dove serve
  (con ondeggiamento "foglio al vento" facoltativo).
- **Animazione di cattura:** un breve lancio animato con suono; velocità, dimensione e suono si possono
  cambiare o spegnere, e il personaggio si può mostrare o nascondere.
- **Impostazioni:** schermi, cartella, quanto scurire, opzioni dell'animazione, "Avvia con Windows" e
  una pagina di diagnostica tecnica copiabile negli appunti.

Il programma **non ha funzioni di rete**: non si collega a internet, non raccoglie e non invia nulla.

L'interfaccia è per ora **solo in italiano**.

## Scorciatoia: Stamp e Strumento di cattura di Windows 11

Nei Windows 11 recenti il tasto Stamp (Print Screen) apre per impostazione lo Strumento di cattura,
che può sottrarlo ad AD Capture. Per liberarlo: *Impostazioni > Accessibilità > Tastiera > "Usa il
tasto Stamp per aprire la cattura schermo"* (disattiva). Se Stamp è occupato da un altro programma, AD
Capture passa da solo a **Ctrl+Shift+S** (in molti programmi è "Salva con nome") e riprova Stamp ogni
due secondi. Finché la scorciatoia di riserva è attiva, Ctrl+Shift+S è presa da AD Capture in tutto il
sistema. Lo stato attuale si vede nella finestra delle impostazioni.

**Limite noto:** finché una finestra avviata come amministratore ha il focus, Windows non consegna la
scorciatoia ad AD Capture (a meno che anche AD Capture sia avviato come amministratore).

## Requisiti

- Windows 10 o 11, 64 bit (sviluppato e provato su Windows 11).
- Nient'altro da installare: un solo `.exe`, senza .NET né ridistribuibili Visual C++. Sulle edizioni
  "N" di Windows senza il Media Feature Pack il programma parte comunque, solo il suono resta muto.
- Ridimensionamento dello schermo: provato solo al 100%. Al 125-150% le catture potrebbero risultare
  sfocate o spostate.

## Cosa scrive il programma sul tuo computer

- `%APPDATA%\AD_Capture\config.ini`: le tue impostazioni.
- `%APPDATA%\AD_Capture\log.txt` (e `log.old`): un piccolo registro diagnostico, con tetto di 256 KB.
  Contiene solo eventi e contatori tecnici (niente nome utente, nome del PC, percorsi di file o nomi di
  altri programmi). Il pulsante "Copia diagnostica" ne copia le ultime righe negli appunti.
- `%TEMP%\AD_Capture_lancio.mp3`: il suono del lancio, estratto per poterlo riprodurre.
- Le catture PNG, nella cartella che scegli (se non è scrivibile: `Immagini\AD_Capture`, poi
  `%TEMP%\AD_Capture`).
- Se attivi "Avvia con Windows": un valore `AD_Capture` in
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.

Niente viene inviato da nessuna parte.

### Disinstallare

Togli la spunta "Avvia con Windows" nelle impostazioni, chiudi il programma dall'icona nell'area di
notifica, poi cancella `AD_Capture.exe`, la cartella `%APPDATA%\AD_Capture` e, se vuoi,
`%TEMP%\AD_Capture_lancio.mp3`.

## Download

Scarica `AD_Capture.exe` dalla [pagina delle Release](https://github.com/AndreaD73/AD_Capture/releases/latest)
e avvialo. Windows SmartScreen può avvisare che il programma è nuovo e non firmato digitalmente:
clicca **Ulteriori informazioni**, poi **Esegui comunque**.

## Compilare dai sorgenti

Requisiti: Visual Studio 2022 (o Build Tools) con il carico di lavoro C++ e CMake 3.20+.

```
cmake -S . -B build -A x64
cmake --build build --config Release
```

Il risultato è `build\Release\AD_Capture.exe`. Si usano solo librerie del Windows SDK.

## Licenza

[MIT](LICENSE). Avvisi sui componenti di terzi: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
