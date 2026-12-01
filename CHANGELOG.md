# Changelog

## 0.2.13

- Privacy: the log no longer contains the user name, the computer name, full paths or details of other
  programs; it is capped at 256 KB (one `log.old` is kept). "Copia diagnostica" contains no personal data.
- The program now starts on Windows "N" editions without the Media Feature Pack (only the sound is silent).
- Hidden test/debug command-line switches removed from release builds.
- The name "AD Capture" is now spelled correctly in the settings window.
- Source comments translated to English; README (English and Italian) completed: screenshots, Print Screen
  hotkey notes, what is written locally, uninstall.
- Build: Release optimization flags are now really applied; GitHub workflow runs with read-only permissions.
- IT: Privacy: il registro non contiene più nome utente, nome del PC, percorsi completi né dettagli di
  altri programmi, ha un tetto di 256 KB (resta un `log.old`); "Copia diagnostica" non contiene dati
  personali. Il programma parte anche sulle edizioni Windows "N" senza Media Feature Pack (solo senza
  suono). Tolte le opzioni di prova nascoste dalla riga di comando. Corretto il nome "AD Capture"
  nelle impostazioni. Commenti del codice in inglese; README completati (schermate, scorciatoia Stamp,
  cosa viene scritto sul PC, disinstallazione).

## 0.2.12 - first public release

- Release preparation: README (English and Italian), MIT licence, third-party notices, changelog.
- The sound of the capture animation was replaced with an original synthesized one (the previous file
  had no documented licence). Length and timing are unchanged.
- Version metadata in the executable now matches the program version.

## 0.2.x

- Multi-monitor selection overlay, floating capture windows, capture animation with sound, settings
  window with diagnostics, tray icon, start with Windows.

## 0.1.0

- Working core: capture, hotkey, clipboard, no .NET.
