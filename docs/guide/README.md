# The LogicElements guide

This folder holds the guide to how LogicElements works. Read it as Markdown, starting with
[About this guide](01-about-this-guide.md), or download [`LogicElements-Guide.pdf`](LogicElements-Guide.pdf), which has the same content with
bookmarks and page numbers. The same files also make the [website of the guide](https://tannerhollis.github.io/LogicElements/), which has a search.

## Contents

| Part | Chapters |
| --- | --- |
| Get oriented | [1. About this guide](01-about-this-guide.md) · [2. At a glance](02-at-a-glance.md) · [3. Guided tour](03-guided-tour.md) |
| Circuits | [4. Circuits and elements](04-circuits-and-elements.md) · [5. HDL blocks](05-hdl-blocks.md) |
| The compiler | [6. The compiler](06-compiler.md) · [7. The optimizer](07-optimizer.md) |
| The runtime | [8. The scan cycle](08-scan-cycle.md) · [9. The program file](09-program-file.md) · [10. Timing](10-timing.md) |
| Signals and protection | [11. Timers, filters, and control](11-timers-and-control.md) · [12. Phasors and protection](12-protection.md) |
| On hardware | [13. Port a board](13-port-a-board.md) · [14. Storage and swaps](14-storage-and-swaps.md) · [15. Communicate](15-communicate.md) · [16. Custom nodes](16-custom-nodes.md) |
| Put it together | [17. Build, test, and extend](17-build-test-extend.md) · [18. Full walkthrough](18-full-walkthrough.md) · [19. Limits and known problems](19-limits.md) |
| Appendixes | [A. Elements](A-elements.md) · [B. Commands](B-commands.md) · [C. Source map](C-source-map.md) · [D. Instructions](D-instructions.md) · [E. Glossary](E-glossary.md) · [F. Sources](F-sources.md) |

## Build the PDF and the website

After you change a chapter, run the following command from the top of the repository:

```powershell
python docs/guide/build.py
```

The script writes `LogicElements-Guide.html` and `LogicElements-Guide.pdf` next to itself, and the website to `build/site`. It uses Microsoft Edge or Google Chrome to make the
PDF, and the `pypdfium2` package to find page numbers. The following table lists the files in this folder.

| Path | What it holds |
| --- | --- |
| `order.txt` | Parts and chapters, in reading order |
| `NN-name.md` | One chapter per file |
| `figures/` | Diagrams, as SVG, and the scripts that draw them |
| `examples/` | Circuits and scripts that the worked examples run |
| `style.css`, `cover.html` | Look of the PDF |
| `web/` | The website: `make.py` writes the pages, `site.css` has the look, and `site.js` has the search and the menus |

To build only the website, which needs nothing but Python 3.12, run the following command. Then open `build/site/index.html`:

```powershell
python docs/guide/build.py --web
```

The website isn't in the repository. After each merge into `main`, the workflow `.github/workflows/guide.yml` builds it and publishes it on
GitHub Pages. Commit the PDF yourself, because the website offers it as a download.

The address of a page is the name of its file without the number, so `13-port-a-board.md` becomes `port-a-board.html`. If you rename a chapter,
links from other places to it stop working. The search finds every heading, and every row of the tables in the appendixes.

## Run the examples

Every number from a program comes from a script in `examples`. Build the small library that they use, and then run any of them:

```powershell
cmake -S docs/guide/examples -B build/guide
cmake --build build/guide --config Release --target guide_bench
python docs/guide/examples/ch03_pump.py
```

If a change in the code changes the output of a script, copy the new output into the chapter with the same number.

## Draw the figures again

The scripts `figures/make_NN.py` draw the figures of chapter NN. Many run the real code for the data in a figure, so build the library for the
examples first. `figures/make_readme.py` draws the images of the main README in a light and a dark version.

```powershell
python docs/guide/figures/make_12.py
```

## Style

Follow the [Google developer documentation style guide](https://developers.google.com/style). In short:

- Address the reader as *you*. Use the present tense and active voice.
- Write short sentences with one idea each. Use common words.
- Use sentence case for headings. Start task headings with a verb, and concept headings with a noun.
- Put conditions before instructions: "To start over, select the slot again."
- Introduce each list, table, figure, formula, and code block with a full sentence.
- Use numbered lists for steps, and bulleted lists for everything else. Use serial commas.
- Put code, file names, and field names in `code font`.
- Write link text that says where the link goes.
- Don't write "please", "simply", "just", "easy", "obviously", or "note that". Don't use "e.g." or "i.e.".
- Say what the software does now. Don't promise features.
- Give every figure alternative text.

## Markdown that the script understands

- The first line is `# Title`. Use `##` and `###` for sections, and `####` for headings without a number.
- The anchor of a heading is its text in lowercase with hyphens. To choose one, put
  `<a id="name"></a>` and an empty line before the heading.
- Put formulas between `$` signs, or in a code block with the language `math`, on one line. To number one in chapter 12, end it with
  `\qquad \text{(12.3)}`, and refer to it as equation (12.3).
- Start a code block with a language. The languages are `c`, `cpp`, `hdl`, `python`, `json`, `powershell`, `cmake`, `text` for diagrams in
  text, and `output` for what a program prints. Lines have up to 104 characters.
- A heading that starts with `### Worked example` puts everything up to the next heading of that level next to a line.
- To make a notice, start a quote with one of `> **Note:**`, `> **Tip:**`, `> **Important:**`, `> **Caution:**`,
  `> **Try it:**`, `> **Key idea:**`, `> **Limitation:**`, and `> **In this chapter:**`.
- Put a figure on a line of its own: `![Alternative text](figures/name.svg "Caption")`. After it, `<!-- small -->` or
  `<!-- medium -->` makes it narrower.
- To check one chapter, run `python docs/guide/build.py --check 09`.
