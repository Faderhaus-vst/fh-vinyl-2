# Pult-Ressourcen (FH Vinyl / FH Vinyl 2)

Kanonisch in `FH Vinyl`, FH Vinyl 2 übernimmt den Ordner mit `sync-core.ps1`. Eingebettet über BinaryData (`PultData`).

## Schriften (SIL Open Font License 1.1, Lizenztexte daneben)
Quelle: offizielles Repo github.com/google/fonts (`ofl/archivo`, `ofl/archivonarrow`, `ofl/sharetechmono`), geladen am 2026-11-17.

| Datei | Herkunft |
|---|---|
| `Archivo-ExtraBold.ttf` | statische Instanz aus `Archivo[wdth,wght].ttf`, wght 800, wdth 100 (HarfBuzz-Instancer aus JUCE) |
| `ArchivoNarrow-Bold.ttf` | statische Instanz aus `ArchivoNarrow[wght].ttf`, wght 700 (HarfBuzz-Instancer aus JUCE) |
| `ShareTechMono-Regular.ttf` | unverändert |

JUCE kann bei variablen Schriften keine Achse wählen, deshalb die festen Schnitte.
Archivo und Archivo Narrow haben keinen reservierten Schriftnamen, die Instanzen behalten ihren Namen.

## Texturen
`lack-sanft.png`, `brushed.png`, `grain.png` aus dem Design-Handoff (transparente Hell-Dunkel-Ebenen, gekachelt).
