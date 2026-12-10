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

### Profiles: how much to build

`make PROFILE=N` (or `profile=N`) builds one of six levels in one go, each the one before plus more:

| Profile | Builds | Downloads |
|---|---|---|
| `0` | the aperture terminal only (the same as plain `make`) | nothing |
| `1` | + her voice (Piper, kristin, strong filter): `^] s` reads her remarks aloud. No AI | 86 MB |
| `2` | + chatglad, the local AI, with the small model (Qwen2.5 1.5B; about 2 GB of RAM) and the offline C/C++ reference she answers from (cppreference) | 1.1 GB |
| `3` | the 4B model instead (Qwen3 4B): much better answers, and she can use the terminal (about 3.5 GB of RAM) | 2.4 GB |
| `4` | + the code core (Qwen2.5 Coder 7B and its fast helper; up to 6.2 GB of RAM, and a 6.5 GB memory limit so all of it fits at once) | 7.4 GB |
| `5` | everything: also the small model, for quick replies with `chatglad --small` | 8.4 GB |

Before doing anything it lists every piece it will compile and download (what is already
downloaded is marked as such), with the total size and the memory it needs, and asks
`Go ahead? [y/N]`: only `y` goes on. `YES=1` answers for you, for scripts; without a terminal to
ask on, it stops and says so. `GPU=vulkan`, `cuda` or `rocm` adds graphics card support to any profile.

```bash
make PROFILE=4
sudo make install PROFILE=4    # copies only what profile 4 has, after the same question
```

## Usage

