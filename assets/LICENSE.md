# Licences of EMBER16's own assets

- **Artwork** (everything in `assets/` except `font/`): SVG drawings, palette, manifests and layouts. Licence:
  **Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0)**,
  https://creativecommons.org/licenses/by-sa/4.0/. Attribution: "EMBER16 UI assets, the EMBER16 project".
  - CC lists BY-SA 4.0 as one-way compatible with GPLv3, so the rendered pictures can ship inside the AGPLv3 app.
  - Layout files carry the SP-16 screen geometry (positions, sizes, slice sizes) so the workflow stays the same. This is
    functional data, and no picture, layout file or colour value of Pioneer's is in this folder.
- **`font/Ember16Sans-Medium.ttf`**: a Modified Version of Jost by The Jost Project Authors (Indestructible Type),
  under the **SIL Open Font License 1.1** (see `font/OFL.txt`). The changes are: the weight-500 instance, 94 % width,
  compact vertical metrics, and the family renamed "Ember16 Sans". `tools/assets_font.py` makes it. Jost has no
  Reserved Font Name. The font stays under the OFL; CC BY-SA does not apply to it.

The page code still names pictures by the stock ids it has always used (e.g. `p0272_mixericon_on`), and
`manifest/*.json` maps our names to those ids.

The CC BY-SA licence covers copyright in the artwork only. It does not give permission to use the EMBER16 name or
logo to identify another build: see `TRADEMARKS.md` in the EMBER16 source
(https://github.com/spember16/ember16).
