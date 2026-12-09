# aperture

A terminal emulator for the enrichment center, written in C with ncurses.

It runs your shell in a real pseudo-terminal, emulates an xterm inside an
ncurses window, and frames it the way old end-credits computers looked:
dashed amber panels, a typed **core log** where the resident AI comments
(dryly) on what you do, and an animated ASCII iris that turns into a
watching eye while it talks and a hazard symbol when you break something.

![amber theme](docs/amber.png)
![chamber theme](docs/chamber.png)

## Build

Needs a C compiler and ncursesw (wide-character ncurses, version 6.1 or later).

```bash
# Debian / Ubuntu
sudo apt install build-essential libncurses-dev
# Fedora
sudo dnf install gcc make ncurses-devel
# macOS (Homebrew)
brew install ncurses pkg-config
```

```bash
make
./aperture
```

`make install` copies it to `/usr/local/bin` (set `PREFIX` to change that).

## Usage

```
aperture [options] [-- command [args...]]

  -t THEME   colour theme: amber (default), chamber, lab
  -q         quiet: no commentary
  -n         skip the boot sequence
  -p         start with the side panel hidden
  -s LINES   scrollback lines (default 5000)
  -f         leave fastfetch alone (by default it is asked for small logos)
```

With no command it starts `$SHELL`. `aperture -- htop` runs a single program instead.

### Keys

Everything goes to the program except the `Ctrl+]` prefix:

| Keys | Action |
| --- | --- |
| `^]` `t` | cycle theme (amber → chamber → lab) |
| `^]` `p` | show/hide the side panel |
| `^]` `m` | mute/unmute the commentary |
| `^]` `l` | clear the core log |
| `^]` `[` or `Shift+PgUp` | scrollback (arrows, PgUp/PgDn, `g`/`G`, `q` to leave) |
| `^]` `q` | quit |
| `^]` `^]` | send a literal `^]` |

When the shell exits, press `q` to leave aperture, or `r` / Enter to start a new shell.

### fastfetch

Full-size distro logos are wider than the terminal pane once the side panel
takes its share, so inside aperture `fastfetch` is asked for the distro's
small logo (`--logo-type small`). This is done with a wrapper script in a
temporary folder that only aperture's shell has at the front of its `PATH`.
It is removed when aperture exits. Your fastfetch config is not touched, and
commands that choose a logo themselves (`-l`, `--logo`, `--file`, `--kitty`,
...) are passed through unchanged. Start aperture with `-f` to turn this off.
If your distro has no small logo, fastfetch shows its generic one.

## Themes

- **amber**: monochrome phosphor. Every program colour is mapped to a shade of amber.
- **chamber**: yellow on blue with a pink log, like a CRT photographed in a dim lab. Program colours are kept but adjusted to stay readable on blue.
- **lab**: white and cyan on near-black.

On terminals with only 8 colours, such as the Linux console (the Ctrl+Alt+F1…F6
ttys), every theme keeps the programs' own colours, bright colours are shown
with bold, and text is never drawn in its own background colour.

## What gets emulated

The inner terminal identifies as `xterm-256color` and implements what that
entry and everyday programs rely on: cursor movement, erase/insert/delete,
scroll regions, the alternate screen (vim, less, htop, tmux), SGR with
16/256/24-bit colour, DEC line-drawing characters, UTF-8 with double-width
characters, tab stops, window titles (OSC 0/2) and the usual status replies
(DA, DSR, cursor position). Mouse reporting is not passed through.

## Layout

```
src/vt.c      terminal state machine and screen model
src/art.c     procedural ASCII art (iris, eye, hazard, heart)
src/glados.c  remarks, command/output classification, typed log
src/main.c    ncurses UI, pty, keyboard, event loop
```

The art is computed from shape functions over the unit square, supersampled
per character cell and mapped onto the ramp ` .,-:;/=+%$XH#M@`.

This is an unofficial fan project, not affiliated with or endorsed by Valve.
