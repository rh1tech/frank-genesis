# The SD card

Copy what is in this folder to the root of a FAT32 or exFAT card. Put your
games (`.md`, `.bin`, `.gen`, `.smd` files, up to 4 MB) in `/genesis` or any
folder under it.

```
genesis/
  metadata.bin      box art and descriptions, by ROM CRC32 (optional: tools/mkmeta.py)
  overrides/        settings for one game only
```

frank-genesis makes the rest itself: `/genesis/settings.ini` (murmgenesis's file
is read as it is), `/genesis/.crc` (the CRCs of the ROMs it has seen) and
`/genesis/saves/` (save states, four a game, each with its picture). The
browser does not list `metadata`, `overrides` or `saves` among the games.

## metadata.bin

`tools/mkmeta.py` makes it from a ScreenScraper download (`descr/<C>/<CRC>.txt`,
`images/160/<C>/<CRC>.555`):

```
tools/mkmeta.py METADATA_DIR genesis/metadata.bin
```

A game is found by the CRC32 of its whole ROM file. A game the file does not
know shows its file name and a cartridge drawing.

## overrides/GAME.ini

`GAME` is the ROM's file name without its extension. Lines of the settings
file that apply to this game only; while a game has overrides, changes made
in its settings are not saved, and the usual settings are back once it is left.

```
# Comix Zone (USA).ini
frameskip = 1
raster_palette = on
```

Keys: `frameskip` (0 none .. 4: 2 of 6 frames drawn), `raster_palette`,
`crt_effect`, `crt_dim` (10..90), `fm_sound`, `z80`, `channel_1` .. `channel_6`,
`psg`, `turbo` (0, 10, 15, 30), and the controls (`player_*`, `map_*`) as
`settings.ini` writes them.
