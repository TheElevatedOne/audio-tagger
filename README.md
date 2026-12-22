# Audio Tagger

![Static Badge](https://img.shields.io/badge/CLAUDE-VIBECODED?style=for-the-badge&logo=claude&label=VIBECODED&labelColor=%23333333&color=%23de7356)

<p align="center"><img src="packaging/icons/hicolor/scalable/apps/audio-tagger.svg" alt="Audio Tagger icon: a music note on an orange tag" width="128"></p>

A native tag editor for audio files on Linux, written in C++ with GTK 3. It works like Mp3tag: a file list with
editable columns, a tag panel on the left, converters between tags and file names, action groups, export
templates, MusicBrainz and Discogs lookups, and the same format string and filter syntax.

Audio Tagger is an independent program. It contains no code from Mp3tag and is not affiliated with it. Mp3tag
users should find the menus, shortcuts, field names and `.mta` / `.mte` files familiar.

![Main window: the tag panel with four selected MP3 files on the left, the file list on the right](docs/screenshots/main.png)

## List of Contents

- **[Parts](#parts)**
- **[Features](#features)**
- **[Requirements](#requirements)**
- **[Install](#install)**
- **[Building](#building)**
- **[Quick start](#quick-start)**
  - [GUI](#gui)
  - [Command line](#command-line)
- **[Coming from Mp3tag](#coming-from-mp3tag)**
- **[Settings](#settings)**
- **[Testing](#testing)**
- **[Known limitations](#known-limitations)**
- **[License](#license)**

## Parts

| Part | Binary / file | Use it for |
|---|---|---|
| GUI | `audio-tagger` | editing tags, converters, actions, tag sources, export, playlists |
| Command line tool | `atagctl` | scripted tagging, renaming, export and lookups ([reference](docs/CLI.md)) |
| Engine | `atcore` (static library) | tag reading/writing, scripting, converters, actions and tag sources, shared by both |

## Features

- **Formats**: everything TagLib 2 reads and writes: MP3 (ID3v1, ID3v2.3/2.4, APE), FLAC, Ogg Vorbis, Opus,
  Speex, MP4/M4A/ALAC, WMA/ASF, APE, WavPack, Musepack, TrueAudio, Shorten, Matroska/WebM audio, WAV, AIFF, DSF and DFF. Fields use Mp3tag's
  names (`TRACK`, `YEAR`, `ALBUMARTIST`, `UNSYNCEDLYRICS`, …) and are mapped to each format's frames or keys.
  Multiple values are separated by `\\`.
- **Tag panel**: the fields of all selected files at once, with `< keep >` and `< blank >` for values that differ.
  Fields have Mp3tag's widths (Year, Track and Genre share a row), lists of recent values, genres, file name
  suggestions and the cover. Fields, sizes and order are set in **Options → Tag Panel**.
- **File list**: columns from format strings, edited in place, sorted by clicking the header (right-click it for
  sort, auto-size and column choices), filtered with Mp3tag's filter language (`artist HAS beatles AND year
  GREATER 1969`). Folders load in the background.
- **Converters**: Tag - Filename (creates folders), Filename - Tag, Filename - Filename, Text file - Tag and
  Tag - Tag, each with a live preview of every file and a history of format strings.
- **Scripting**: 65 `$functions` and 33 `%_info%` fields: `$if2`, `$num`, `$regexp` (PCRE), `$caps`,
  `$validate`, `%_bitrate%`, `%_covers%`, `%_crc%`, … The list with descriptions is in **Help → Scripting
  functions**.
- **Actions**: 16 action types (replace, regular expression, case conversion, format value, guess values,
  remove/split/merge fields, import/export/adjust cover, import/export text, …) in groups saved as `.mta` files.
  Five groups are included.
- **Tag sources**: search MusicBrainz or Discogs, compare the release's tracks with your files, reorder them, and
  write the tags and the cover.
- **Extended Tags**: every field and picture of a file, including ones the panel doesn't show, with cover type and
  description.
- **Export and playlists**: `.mte` templates for HTML, CSV, JSON, text and SFV; M3U playlists of all or
  selected files, or one per folder.
- **ReplayGain**: loudness measured and ReplayGain 2.0 tags written by [rsgain](https://github.com/complexlogic/rsgain),
  per track and per album (each folder, the Album tag, or everything as one album), with clipping protection;
  the tags can be removed again. Tools > ReplayGain, <kbd>Ctrl</kbd>+<kbd>G</kbd>.
- **Undo**: every save, rename and action can be undone with <kbd>Ctrl</kbd>+<kbd>Z</kbd>, including renames.

| | |
|---|---|
| ![Tag - Filename dialog with a preview of the new paths](docs/screenshots/convert-tag-filename.png) | ![Filename - Tag dialog with a preview of the guessed fields](docs/screenshots/convert-filename-tag.png) |
| ![Tag Sources review page: release tracks next to the files](docs/screenshots/tag-sources.png) | ![Extended Tags window with fields and the front cover](docs/screenshots/extended-tags.png) |
| ![Actions dialog with the bundled action groups](docs/screenshots/actions.png) | ![Main window filtered with a filter expression](docs/screenshots/main-filter.png) |
| ![ReplayGain dialog: action, what an album is, target loudness and clipping protection](docs/screenshots/replaygain.png) | |

## Requirements

- A C++17 compiler (GCC 9+ or Clang 10+) and CMake 3.16+
- TagLib 2.0+, GLib 2.56+, gdk-pixbuf 2
- GTK 3.22+ for the GUI
- libcurl and nlohmann-json for MusicBrainz and Discogs (optional)
- [rsgain](https://github.com/complexlogic/rsgain) at run time for ReplayGain (optional)

## Install

### Arch Linux (AUR)

```sh
paru -S audio-tagger-bin    # prebuilt
paru -S audio-tagger-git    # built from the latest commit
paru -S rsgain              # optional, for ReplayGain
```

### Release tarball

The [releases](https://github.com/TheElevatedOne/audio-tagger/releases) hold an x86_64 tarball built on Arch
Linux, laid out like `/usr` (`bin/`, `share/`). It needs TagLib 2 and GTK 3 from your system.

## Building

```sh
# Arch:   sudo pacman -S base-devel cmake gtk3 taglib curl nlohmann-json
# Debian: sudo apt install build-essential cmake pkg-config libgtk-3-dev libtag-dev libcurl4-openssl-dev nlohmann-json3-dev
# Fedora: sudo dnf install gcc-c++ cmake gtk3-devel taglib-devel libcurl-devel json-devel
cmake -S . -B build
cmake --build build -j
ctest --test-dir build        # unit tests and the offscreen GUI self test
sudo cmake --install build    # audio-tagger, atagctl, desktop file, icon, completions, actions and export templates
```

Audio Tagger needs TagLib 2.0 or newer; Debian 12 and Ubuntu 24.04 still ship 1.x. Turn parts off with
`-DAT_BUILD_GUI=OFF`, `-DAT_BUILD_TESTS=OFF` or `-DAT_WITH_CURL=OFF` (no tag sources).

## Quick start

### GUI

1. Run `audio-tagger ~/Music/Album`, or open a folder with <kbd>Ctrl</kbd>+<kbd>D</kbd>. To look around first,
   run `audio-tagger --demo`: it opens ten generated files in three folders.
2. Select files in the list. The tag panel shows their fields; edit them there or click a cell in the list, and
   save with <kbd>Ctrl</kbd>+<kbd>S</kbd>.
3. Rename files from their tags with **Convert → Tag - Filename** (<kbd>Alt</kbd>+<kbd>1</kbd>), for example
   `$num(%track%,2) %title%`, or read tags from file names with **Filename - Tag** (<kbd>Alt</kbd>+<kbd>2</kbd>),
   for example `%artist% - %title%`.
4. Look up an album with **Tag Sources → MusicBrainz** (<kbd>Ctrl</kbd>+<kbd>I</kbd>).
5. Made a mistake? <kbd>Ctrl</kbd>+<kbd>Z</kbd> undoes the last save or rename.

Drop folders or files on the window to open or add them. **Help → Keyboard shortcuts** lists all shortcuts.

### Command line

```sh
atagctl show song.mp3                                   # fields, pictures, audio properties
atagctl set 'GENRE=Folk\\Acoustic' COMMENT= Album/      # two genre values, remove COMMENT
atagctl from-filename -f '%track% - %title%' Album/     # Filename - Tag
atagctl rename -n -f '$num(%track%,2) %title%' Album/   # Tag - Filename, dry run
atagctl action "Mixed case titles" Album/               # run an action group
atagctl export html_list -o list.html ~/Music           # export with a template
```

More examples, the filter language and the full option list are in [docs/CLI.md](docs/CLI.md).

## Coming from Mp3tag

| Mp3tag | Audio Tagger |
|---|---|
| Format strings, `$functions`, `%_info%` fields, filter expressions | same syntax; Windows-only functions are left out |
| Action groups (`.mta`) | read and written in the same INI layout ([#n], `T=`, `F=`, `1=`, …), copy them to `~/.config/audio-tagger/actions/` |
| Export configurations (`.mte`) | same syntax (`$filename`, `$loop`, `$loopend`), in `~/.config/audio-tagger/export/` |
| Keyboard shortcuts | the same: <kbd>Ctrl</kbd>+<kbd>D</kbd>, <kbd>Ctrl</kbd>+<kbd>S</kbd>, <kbd>Alt</kbd>+<kbd>1</kbd>…<kbd>5</kbd>, <kbd>Ctrl</kbd>+<kbd>K</kbd>, <kbd>Alt</kbd>+<kbd>T</kbd>, <kbd>F5</kbd>, … |
| `\` in Tag - Filename | `\` and `/` both create folders; `..\` goes up a level |
| Tag sources (MusicBrainz, Discogs, freedb, Amazon, …) | MusicBrainz and Discogs only |
| Windows registry and `%APPDATA%` | `~/.config/audio-tagger/settings.ini` |

## Settings

The GUI writes `$XDG_CONFIG_HOME/audio-tagger/settings.ini` (default `~/.config/audio-tagger/settings.ini`) when it
closes; `atagctl` reads it. **Options** (<kbd>Ctrl</kbd>+<kbd>O</kbd>) edits all of it. The keys you are most
likely to change by hand:

| Section / key | Default | Meaning |
|---|---|---|
| `tags/id3v2_version` | `3` | write ID3v2.3 (`3`) or ID3v2.4 (`4`) to MP3 files |
| `tags/id3v1` | `keep` | `keep`, `write` or `remove` ID3v1 tags |
| `tags/remove_ape_from_mp3` | `true` | strip APE tags when saving MP3 files |
| `tags/keep_file_time` | `false` | keep the modification time of saved files |
| `tags/cover_filename` | `folder` | name (without extension) for imported and exported covers |
| `filenames/windows_safe` | `false` | also replace `\ : * ? " < > \|` in new file names |
| `filenames/folder_separator_replacement` | `-` | replaces `/` inside tag values in file names |
| `general/subdirectories` | `true` | read folders recursively |
| `general/start_dir` | `1` | start in: `0` empty, `1` the last folder, `2` the favourite folder |
| `tagsources/musicbrainz_cover_size` | `500` | cover size from the Cover Art Archive: `250`, `500`, `1200`, `full` |
| `tagsources/discogs_token` | empty | Discogs personal access token, needed for Discogs searches |

Action groups are in `~/.config/audio-tagger/actions/` and export templates in `~/.config/audio-tagger/export/`.
Both folders are filled with the bundled files on first use. **Help → Open configuration folder** opens it.

## Testing

`ctest --test-dir build` runs two tests. `attests` makes 239 checks covering:

- text helpers, natural sort, scripting functions and the filter language
- Filename - Tag guessing, Tag - Filename (folders, `..`, invalid characters, empty fields), auto-numbering
- every action type and `.mta` round trips
- writing and re-reading MP3, FLAC and WAV (plus Ogg, Opus and M4A when `ffmpeg` is installed), ID3v2.3 vs 2.4
- covers, export templates, playlists and cue sheets, MusicBrainz and Discogs response parsing

`audio-tagger-selftest` runs `audio-tagger --self-test DIR`. It goes through 42 GUI steps on generated files:
editing and saving in the tag panel, covers, undo and redo, every converter, actions, auto-numbering, removing
tags, tag sources (with canned responses), playlists, filtering, Options, Find and refresh. It uses offscreen windows and
exits with 77 (skipped) when there is no display.

`audio-tagger --screenshot DIR` renders the main window and the dialogs to PNG files without showing anything on
screen. The screenshots in this README come from it.

## Known limitations

- Mp3tag's `.mta` format is documented only by example. The layout of Replace actions is known to match
  Mp3tag; the other action types follow the same layout but may need fixing. Please report a group that doesn't
  load.
- MusicBrainz searches, releases and Cover Art Archive covers were tested live; Discogs only against saved
  responses. MusicBrainz answers HTTP 503 when it is busy; Audio Tagger retries twice, after that wait a few
  seconds and search again.
- There is no freedb/gnudb, Amazon or web-script tag source, no Windows Explorer integration and no
  `$wavinfo`-style functions that need audio decoding.

## License

GPL-3.0, see [LICENSE](LICENSE).
