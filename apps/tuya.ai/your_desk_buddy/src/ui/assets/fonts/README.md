# UI subset fonts

`Montserrat-Bold.ttf` is copied from this checkout's
`src/liblvgl/v9/lvgl/demos/multilang/assets/fonts/Montserrat-Bold.ttf`.
It is licensed under the SIL Open Font License; see `OFL.txt`.

`tools/prepare_home_assets.py` converts only `0`–`9` and `:` at 64 px / 4 bpp.
The firmware compiles the generated C font, not this TTF.

The same bold source also supplies the 26 px Volume/Brightness/Net/OTA titles and
48 px numbers/percent. `Montserrat-Medium.ttf` comes from
`src/liblvgl/v9/lvgl/scripts/built_in_font/Montserrat-Medium.ttf` and supplies
the 16 px `Pull or scroll` / `update` subset. Both use the accompanying OFL license.
