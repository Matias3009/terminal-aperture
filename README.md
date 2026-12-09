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
  -f         keep the real fastfetch/neofetch (by default they show aperture's fetch)
  --fetch    print system information with the aperture logo, then exit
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

### Fetch

Inside aperture, `fastfetch`, `neofetch` and `aperture-fetch` all show
aperture's own fetch: the aperture iris next to your system information
(OS, kernel, uptime, packages, shell, CPU, memory, disk). It measures the
terminal first and always fits:

- logo beside the info when there is room,
- logo above the info when the pane is narrow,
- info alone when the pane is tiny,

and it drops the least important lines and shortens long values (`…`) before
anything scrolls out of view. Packages are counted for Portage, dpkg, pacman
and apk.

This works through small wrapper scripts in a temporary folder that only
aperture's shell has at the front of its `PATH`. Nothing on your system is
changed, the folder is removed when aperture exits, and the real programs
still run if you call them by full path (`/usr/bin/fastfetch`). Start
aperture with `-f` to keep the real ones. `aperture --fetch` also works
outside aperture.

### chatglad (optional local AI)

```bash
make chat
```

This optional target downloads [llama.cpp](https://github.com/ggml-org/llama.cpp)
(a pinned release) and builds it. It then downloads a small language model
([Qwen2.5-1.5B-Instruct](https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF),
Q4_K_M, 1.1 GB, Apache-2.0), checks its SHA-256 and builds `chatglad`. A
plain `make` does none of this. Building needs `git`, `cmake`, a C++
compiler and `curl`.

Then start `./aperture` and type `chatglad`. It refuses to run outside aperture.

- Runs entirely on your machine: no network, no server, no account.
- About 1.1 GB of disk and 1.5–2 GB of RAM while chatting, nothing when closed.
- Replies stream in character, and the side panel shows the watching eye while the AI talks.
- `/reset` forgets the conversation, `/exit` or Ctrl+D leaves, Ctrl+C stops a reply.

**What it knows.** A model this small can't be retrained here, so its
knowledge is given to it as reference text it reads when it wakes up (that's
the few seconds of "waking up the central core"):

- the Portal games: Aperture Science, GLaDOS, Chell, Wheatley, Cave Johnson, Caroline and the testing elements (`src/knowledge.h`),
- this computer: live OS, kernel, CPU, memory, disk, uptime and package facts, gathered at start-up,
- this terminal's keys and commands,
- a C/C++ support sheet: common crashes, linker and compiler errors, sanitizers, gdb, memory rules, modern C++ habits,
- anything you write in `~/.config/aperture/knowledge.txt`.

It's a 1.5B model, so expect a sarcastic helper that is right about the basics,
not an expert. It can mix up lore details or write C++ with bugs, so check any
code it gives you.

**Other models.** Pass a different GGUF file and its hash to make:

```bash
# better at C/C++, weaker at chatting (1.1 GB, Apache-2.0)
make chat MODEL_URL=https://huggingface.co/Qwen/Qwen2.5-Coder-1.5B-Instruct-GGUF/resolve/main/qwen2.5-coder-1.5b-instruct-q4_k_m.gguf \
          MODEL_SHA256=cc324af070c2ecbfd324a30884d2f951a7ff756aba85cb811a6ec436933bb046
```

```bash
# smarter overall, slower: 2.1 GB, about 3 GB of RAM (Qwen research licence: personal, non-commercial use)
make chat MODEL_URL=https://huggingface.co/Qwen/Qwen2.5-3B-Instruct-GGUF/resolve/main/qwen2.5-3b-instruct-q4_k_m.gguf \
          MODEL_SHA256=626b4a6678b86442240e33df819e00132d3ba7dddfe1cdc4fbb18e0a9615c62d
```

To switch models, delete `models/chatglad.gguf` first.
You can also point `APERTURE_MODEL` at any GGUF file.

`make install-chat` installs `chatglad` and the model under `PREFIX`. `make distclean`
removes the downloaded llama.cpp and model.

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
src/fetch.c   the built-in fetch (aperture --fetch)
src/chatglad.c  the optional local AI chat (make chat)
src/knowledge.h what chatglad is told before every conversation
src/main.c    ncurses UI, pty, keyboard, event loop
```

The art is computed from shape functions over the unit square, supersampled
per character cell and mapped onto the ramp ` .,-:;/=+%$XH#M@`.

This is an unofficial fan project, not affiliated with or endorsed by Valve.