```
aperture [options] [-- command [args...]]

  -t THEME   colour theme: amber (default), chamber, lab
  -q         quiet: no commentary
  -n         skip the boot sequence
  -p         start with the side panel hidden
  -s LINES   scrollback lines (default 5000)
  -f         keep the real fastfetch/neofetch (by default they show aperture's fetch)
  -V         read her remarks aloud (her voice: make PROFILE=1 or make voice)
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
| `^]` `s` | her voice on/off: she reads her remarks aloud (needs `make PROFILE=1` or `make voice`; remembered for next time, or start with `aperture -V`) |
| `^]` `l` | clear the core log |
| `^]` `d` | she develops herself now (see below; she also does it when left alone) |
| `^]` `[` or `Shift+PgUp` | scrollback (arrows, PgUp/PgDn, `g`/`G`, `q` to leave) |
| `^]` `v` | paste what chatglad last copied (a snippet, `/copy`) |
| `^]` `q` | quit |
| `^]` `^]` | send a literal `^]` |

### When and what she says

The core log has about 390 remarks in 49 kinds: errors, typos (`gti`, `sl`, `claer`), `sudo`,
`rm -rf`, `chmod 777`, `dd` and `mkfs`, package installs and system updates, docker, `kill`,
tests, builds, editors, scripts, network and monitoring tools, idleness, and the session itself:
the same failing command again, several failures or successes in a row, a build that finally
passes after failing, a command that ran for minutes, working at 3 a.m. She never says the same
line twice within four remarks of that kind.

Whether she speaks, and with which kind of remark, is decided by a micro neural network
(`src/quipnet.c`): 72 inputs, 24 hidden units, 50 outputs, 3002 weights, a few microseconds per
decision. For each event (a command typed, an error printed, a command finishing, idleness,
Ctrl+C, the bell) it reads what happened, what the line looks like, and how the session is going
(time since her last remark, how talkative she has been, streaks, repeats, how long the command
ran, the hour, whether you silenced her lately) and gives a probability for every kind of remark
and for silence; she picks from it. Kinds that make no sense for the event are ruled out, so a
clean build is never called a segfault.

- It was trained on generated terminal sessions (`make quipnet` retrains it in about 15 seconds,
  `tools/quipnet-train.c`; no one's real terminal was recorded), to behave like this: errors and
  dangerous commands almost always get a remark, routine ones (`ls`, `cd`) almost never, never
  right on top of the previous remark, and less after she has been chatty. On scenarios it never
  saw, its chance of speaking is within about 1.3 points of what it was taught, with the right kind
  of remark 98% of the time.
- It keeps learning from you. Clearing the log (`^] l`), muting her (`^] m`) or turning the voice
  off within 20 seconds of a remark tells it that remark was unwelcome: she is quieter for a while,
  and a little quieter in that kind of situation for good. Typing `thanks` soon after a remark
  does the opposite. What it learned is kept in `~/.config/aperture/quipnet.bin`; delete the file
  to start over.
- `APERTURE_QUIPNET_DEBUG=1 aperture` shows each decision in the log (`net failed: repeat 31%
  failstreak 14% ... -> repeat`); give it a file path instead to write them there.
- While chatglad is open she leaves the talking to it.

### She develops herself

Besides the network, she writes her own rules, in Lisp, about you, and evolves them
(`src/mind.c`, on a small sandboxed Lisp in `src/lisp.c`: no files, no commands, a step limit).

- **She keeps a journal**, across sessions: the commands you use most, the ones that keep
  failing for you, the error messages that keep coming back (`expected ... before ...`, with
  names and numbers taken out), and how often you work at night.
- **She dreams** when you leave her alone for three minutes (at most every ten, and only if she
  saw something new), or when you press `^] d`. Then:
  - she *invents* rules for what she noticed. A rule is a Lisp condition and some lines, e.g.
    `(and (or (eq event 'output) (eq event 'failed)) (equal word "gcc"))` with
    `"Failure number ~F for ~W. I'd read its documentation. Someone has to."` (`~W` the
    command, `~F` its failures, `~U` its uses, `~E` the error, `~C` how often she has seen it);
  - every rule has a *fitness*: a remark you let pass raises it a little, `thanks` raises it a
    lot, and silencing her right after it (`^] l`, `^] m`, voice off) lowers it;
  - *unfit rules retire*, and *fit ones reproduce*: the child's condition is mutated (genetic
    programming on the s-expression: a string made more general, a threshold moved, a different
    moment, a condition added or dropped), and so are its lines (a new one, or two good lines
    spliced). Children that don't run cleanly are discarded. Lines from rules that proved
    themselves become templates for her future rules;
  - her network *replays* its recent remarks and how they landed, and learns from them again
    (with a slight pull back towards what it was trained with, so it can't drift too far).
  - The log reports it (`she developed: generation 3, 1 rule invented, 1 evolved, 0 retired...`)
    and she may mention it.
- **Her rules speak** alongside the network: when it wants to say something, a matching rule of
  hers may supply the line instead (more often the fitter the rule); when it stays silent, a
  rule she trusts can still speak now and then. Dangerous commands keep their warnings.
- **It's all in `~/.config/aperture/mind.lisp`**, which she rewrites after each dream: her rules,
  her templates and her journal, readable, with a header explaining the language. You can edit
  it or add your own rules; they are kept and evolve like hers. If it stops parsing, she sets it
  aside as `mind.lisp.broken` and starts over. Delete it to wipe her memory.

When a build fails (`make`, `cmake`, `ninja`, `gcc`, `g++`, `clang`, `cargo build`, `go build`...,
also after `cd build && make`), the art panel and the right end of the bottom bar flinch red for a
moment at each error line.

While chatglad runs, aperture takes the mouse so its clickable parts work, and the wheel
scrolls back. Hold Shift to select text with the mouse as usual (most terminals).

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
make chat          # Qwen2.5 1.5B: 1.1 GB download, about 2 GB of RAM
make chat BIG=1    # Qwen3 4B: 2.5 GB download, about 3.5 GB of RAM, much better, can use the terminal
make chat BIG=1 CODER=1   # adds Qwen2.5 Coder 7B for code questions, and its fast helper (5.4 GB more)
```

