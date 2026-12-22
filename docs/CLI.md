# atagctl reference

`atagctl` is the command line front end of Audio Tagger. It uses the same tag engine, format strings, action
groups (`~/.config/audio-tagger/actions/*.mta`) and export templates (`~/.config/audio-tagger/export/*.mte`) as
the GUI, and reads the GUI's `settings.ini` for the write options (ID3v2 version, ID3v1, file names). Command line
options override the settings and are never written back.

```text
atagctl - tag editor for audio files (Audio Tagger)

Usage: atagctl <command> [options] FILE|DIR...
Directories are read recursively (--no-recurse to stop that). Format strings use the
Mp3tag syntax: %field%, %_info%, $function(...), 'literal' (see `atagctl functions`).

Reading:
  show FILE...                         fields, pictures and audio properties
  get -f FORMAT FILE...                print a format string for every file
  filter EXPR FILE...                  list the files matching a filter expression
  functions                            list scripting functions and info fields

Writing tags:
  set FIELD=VALUE... FILE...           set fields (FIELD= removes; A\\B gives two values)
  remove-tag [--types ID3v1,ID3v2,APE] FILE...
  tag-tag FIELD -f FORMAT FILE...      Tag - Tag: set FIELD from a format string
  from-filename -f PATTERN FILE...     Filename - Tag ("%artist% - %title%", "%album%\%track% %title%")
  textfile TEXT -f PATTERN FILE...     Text file - Tag: one line per file, in order
  number [--start N] [--zeros] [--total] [--continuous] [--disc] FILE...
                                       auto-numbering wizard (TRACK, optional DISCNUMBER per folder)
  action GROUP FILE...                 run an action group (.mta file or name, see `actions`)
  actions                              list action groups
  cover add IMAGE [--type N] [--replace] FILE...
  cover extract [-o NAME] FILE...      write the front cover next to the file (NAME without extension)
  cover remove FILE...

Renaming:
  rename -f FORMAT FILE...             Tag - Filename ('/' creates folders)
  rename-ff --old PATTERN --new PATTERN FILE...  Filename - Filename ("%1 - %2" -> "%2 - %1")

Export and playlists:
  export TEMPLATE -o OUT FILE...       export with an .mte template (file or name, see `templates`)
  templates                            list export templates
  playlist -o OUT.m3u8 FILE...         write an M3U playlist

Tag sources:
  search [--source musicbrainz|discogs] [--artist A] [--album B]
  apply [--source musicbrainz|discogs] RELEASE FILE... [--cover] [--zeros]
                                       write a release's tags to the files (in track order)

Other:
  demo DIR                             create a folder of small tagged demo files

Options:
  -n, --dry-run        show what would change without writing
  --no-recurse         do not descend into subdirectories
  --id3v2.4            write ID3v2.4 instead of ID3v2.3
  --id3v1 MODE         keep, write or remove ID3v1 tags in MP3 files
  --keep-time          preserve the file modification time
  --windows-safe       avoid \ : * ? " < > | in new file names
  --version, -h/--help
```

Every command that changes files accepts `-n` / `--dry-run` and then prints what it would do. The examples below
were run on the demo library from `atagctl demo DIR`.

## Contents

