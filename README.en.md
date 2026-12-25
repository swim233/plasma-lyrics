<div align="center">

# 🎵 Desktop Lyrics for Plasma 6

**A native Plasma 6 synchronized-lyrics widget — follows any MPRIS player in the session and shows scrolling lyrics on the desktop and in panels, word-by-word lyrics included**

[![Release](https://img.shields.io/github/v/release/swim233/plasma-lyrics?include_prereleases&style=flat-square&logo=github&color=1D99F3)](https://github.com/swim233/plasma-lyrics/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/swim233/plasma-lyrics/ci.yml?branch=main&style=flat-square&logo=githubactions&logoColor=white&label=CI)](https://github.com/swim233/plasma-lyrics/actions/workflows/ci.yml)
[![AUR](https://img.shields.io/aur/version/plasma-lyrics-git?style=flat-square&logo=archlinux&logoColor=white&label=AUR)](https://aur.archlinux.org/packages/plasma-lyrics-git)
[![License](https://img.shields.io/github/license/swim233/plasma-lyrics?style=flat-square&color=blue)](https://github.com/swim233/plasma-lyrics/blob/main/LICENSE)

[![Plasma](https://img.shields.io/badge/KDE_Plasma-6-1D99F3?style=flat-square&logo=kde&logoColor=white)](https://kde.org/plasma-desktop/)
[![Qt](https://img.shields.io/badge/Qt-6.6+-41CD52?style=flat-square&logo=qt&logoColor=white)](https://www.qt.io/)
[![C++](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=c%2B%2B&logoColor=white)](https://isocpp.org/)

<img width="1672" height="941" alt="image" src="https://github.com/user-attachments/assets/b764b95a-2f49-4f84-abc9-baaea75e92e1" />


[中文](README.md) · [Changelog (Chinese)](CHANGELOG.md) · [Report an issue](https://github.com/swim233/plasma-lyrics/issues)

</div>

---

Watches the MPRIS players in the current session and shows synchronized lyrics.
Through `plasma-browser-integration` it supports the NetEase Cloud Music and
Apple Music web players in a browser; local MPRIS players are supported too,
including the Apple Music clients Cider and Sidra.

By default lyrics come from local lyrics, NetEase, AMLL TTML DB and QQ Music, in
that order, falling back automatically when the preferred source has no usable
lyrics.

A persistent track-info row (title — artist) sits above the lyrics, on by default
on the desktop and off in panels; the two are configured independently.

## ✨ Features

- 🖥️ **Desktop and panel forms** — one widget, two forms, each with its own independent appearance settings
- 🎤 **Synchronized scrolling lyrics** — line-by-line highlighting, an optional secondary line (translation or romanization) with its own font settings
- 🔀 **Multi-source fallback** — local → NetEase → AMLL → QQ Music by default
- 📁 **Local lyrics source** — reads an `.lrc` beside the local audio file first, and can also scan a lyrics directory of your choice with the same matching rules
- 🎨 **Customizable appearance** — background style, text outline, font, font size, weight and colors
- 🌗 **Light and dark appearance** — can follow the Plasma style as it turns light or dark
- 💤 **Auto-hide** — hides once playback has been idle longer than a configurable grace period
- 📝 **Manual lyric overrides** — drop in an `.lrc` file to replace any song's lyrics

## 📦 Installation

### Arch Linux (AUR, recommended)

The AUR has three packages that conflict with each other; install one of them:

| Package             | Description                                                        |
| ------------------- | ------------------------------------------------------------------ |
| `plasma-lyrics`     | Downloads the latest release's source and builds it locally        |
| `plasma-lyrics-bin` | Installs the prebuilt release from GitHub Releases, no local build |
| `plasma-lyrics-git` | Builds the latest code on the `main` branch locally                |

```sh
yay -S plasma-lyrics      # or paru -S plasma-lyrics; swap in the package name for the other two
```

### Debian 13 (.deb)

Download the `.deb` and `SHA256SUMS` from
[GitHub Releases](https://github.com/swim233/plasma-lyrics/releases), verify the
checksum, then install:

```sh
sudo apt install ./plasma-lyrics_*_amd64.deb
```

Each release also ships an Arch `.pkg.tar.zst` and a source tarball.

### Build from source

Building needs CMake 3.24+, Ninja, a C++20 compiler, Qt 6 (6.6 or later,
including Qt Declarative), KDE Frameworks 6 (ECM and KI18n), Plasma 6
(libplasma), gettext (builds the translations), and the zlib and fontconfig
development files. At runtime Qt's SQLite driver is also needed (the lyrics cache
uses it), and the widget additionally needs Kirigami, KSvg and KDeclarative (the
settings pages' color buttons come from its `org.kde.kquickcontrols`).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

The top-level CMake options `BUILD_DAEMON`, `BUILD_PLASMOID` and
`BUILD_IMPORT_WAYLYRICS` switch off individual components. All lyric sources are
always built; enable, disable and reorder them on the widget's "Lyrics Service"
settings page. Setting the retired `ENABLE_PROVIDER_NETEASE`,
`ENABLE_PROVIDER_AMLL` or `ENABLE_PROVIDER_QQ` option to `OFF` fails
configuration; remove these options from build arguments and existing CMake caches
(clear cached values with `cmake -S . -B build -U 'ENABLE_PROVIDER_*'`).

## 🚀 Usage

### 1. Start the daemon

After installing, enable the user service:

```sh
systemctl --user enable --now plasma-lyricsd.service
```

### 2. Add the widget

Right-click the desktop or a panel → "Add or Manage Widgets…" → find
**"Desktop Lyrics"** and drag it in.

> [!TIP]
> **Visible next to maximized windows**: setting the "Visibility" of the panel
> that holds the lyrics to "Windows go below" is Plasma's native way to keep
> lyrics visible around maximized windows; desktop widgets cannot sit above
> normal windows.

### 3. Play music

Open any MPRIS player (such as the NetEase Cloud Music web player in a browser)
and the lyrics appear automatically.

### Common tasks

| Task                             | How                                                                                                                                            |
| -------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------- |
| Lyrics too early / too late      | Right-click the widget → shift this song's offset by **±0.5 s**; "Global settings" can add a global offset or edit this song's offset directly |
| Choose the current song's source | Right-click the widget → automatic, or prefer local files, NetEase, AMLL or QQ Music; a temporary fallback never overwrites that choice        |
| Search again right away          | Right-click the widget → "Search for lyrics again", bypassing existing matches and the negative cache                                          |
| Change the appearance            | Right-click the widget → "Configure Desktop Lyrics..."; the desktop and panel forms are configured independently                               |
| Replace a song's lyrics          | Put an `.lrc` at `~/.local/share/plasma-lyrics/overrides/<provider>:<track-id>.lrc` (bilingual supported, see "Lyric sources" below)           |
| Import a waylyrics cache         | `plasma-lyrics-import-waylyrics --source ~/.cache/waylyrics`                                                                                   |

## 🎵 Supported players

A "player" here is whatever reports MPRIS playback state, not the provider the
lyrics come from.

| Player                         | Notes                                                                                                         |
| ------------------------------ | ------------------------------------------------------------------------------------------------------------- |
| NetEase Cloud Music web player | Connected through `plasma-browser-integration` (a browser extension); the project's primary player            |
| Apple Music web player         | Also connected through `plasma-browser-integration` (`music.apple.com`)                                       |
| Local MPRIS players            | Any player that implements the MPRIS interface; Cider and Sidra are treated as Apple Music                    |
| KDE Connect phones             | Supported but ignored by default (adjustable under "Player blacklist" on the "Lyrics Service" page)           |

The NetEase Cloud Music and Apple Music platforms can each be switched off under
"Enable lyrics for these platforms" on the "Lyrics Service" page.

## 🎤 Lyric sources

| Source       | Notes |
| ------------ | ----- |
| Local files  | First by default. Checks for an `.lrc` beside the audio file, then recursively scans the lyrics directory, matching by file name and the `[ti:]`, `[ar:]`, `[al:]` and `[length:]` tags |
| NetEase      | Online search; provides LRC and translations |
| AMLL TTML DB | Searches a cached metadata index locally and downloads TTML on demand; provides translations and word-by-word lyrics |
| QQ Music     | Last by default; provides word-by-word lyrics, translations and romanization (romanization comes only from this source) |

The "Lyrics Service" settings page lets you drag to reorder sources, enable or disable each one, choose the lyrics directory, and adjust network addresses, timeouts and the AMLL index refresh interval.

**Matching notes**

- When a title carries a Chinese translated parenthetical (for example `青さは止んだ (青春已逝)`), matching also retries with it stripped; such a result needs durations within 2 seconds of each other. An `.lrc` in the lyrics directory needs a `[length:mm:ss]` tag for its duration to be compared; the AMLL index has no duration, so such titles never match through that source.
- Local `.lrc` files and override `.lrc` files support bilingual lyrics: at one timestamp the first line is the original and the second is the translation, and any others are ignored; if the lines look like a production credit (for example `作词：` or `Lyricist:`), they are kept as-is.
- The override directory replaces an existing result by exact `<provider>:<track-id>.lrc`; it is separate from the searchable lyrics directory.

**Network proxy**: the "Lyrics Service" page offers direct connection, system proxy, or a custom address (`socks5://host:port` or `http://host:port`, optionally with a user name and password, **stored in plain text**). It applies to NetEase, AMLL and QQ Music, with no exemption for loopback addresses. An invalid address cannot be saved; one already saved leaves those three sources unavailable after the service restarts.

AMLL TTML DB is provided under CC0; rights in the original lyrics and other
third-party content remain with their respective owners. See
[AMLL TTML DB](https://github.com/amll-dev/amll-ttml-db) for the project and its
contributors.

## ⚙️ Configuration and data files

| Path                                              | Purpose                                                                       |
| ------------------------------------------------- | ----------------------------------------------------------------------------- |
| `~/.config/plasma-lyrics/plasma-lyricsd.ini`      | Daemon configuration (INI)                                                    |
| `~/.local/share/plasma-lyrics/lyrics.db`          | Lyrics cache (SQLite), including per-song offsets, preferred sources and the global offset |
| `~/.local/share/plasma-lyrics/lyrics/`            | Default searchable local lyrics directory                                     |
| `~/.local/share/plasma-lyrics/overrides/`         | Manual `.lrc` override directory                                              |
| `~/.local/share/plasma-lyrics/plasma-lyricsd.log` | Optional log file (off by default)                                            |
| `~/.cache/plasma-lyrics/amll-index.jsonl`         | AMLL metadata index cache                                                     |
| `$XDG_RUNTIME_DIR/plasma-lyricsd/state.json`      | Atomic whole-song lyrics snapshot, the widget's only source for lyrics and playback state |

A widget's appearance and text settings live on that widget's own configuration pages; desktop and panel widgets do not affect each other.

## 🔧 Diagnostics

### Replay a match offline

```sh
# Replay the whole matching process for one song, no music needs to be playing
plasma-lyricsd --explain "Song title" "Artist"

# Diagnose a single lyric source, and give the playback platform
plasma-lyricsd --explain --provider amll --platform apple "Song title" "Artist"

# Give the track length (ms) to replay duration-dependent decisions
plasma-lyricsd --explain --length-ms 215000 "Song title" "Artist"
```

The output covers the chain of lyric sources, each source's matching steps and the rejection reasons; when `--provider` names an unavailable source, the available ones are listed.

### Reading the log

```sh
journalctl --user -u plasma-lyricsd.service -f   # follow the daemon log
journalctl --user -u plasma-lyricsd -p 4         # warnings and above only
```

Category names in the log drop the `plasmalyrics.` prefix. At info level the log records the key resolve steps, and all lines of one resolve share a `#number`:

```
#42 resolve: trigger=track-changed identity="Google Chrome" service=org.mpris.MediaPlayer2.plasma-browser-integration fingerprint="mediaSrc:0f3e…" platform=netease music=true title="劣等上等" artist="鏡音リン"
#42 cache miss
#42 search provider=local candidates=0 selected=none elapsed=3ms
#42 search provider=netease candidates=1 selected=1294899572 score=0.900 elapsed=1488ms
#42 fetched: netease/1294899572 lines=59 hasWords=false elapsed=560ms
#42 state=ok from=provider source=netease/1294899572 lines=59 tried=local elapsed=2061ms
```

`trigger=` is the reason for the resolve: `startup`, `track-changed`, `player-changed`, `replay` (a looped track), `research` (a manual search again), `set-preferred` / `clear-preferred` (a preferred source set / cleared).

### Debug logging

Turn on "Record debug details" under "Diagnostics" on the "Lyrics Service" page (off by default, effective after the service restarts), and these categories additionally log at debug level, such as candidate scoring and cache lookups:

| Category | Covers |
| --- | --- |
| `plasmalyrics.daemon` | Service lifecycle and control calls |
| `plasmalyrics.resolver` | The lyric resolution pipeline |
| `plasmalyrics.mpris` | MPRIS player discovery and state |
| `plasmalyrics.provider.netease` / `.amll` / `.local` / `.qq` | Requests and directory scanning of each lyric source |

To debug a single category, use `QT_LOGGING_RULES` (it takes precedence). The daemon is managed by `systemd --user`, so write the variable into the user instance first and then restart the service:

```sh
systemctl --user set-environment QT_LOGGING_RULES="plasmalyrics.mpris.debug=true"
systemctl --user restart plasma-lyricsd

# to revert
systemctl --user unset-environment QT_LOGGING_RULES
systemctl --user restart plasma-lyricsd
```

`QT_LOGGING_RULES` and `kdebugsettings` need the full category name. `kdebugsettings` can also toggle these categories, but once "Record debug details" is ticked, the checkbox wins. The widget's own `plasmalyrics.config` is not affected by that checkbox; control it with `kdebugsettings` or with `QT_LOGGING_RULES` in plasmashell's environment.

### Settings change log

Changing a setting is logged, for example:

```
config changed store=db key=globalOffsetMs old="0" new="-300"
config changed store=applet applet=12 form=desktop key=desktopFontSize old="34" new="36"
```

The widget's record lands in plasmashell's log; read it with `journalctl --user QT_CATEGORY=plasmalyrics.config`. The daemon receives the same line too. The proxy address is logged without credentials.

## 🛠️ Development checks

```sh
ctest --test-dir build --output-on-failure
/usr/lib/qt6/bin/qmllint --bare -I build/bin -I /usr/lib/qt6/qml \
  --unqualified disable --max-warnings 0 \
  frontend/plasmoid/package/contents/config/config.qml \
  frontend/plasmoid/package/contents/ui/*.qml \
  frontend/plasmoid/package/contents/ui/config/*.qml
sh frontend/plasmoid/translations/check-pot-freshness.sh
sh frontend/plasmoid/translations/check-message-coverage.sh
xmllint --noout frontend/plasmoid/package/contents/config/main.xml
QML2_IMPORT_PATH="$PWD/build/bin" plasmoidviewer -a io.github.swim233.plasma-lyrics -f planar
```

- Use Qt 6's `/usr/lib/qt6/bin/qmllint`; `--bare` stops it resolving this project's module from a copy already installed on the machine, so it uses the fresh build in `build/bin`.
- The two translation scripts check whether the translation template is out of date and whether any `.qml` file is missed.
- CI builds and tests on Arch Linux and Debian 13; Arch also has a `-Werror` build, qmllint, translation checks and namcap, and Debian builds the `.deb` package. Per-release changes are in [CHANGELOG.md](CHANGELOG.md) (in Chinese).

## 📄 License

[GPL-2.0-only](LICENSE)