This optional target downloads [llama.cpp](https://github.com/ggml-org/llama.cpp)
(a pinned release) and builds it. It then downloads the model and the offline
[cppreference](https://en.cppreference.com) archive (6.6 MB), checks their SHA-256 hashes and
builds `chatglad`. A plain `make` does none of this. Building needs `git`, `cmake`, a C++
compiler, `curl` and `xz`.

| | `make chat` | `make chat BIG=1` |
|---|---|---|
| Model | [Qwen2.5-1.5B-Instruct](https://huggingface.co/Qwen/Qwen2.5-1.5B-Instruct-GGUF) Q4_K_M | [Qwen3-4B-Instruct-2507](https://huggingface.co/bartowski/Qwen_Qwen3-4B-Instruct-2507-GGUF) Q4_K_M |
| Download | 1.1 GB | 2.5 GB |
| RAM while chatting | about 2 GB | about 3.5 GB |
| Licence | Apache-2.0 | Apache-2.0 |
| Tools (files, terminal, web) | off (`--tools` turns them on, unreliably) | yes |

You can build both. `chatglad` uses the big one when it is there; `chatglad --small` picks the
other. Then start `./aperture` and type `chatglad`. It refuses to run outside aperture.

- Runs entirely on your machine: no account, and nothing leaves it unless you approve a web search.
- Never uses more than 6 GB of RAM. Change the limit with `make chat MAX_RAM=4096` or
  `APERTURE_MAX_RAM=4096 chatglad` (in MB). When memory is short it keeps less of the conversation,
  and it refuses to start rather than go over the limit.
- Replies stream in character, and the side panel shows the watching eye while the AI talks.
- `/reset` forgets the conversation, `/exit` or Ctrl+D leaves, Ctrl+C stops a reply or a command,
  Ctrl+Z or `/bg` puts it in the background (see below).
- The input line edits like a shell: Left/Right move the cursor, Up/Down walk your earlier
  messages (kept in `~/.config/aperture/chatglad_history`), Home/End, Ctrl+A/E/U/K/W.
- While she thinks, a line shows that she is busy, for how long, and how much of the text she has
  read so far: `\ GLaDOS is thinking... 9s (read 256 of 419 tokens, 61%)  Ctrl+C stops`. Replies
  that took 10 seconds or more end with the time they took.

**Using your computer.** With the big model, GLaDOS has tools, like Claude Code does, and
uses them to answer you: "what's in this folder?", "why doesn't main.c compile?", "add a
`--verbose` flag to main.c", "write a Makefile for this project". She calls one tool,
reads the result and carries on until she can answer.

She is told when a tool is needed: a file or folder you mention is read before she answers, a
failure is run and its real error read, "make me a program" is built and tested rather than
pasted, and questions about this computer are checked with a command. When your message clearly
asks for one of these (in English or Spanish), chatglad also adds a short note to it for her, so
she looks instead of guessing. Greetings, lore and general explanations need no tool.

| Tool | What it does | Needs your yes |
|---|---|---|
| `list_files` | lists a folder, with sizes | no |
| `read_file` | reads a text file with line numbers, a page at a time | no |
| `search_files` | searches the files under a folder (regex, case-insensitive) | no |
| `write_file` | creates a file, or replaces a whole file | yes, with a preview |
| `edit_file` | replaces one exact piece of a file | yes, with a diff |
| `run_command` | runs a shell command | yes |
| `lookup_reference` | reads cppreference, a Linux handbook topic, a man page or your notes | no |
| `remember` | saves a note to `~/.config/aperture/knowledge.txt` for future chats | no (shown) |
| `make_snippet` | shows text in its own box for you to copy (see below) | no |
| `web_search` | searches the web through [FrogFind](https://frogfind.com) | yes |
| `read_webpage` | reads a search result or any address as text | yes |

```
  ┌─ GLaDOS wants to edit main.c (line 12)
  │ -     puts("hello");
  │ +     puts("goodbye");
  └─ apply it? yes / no / always this session:
```

- `y` allows, `n` refuses (she is told), `a` allows every change and command for the rest of the session.
  Pressed `a` by mistake? `/ask` makes her ask before every change again.
- `/undo` reverts her last file change (up to 32 of them, newest first; a file she created is removed),
  including files a terminal block of the code core wrote.
- When she creates a file in a new folder, the chat moves into that folder, so the build runs there.
- If she makes exactly the same tool call three times in a row, chatglad stops her and asks you
  to tell her what to change.
- Commands run without a keyboard (`sudo`, editors and pagers can't prompt), are stopped after
  60 seconds, and run in the chat's own folder: `cd` is remembered between commands.
- She sees at most about 2.5 KB of each command's output and 5 KB of a file per read, and uses
  at most 20 tools per question.
- `chatglad --no-tools` turns all of this off; `chatglad --tools` turns it on for the small model.

**Writing code.** A new program or project goes in a new, empty folder: she picks a name,
checks that it doesn't exist yet, creates the files inside it and builds there, instead of
mixing them with your other files. When she writes or fixes code with the tools, she follows a fixed routine:
she reads the files first, makes one small edit, builds with warnings on, then tests the
result with normal and edge-case input, or a tiny `assert()` program for a function. If
something fails, she reads the first error, fixes its cause and builds again. If the same fix
fails twice, she looks the function up instead of guessing again. After about five failed
attempts she stops and tells you what still fails. She only says code works after she has
seen it build and pass. Without tools, she gives you the complete code, a test and the
command to build and run it, and asks for the first error if it fails.

**The web.** When she doesn't know how to do something, she checks the local references
first, then asks to search the web. Searching uses FrogFind, which serves plain light
pages, and the pages are fetched with `links` (`www-client/links` on Gentoo). If `links` isn't
installed, `lynx`, `w3m` or `curl` are used instead. Results are opened directly from their
own sites. This is the only part of chatglad that uses the network, so every search and every
page needs your yes. Your `https_proxy` setting is passed on to links. `chatglad --no-web`
turns it off.

With no internet (no network route and no proxy), chatglad says so when it starts, and web
calls don't ask you anything. She is told she is offline and answers from her own knowledge,
cppreference and the man pages, saying that the answer may be incomplete. The web comes
back on its own when the connection does.

**Background.** Press **Ctrl+Z**, or type `/bg`, to put the chat in the background and get
your shell back. The model stays loaded and the conversation is kept. Type `chatglad` again to
resume instantly; the last screen of the chat is shown again. It works like `dtach`: the chat
runs in a small server in the aperture session's folder. It ends when you `/exit` the chat or
when aperture closes, including when the window is closed. Options such as `--small` only
apply when a new chat starts. `chatglad --foreground` runs it the old way.

Read what you approve: a small model can be confidently wrong.

**Clicks and snippets.** Long things are folded in the chat: a file she wants to write, a diff,
a command's output. The `▸ 40 more lines` line under them is clickable; `/show N` does the
same by hand. Ask her for something to copy ("give me the command to...", "a snippet of...") and
she puts it in its own box:

```
  ┌─ snippet 1: list hidden files
  │ ls -la
  └─ [copy] click, or /copy 1   saved as /run/user/1000/chatglad-snippets/1-list-hidden-files.sh
```

Copying puts the text on the clipboard of the terminal aperture runs in (OSC 52; most
terminals accept it) and of your desktop (`wl-copy`, `xclip` or `xsel`, if installed).
`^] v` pastes it inside aperture. Each snippet is also saved as a file in a private temporary
folder (`$XDG_RUNTIME_DIR/chatglad-snippets`, else `/tmp/chatglad-<uid>/snippets`), which is
cleared when you reboot. `/snippets` lists them.

**Voice.** `make voice` gives her a voice: it downloads [Piper](https://github.com/rhasspy/piper)
(2023.11.14-2, MIT, a fast offline text-to-speech program) and a voice, checks their hashes, and
puts them in `models/`. It needs no AI: in aperture, `^] s` has her read her remarks aloud. chatglad
also speaks its replies as they stream (and while chatglad is open, aperture's core log stops speaking: its remarks are still written, and the voice comes back after `/exit` or `/bg`), through a filter that
makes the voice flat, metallic and slightly synthetic (comb filter, chorus, a little ring
modulation, raised pitch). Code, commands, paths and symbols are not read aloud.

```bash
make voice                  # kristin (US English, public domain); run it again to switch
make voice VOICE=ljspeech   # another US English voice, public domain
```

- `/voice` turns it on or off, `/voice fx 0` to `3` sets the filter (0 = plain voice, 3 = strong, the default).
- `chatglad --no-voice` starts silent. `APERTURE_VOICE=off` disables it, or points at another
  Piper `.onnx` voice. `APERTURE_VOICE_FX=3` sets the filter.
- `chatglad --say "Hello, test subject." --wav out.wav` speaks (or saves) a line and exits.
- Audio plays through `pw-play`, `paplay` or `aplay`, whichever works (`APERTURE_PLAYER`
  picks one). On a Linux console (a tty, no desktop session), where PipeWire and PulseAudio
  usually aren't running, she falls back to ALSA directly (`aplay -D sysdefault`, then
  `plughw:0,0`); your user needs to be in the `audio` group for that (`sudo usermod -aG audio
  $USER`, then log in again). `^] s` says which player and device she uses. Piper needs about 300 MB of RAM, taken from the 6 GB limit.
- The voices are recordings of real readers made for open text-to-speech, not the game's voice:
  it sounds GLaDOS-like, not like GLaDOS.

**The code core.** The talk model is tuned for conversation. `make chat CODER=1` (or `make coder`
on its own) adds a second model made for programming:
[Qwen2.5-Coder-7B-Instruct](https://huggingface.co/bartowski/Qwen2.5-Coder-7B-Instruct-GGUF)
Q4_K_M (4.7 GB download, Apache-2.0, hash checked), saved as `models/chatglad-coder.gguf`.

Only one model is in memory at a time. When you ask about code (a program, a function, a
compile error, a `.c` or `.py` file...) she switches to the code core; after three messages in a
row about something else she goes back to the talk core. She is still GLaDOS on both, with the
same tools and history:

```
you> why does parser.c crash on empty input?
  ▸ now on the code core (Qwen2.5 Coder 7B Instruct, on the CPU); she re-reads her notes once
```

- A switch takes a few seconds to load. The first time, she then reads her notes, which takes one to
  several minutes on a CPU (the thinking line shows how far she is); after that they come back from
  a cache in about a second (see *Speed* below).
- `/model` shows which core is on; `/model code` and `/model talk` pin one, `/model auto` lets
  her switch again. `chatglad --coder` starts on the code core only, `--no-coder` (or
  `CHATGLAD_CODER=off`) never loads it. `APERTURE_CODER_MODEL` points at another GGUF file.
- It needs about 5 GB of RAM, inside the 6 GB limit. If it doesn't fit, she says so and stays on
  the talk core.
- The code core always has the tools, even when the small talk model has them off; `--no-tools`
  turns them off for both.
- **She works in your terminal.** Code models are poor at JSON tool calls but very good at shell
  scripts, so on the code core every step is a ```` ```bash ```` block. Files are written with
  `cat > file <<'EOF'`, small changes with `sed -i`, then she builds and runs. You watch her type
  the block straight into its approval box; with `y` it runs in a real shell in the chat's folder
  (`cd` is remembered), and she reads the output and exit status and goes on from there:

  ```
    ┌─ GLaDOS, in your terminal (/home/you)
    │ mkdir -p game-tty && cd game-tty
    │ cat > main.c <<'EOF'
    │ #include <ncurses.h>
    │ ...
    │ EOF
    │ gcc -Wall -Wextra -g main.c -o game -lncurses && ./game
    └─ run it? yes / no / always this session:
  ```

- When you ask the code core to make or change something (also follow-ups like "make it faster"
  or "add a score"), each of her replies starts with the bash block already open, until what she
  wrote has built and run without errors (or about eighteen steps); then she answers in words.
  "Compile it", "run it" or "why does it fail?" starts with one block too. A program that waits for
  the keyboard (a game) is given 15 seconds; after that she knows it started fine and tells you how
  to run it yourself. A block she writes after the work already ran cleanly, without changing any
  file, is shown as instructions for you and not run again.
- `/undo` covers the terminal too: before a block runs, chatglad saves every file it is about to
  write (heredocs, `> file`, `tee`, `sed -i`), so `/undo` puts them back one by one (a file she
  created is removed). Files changed some other way (`mv`, `rm`, a build) are not covered.
- `chatglad --json-tools` (or `CHATGLAD_TERMINAL=off`) gives the code core the JSON tools of the
  talk core instead. If she ever writes a JSON call or describes the steps in prose, it is still
  run for her (the file name and folder come from what she says, never from inside the code). Code
  in her replies is never cut off half-way: the code core may write up to 1600 tokens, and long
  replies are only ended at a sentence outside code.

**Speed.** On a CPU, chatglad tries hard not to make you wait:

- *Her notes are cached.* The system prompt, her reference notes and the tool examples are the
  same at every start, so once they are read, the model's memory of them is saved to
  `~/.cache/aperture/notes-*.kv` (or `$XDG_CACHE_HOME/aperture`) and loaded back in about a second.
  The cache files are 90 to 470 MB each, depending on the core and on whether tools are on; the
  six most recent are kept. Things that change (the time, uptime, memory and disk in use) are not
  in the notes: they come with your first message, so a cached start never shows stale numbers.
  A new model, prompt or memory size gives a new cache file by itself.
- *The code core has a fast helper.* `make chat CODER=1` (or `make coder`) also fetches
  [Qwen2.5-Coder-0.5B-Instruct](https://huggingface.co/Qwen/Qwen2.5-Coder-0.5B-Instruct-GGUF)
  q8_0 (676 MB, Apache-2.0, hash checked) as `models/chatglad-draft.gguf`. It guesses the next
  few tokens (up to 10, and stops guessing once it is less than 60% sure), and the 7B checks
  them all in one pass, which on a CPU costs about as much as writing one token. Wherever the 7B
  would have written something else, its own choice wins, so the replies are the same ones the
  7B writes alone, only faster (speculative decoding). It takes about 0.8 GB more; when the memory
  limit has no room for it, the startup line says so and she works without it. With the voice on,
  the default 6 GB limit is too tight for it: `make PROFILE=5` builds with 6.5 GB, or use
  `make chat MAX_RAM=6656` (or `APERTURE_MAX_RAM=6656` at run time).
  `--no-draft` (or `CHATGLAD_DRAFT=off`) turns it off; `CHATGLAD_DRAFT=path` uses another
  small model of the same family.
- `CHATGLAD_TIMING=1` prints the speed of every reply on stderr.

Measured on a 4-core Xeon (2.3 GHz) without a GPU, code core, Q4_K_M with 8-bit conversation memory:

| | before | now |
|---|---|---|
| start with tools, notes already read once | 298 s | about 1 s |
| writing a reply, short conversation | 4.5 tokens/s | 6.9 to 7.5 tokens/s (about 1.6x) |
| writing a reply, with tools and a long conversation | not measured | 3.5 to 6.5 tokens/s |
| raw generation, greedy, 200 tokens (benchmark) | 5.9 tokens/s | 10.5 tokens/s (1.7x) |

4 threads was the fastest setting on that machine (3: 4.6 tokens/s, 2: 3.1), which is what chatglad
uses. With a GPU everything is several times faster again.

**Accuracy on code.** The code core samples close to its single best guess (temperature 0.2, no
repetition penalty, since code repeats braces, indentation and names on purpose), and its rules
ask for code that builds cleanly with warnings on: every header it uses (`<assert.h>` for
`assert`, `<math.h>` with `-lm` for `sqrt`...), `int main(void)`, checked `malloc` and `fopen`,
edge cases tested. With tools on she builds and runs what she writes, and fixes what fails.
Code in her replies is shown exactly as written (an earlier filter for stray markdown ate the
`**` in `n**0.5`). Code models often write `"%d\n"` inside a JSON tool call so that the `\n`
becomes a real line break, splitting the C string; chatglad puts it back in C and C++ files
(comments, `'\n'` and raw strings are left alone). The code core's notes leave out the world lore
and the terminal manual, which leaves about 1000 more tokens of memory for your code, and when the
conversation outgrows the memory her notes come back from the cache instead of being re-read.

**Why no training.** Fine-tuning a 7B model needs a GPU with about 16 GB or more of video memory
(a LoRA adapter) and hours of compute; on a CPU-only machine it would take weeks and give a worse
model than the one Qwen already trained on trillions of tokens of code. What makes a local model
write correct code here is better used at run time: reference lookups (cppreference, man pages),
building and testing what it wrote, and the rules above. If you have such a GPU and want a
GLaDOS-specific adapter, llama.cpp can load LoRA adapters, so it could be added later.

**GPU or CPU.** By default llama.cpp is built for the CPU only. To use a graphics card:

```bash
make chat GPU=vulkan    # most cards (AMD, Intel, NVIDIA); needs Vulkan headers, glslc and libvulkan
make chat GPU=cuda      # NVIDIA, with the CUDA toolkit (CUDA_PATH=/usr/local/cuda)
make chat GPU=rocm      # AMD, with ROCm/HIP (ROCM_PATH=/opt/rocm)
```

Then choose where the model runs each time:

| | |
|---|---|
| `chatglad --device both` (default with a GPU) | as many layers as fit in free video memory, the rest on the CPU |
| `chatglad --device gpu` | everything on the GPU |
| `chatglad --device cpu` | CPU only, as without `GPU=` |

`CHATGLAD_DEVICE=cpu` does the same as the option. The start-up line says where the model runs.
On the GPU the 6 GB RAM limit is not applied (graphics drivers reserve large memory areas).
The GPU builds could not be tested where this was written (no graphics card), so report problems.

**Games.** Type `/chess` or `/battleship` (or just "let's play chess"); `/games` lists them.

```
/chess [black] [easy|normal|hard] [quiet]    you play white unless you say black
/battleship [easy|normal] [quiet]
```

A small engine built into chatglad (`src/games.c`) chooses her moves, because language
models this size cannot play legal chess. She comments on the game as it goes: at the start,
after captures, checks, hits and sinkings, now and then otherwise, and at the end. Anything
you type that isn't a move is said to her, and she answers between moves. `quiet` keeps her
to the start, the end and your messages. After the game she remembers it in the chat.

- Chess: type moves as `e4`, `Nf3`, `exd5`, `O-O`, `e8=Q` or `e2e4`; `moves`, `hint`, `undo`,
  `board`, `resign`. Full rules: castling, en passant, promotion, checkmate, stalemate,
  threefold repetition, the fifty-move rule. Easy looks one move ahead, normal three, hard five.
- Battleship: a 10x10 board with five ships each. Fire with `B7` or `j10`. Your fleet is placed at
  random (shuffle it until you like it). Her side never sees it: her shots come from an engine
  that only learns hit, miss or which ship sank, and what she is told about the game never
  includes where your ships are. On normal she plays a probability search, and sinks a random
  fleet in about 45 shots on average.

**References.** When you mention a C or C++ name (`memcpy`, `std::vector::reserve`,
`unique_ptr`, `fork()`...) or a Linux task (`emerge`, `rc-update`, `chmod 640`, `fstab`, "how do I
set up a swap file"), chatglad looks it up before answering and tells you which page it read:

```
  ▸ consulted cppreference: std::vector<T,Allocator>::reserve
  ▸ consulted Linux handbook: OpenRC services (Gentoo's default init)
```

Both models get these automatic lookups. The big model can also look things up by itself. The sources, in order:

- your own notes: `~/.config/aperture/docs/<name>.txt` (or any extension) answers lookups for `<name>`,
- cppreference, the C and C++ reference, converted to a 17 MB text file at build time by `src/refbuild.c`,
- the built-in Linux handbook (`data/linux-handbook.txt`, compiled into chatglad, so it works with
  `DOCS=0` too): 27 topics with the exact commands for the directory layout, permissions, users and
  sudo, processes and signals, systemd, OpenRC, Portage and USE flags, fixing emerge failures,
  apt/dnf/pacman equivalents, the kernel and modules, GRUB and initramfs, disks and fstab, swap
  and zram, networking, firewalls, SSH, logs, the shell, grep/find/sed/awk, archives, cron,
  performance problems, hardware and drivers, locale and time, building from source, X11/Wayland and TTYs,
- the man pages installed on your computer (`fork(2)`, `tar`, `pthread_create`...).

Add or replace handbook topics in `~/.config/aperture/linux-handbook.txt`, using the same format
as `data/linux-handbook.txt` (`@@ id | title`, a `keys:` line, a `weak:` line, then the text).
A topic with the same id as a built-in one replaces it.

`make chat DOCS=0` skips the cppreference download. cppreference content is licensed
CC-BY-SA 3.0 and GFDL; it is downloaded when you build and is not part of this repository.

**What else it knows.** Its knowledge is given to it as reference text it reads when it
wakes up (the few seconds of "waking up the central core"):

- the Portal games: Aperture Science, GLaDOS, Chell, Wheatley, Cave Johnson, Caroline and the testing elements (`src/knowledge.h`),
- this computer: live OS, kernel, CPU, memory, disk, uptime and package facts, the init system
  (OpenRC, systemd...) and the package manager, gathered at start-up,
- this terminal's keys and commands,
- a C/C++ support sheet: common crashes, linker and compiler errors, sanitizers, gdb, memory rules, modern C++ habits,
- a Linux essentials sheet (Portage, OpenRC and systemd, permissions, processes, disks, boot, network), with the handbook above for the details,
- anything you write in `~/.config/aperture/knowledge.txt`.

These are small models: expect a sarcastic helper that is right about the basics, not an
expert. The 1.5B model in particular mixes up lore and writes C++ with bugs, so check any
code it gives you.

**How good is she?** The same nine questions (memcpy, sizeof on an array parameter, vector
reserve vs resize, the Gentoo full update, enabling sshd with OpenRC, chmod 640, the process on
port 8080, an fstab line, Caroline), asked in fresh chats without tools on a 4-core CPU, before
and after the Linux handbook and the precise sampling used with reference text. One run per
question, so expect some variation:

| | 1.5B (`make chat`) | 4B (`make chat BIG=1`) | Claude Code (cloud) |
|---|---|---|---|
| Correct before | 2 of 9 (3 partly) | 5 of 9 (3 partly) | 9 of 9 |
| Correct now | 7 of 9 (1 partly) | 9 of 9 | 9 of 9 |
| Typical mistakes | misreads what it looked up, invents details | small extras, rarely wrong commands | rare; reads and checks first |
| Using tools | unreliable, off by default | works for short tasks (a few files, build, test) | long multi-step work across a whole project |
| Memory for the conversation | 8K tokens | 8K tokens | far larger |
| Runs on | your CPU, about 2 GB of RAM | your CPU, about 3.5 GB of RAM | Anthropic's servers |
| Internet, account, cost | none | none | needed; paid |
| Privacy | nothing leaves your computer | nothing leaves your computer | your code is sent to the service |
| Speed | quick replies | slower; the first start reads its notes for a minute or more | fast, but needs the network |
| Character | GLaDOS, weak in small talk | GLaDOS | not GLaDOS |

The 4B model with the handbook is a dependable helper for everyday Linux, C and C++ questions
and small code tasks on your own machine. For big changes across a project, hard bugs or
anything you can't check yourself, a large cloud model such as Claude Code is in a different
league. Check what the local models tell you.

**Other models.** Pass a different GGUF file and its hash to make, for example:

```bash
# better at C/C++, weaker at chatting (1.1 GB, Apache-2.0)
make chat MODEL_URL=https://huggingface.co/Qwen/Qwen2.5-Coder-1.5B-Instruct-GGUF/resolve/main/qwen2.5-coder-1.5b-instruct-q4_k_m.gguf \
          MODEL_SHA256=cc324af070c2ecbfd324a30884d2f951a7ff756aba85cb811a6ec436933bb046
```

This replaces `models/chatglad.gguf`, so delete that file first. You can also point
`APERTURE_MODEL` at any GGUF file. `CHATGLAD_DEBUG=1` shows llama.cpp's own messages.

`make install-chat` (add `BIG=1` for the big model) installs `chatglad`, the model and the
reference text under `PREFIX`. `make distclean` removes everything that was downloaded.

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
src/quipnet.c the micro neural network that decides when and what she says
src/mind.c    her journal and self-written rules, and how they evolve (src/lisp.c runs them)
tools/quipnet-train.c  trains it (make quipnet) and writes src/quipnet_weights.h
src/fetch.c   the built-in fetch (aperture --fetch)
src/chatglad.c  the optional local AI chat (make chat)
src/knowledge.h what chatglad is told before every conversation
src/reference.c cppreference, man page and notes lookups for chatglad
src/linuxdoc.c  the built-in Linux handbook (topics in data/linux-handbook.txt)
src/games.c     chess and battleship engines for playing against chatglad
src/refbuild.c  converts the offline cppreference HTML to text (make chat)
src/filetools.c the file tools chatglad's AI uses (read, list, search, write, edit, undo)
src/webtools.c  web search (FrogFind) and page reading through links, with offline detection
src/attach.c    keeps chatglad running in the background so the chatglad command can resume it
src/main.c    ncurses UI, pty, keyboard, event loop
```

The art is computed from shape functions over the unit square, supersampled
per character cell and mapped onto the ramp ` .,-:;/=+%$XH#M@`.

This is an unofficial fan project, not affiliated with or endorsed by Valve.