- **[Reading tags](#reading-tags)**
- **[Writing tags](#writing-tags)**
- **[Converters](#converters)**
- **[Action groups](#action-groups)**
- **[Covers](#covers)**
- **[Export and playlists](#export-and-playlists)**
- **[ReplayGain](#replaygain)**
- **[Tag sources](#tag-sources)**
- **[Format strings](#format-strings)**
- **[Filter expressions](#filter-expressions)**
- **[Exit codes](#exit-codes)**

## Reading tags

```sh
atagctl show "Northern Lights/Aurora Fields (2021)/01 - First Light.mp3"
```

```text
Northern Lights/Aurora Fields (2021)/01 - First Light.mp3
  [ID3v2.3] MPEG-1 Layer 3, 128 kbps, 44100 Hz, Joint Stereo, 0:06
  ALBUM                  Aurora Fields
  ALBUMARTIST            Northern Lights
  ARTIST                 Northern Lights
  YEAR                   2021
  GENRE                  Ambient
  TITLE                  First Light
  TRACK                  1
  PICTURE                Front Cover, image/png, 300x300, 1.8 KB
```

Field names follow Mp3tag: `TRACK`, `YEAR`, `DISCNUMBER`, `ALBUMARTIST`, `UNSYNCEDLYRICS` and so on. They are
mapped to the right frame or key for each format (ID3v2 `TRCK`/`TYER`/`TDRC`, Vorbis `TRACKNUMBER`/`DATE`, MP4
atoms, APE items). Several values of one field are joined with `\\`.

`get` prints a format string for every file, `filter` lists the files that match a filter expression:

```sh
atagctl get -f '%track% | %artist% - %title% (%_length%)' "Northern Lights"
```

```text
1 | Northern Lights - First Light (0:06)
2 | Northern Lights - Polar Drift (0:02)
3 | Northern Lights - Magnetic North (0:03)
4 | Northern Lights - Solar Wind (0:04)
```

```sh
atagctl filter 'artist HAS paper' .
```

```text
./The Paper Boats/harbour songs/01_low_tide.flac
./The Paper Boats/harbour songs/02_rope_and_anchor.flac
./The Paper Boats/harbour songs/03_lighthouse_keeper.flac
```

## Writing tags

```sh
atagctl set 'GENRE=Folk\\Acoustic' COMMENT= "The Paper Boats"   # two genre values, remove COMMENT
atagctl tag-tag ALBUMARTIST -f '$if2(%albumartist%,%artist%)' .  # Tag - Tag
atagctl number --zeros --total "The Paper Boats"                 # TRACK 01/03, 02/03, 03/03
atagctl remove-tag --types ID3v1,APE *.mp3
```

`number` restarts at `--start` (default 1) in every folder unless `--continuous` is given. `--total` appends the
number of files in the folder (`1/3`), `--disc` also writes DISCNUMBER. MP3 files are written as ID3v2.3 unless `--id3v2.4` is given; `--id3v1 write`
adds an ID3v1 tag, `--id3v1 remove` strips it.

## Converters

The converters are the same as in the GUI's **Convert** menu.

Tag - Filename (`rename`). A `/` or `\` in the format creates folders; a relative format is relative to each
file's folder, so start with `../` to leave it. Characters that are invalid in file names (and `/` inside a tag
value) are replaced.

```sh
atagctl rename -n -f '../../$if2(%albumartist%,%artist%)/%album% (%year%)/$num(%track%,2) %title%' "Northern Lights"
```

```text
Northern Lights/Aurora Fields (2021)/01 - First Light.mp3
  -> ./Northern Lights/Aurora Fields (2021)/01 First Light.mp3
...
Would rename 4 of 4 files.
```

Filename - Tag (`from-filename`). The pattern is matched against the path without the extension, from the end, so
`%album%\%track% %title%` uses the folder name too. `%dummy%` skips a part.

```sh
atagctl from-filename -n -f '%track%_%title%' "The Paper Boats"
```

```text
The Paper Boats/harbour songs/01_low_tide.flac
  TITLE: "low tide" -> "low_tide"
  TRACK: "" -> "01"
...
Would change tag in 3 of 3 files.
```

Filename - Filename (`rename-ff`): `%1`, `%2`, … are the parts matched by the old pattern.

```sh
atagctl rename-ff -n --old '%1 - %2' --new '%2 (%1)' Unsorted
```

```text
Unsorted/Copper Kettle - Brass Section.wav
  -> Unsorted/Brass Section (Copper Kettle).wav
...
```

Text file - Tag (`textfile`) reads one line per file, in the order the files are listed, and splits each line
with the pattern (`%artist% - %title%`).

## Action groups

An action group is a list of actions (replace, regular expression, case conversion, format value, guess values,
remove fields, import cover, …) stored as an Mp3tag-style `.mta` file. `atagctl actions` lists them:

```text
Mixed case titles
    Case conversion Mixed Case of TITLE
    Case conversion Mixed Case of ALBUM
    Regular expression '\b(A|An|And|As|At|But|By|For|In|Of|On|Or|The|To|Vs|With)\b(?!$)' -> '\L$1' in TITLE
    Regular expression '^(\w)' -> '\u$1' in TITLE
Two-digit track numbers
    Format value TRACK: $if(%track%,$num(%track%,2),)
```

```sh
atagctl action -n "Mixed case titles" "The Paper Boats"
```

```text
The Paper Boats/harbour songs/01_low_tide.flac
  ALBUM: "harbour songs" -> "Harbour Songs"
  TITLE: "low tide" -> "Low Tide"
...
```

`action` also takes a path to an `.mta` file. Groups made in the GUI's **Actions** dialog are stored in
`~/.config/audio-tagger/actions/`.

## Covers

```sh
atagctl cover add folder.jpg --replace "The Paper Boats"   # embed as Front Cover (--type N for others)
atagctl cover extract -o '%album%' .                       # write <album>.jpg/.png next to each file
atagctl cover remove *.mp3
```

`-o` takes a format string without the extension; the default is the cover file name from the settings
(`folder`). The extension comes from the image data.

## Export and playlists

```sh
atagctl templates                          # csv, html_albums, html_list, json, sfv, txt_list
atagctl export html_list -o list.html .    # or -o - for standard output
atagctl playlist -o "Aurora Fields.m3u8" "Northern Lights"
```

Export templates use the Mp3tag `.mte` syntax: a header, `$loop(%album%)…$loopend()` blocks and format strings.
`--append` adds to an existing file, `--bom` writes a UTF-8 byte order mark. Playlists are extended M3U with paths
relative to the playlist unless the settings say otherwise.

## ReplayGain

Needs [rsgain](https://github.com/complexlogic/rsgain), which measures the loudness and writes the tags.

```sh
atagctl replaygain ~/Music/Album                   # track gain, and album gain for each folder
atagctl replaygain -n ~/Music/Album                # measure and print, change nothing
atagctl replaygain --group tag ~/Music             # an album is the files with the same ALBUM tag in a folder
atagctl replaygain --group none --target -14 *.mp3 # track gain only, at -14 LUFS
atagctl replaygain --remove ~/Music/Album          # delete the ReplayGain tags
```

| Option | Meaning |
| --- | --- |
| `--group folder\|tag\|all\|none` | What one album is: each folder (default), the ALBUM tag, all files together, or no album gain |
| `--target LUFS` | Target loudness, -30 to -5. ReplayGain 2.0 is -18 |
| `--clip n\|p\|a` | Clipping protection: off, for positive gains (default), always |
| `--max-peak DB` | The peak clipping protection keeps under, 0 dB by default |
| `--true-peak` | Use true peak instead of sample peak |
| `--skip-existing` | Leave files alone that already have ReplayGain tags |
| `--lowercase` | Write lower-case tag names |
| `--opus-mode d\|r\|s\|t\|a` | Opus: ReplayGain tags (default), R128 tags, R128 at -23 LUFS, track or album gain in the header |

The defaults come from the settings the GUI dialog saves. A group with one file gets no album gain, and with
`--group tag` a file without an ALBUM tag is measured on its own.

## Tag sources

```sh
atagctl search --artist "Nick Drake" --album "Pink Moon"
atagctl apply -n 0a5e5f19-… "Pink Moon" --cover --zeros
```

`search` prints release ids with title, date, country, format and track count. `apply` writes the release's
album, album artist, date, genre, label, titles, track artists, track and disc numbers and release ids to the
files. Files are matched to release tracks by their track numbers when every file has one, otherwise in the
order given. `--source discogs` uses Discogs, which needs a
personal access token in `settings.ini` (`[tagsources] discogs_token=`). Requests to each server are spaced 1.1 s apart
and retried on HTTP 503 and 429.

## Format strings

```sh
atagctl functions     # every $function and %_info% field with a one-line description
```

- `%field%` is a tag field, `%_info%` a file property (`%_filename%`, `%_directory%`, `%_bitrate%`, `%_length%`,
  `%_covers%`, …).
- `$function(arg,…)` calls one of 65 functions: `$if`, `$if2`, `$num`, `$left`, `$replace`, `$regexp`, `$caps`,
  `$validate`, `$trim`, `$len`, `$meta_sep`, …
- `'text'` is literal text, so `'%'` prints a percent sign and `''` a single quote.

## Filter expressions

| Expression | Matches |
|---|---|
| `artist HAS beatles` | field contains the text (case-insensitive) |
| `genre IS rock` | field equals the text |
| `title MATCHES "^\d+"` | regular expression |
| `comment PRESENT`, `%_covers% MISSING` | field or value exists / is missing |
| `%_bitrate% LESS 192`, `year GREATER 1999`, `track EQUAL 1` | numeric comparisons |
| `NOT a`, `a AND b`, `a OR b`, `( … )` | combinations |
| `beatles` | any field contains the text |

## Exit codes

| Code | Meaning |
|---|---|
| `0` | success (a dry run also returns 0) |
| `1` | bad arguments, or a file, template or action group could not be read or written |
