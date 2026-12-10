#!/bin/sh
# make PROFILE=N: show everything that is going to be built, downloaded or installed,
# and go on only after the user answers y.
#   scripts/profile.sh build|install N VOICE PREFIX GPU
# YES=1 answers for them (scripts, CI). Exit status: 0 go ahead, 1 they said no, 2 cannot ask.

what=$1 n=$2 voice=${3:-kristin} prefix=${4:-/usr/local} gpu=${5:-0}
total=0

case "$n" in
0|1|2|3|4|5) ;;
*) echo "make PROFILE=N takes N from 0 to 5"; exit 2 ;;
esac

# item FILE MB TEXT: a download, unless the file is already here
item() {
    if [ -e "$1" ]; then
        printf '  %-16s %s\n' "already here" "$3"
    else
        printf '  %-16s %s\n' "download $(size "$2")" "$3"
        total=$((total + $2))
    fi
}
size() { if [ "$1" -ge 1024 ]; then echo "$(($1 / 1024)).$(($1 % 1024 * 10 / 1024)) GB"; else echo "$1 MB"; fi; }
step() { printf '  %-16s %s\n' "$1" "$2"; }

small="models/chatglad.gguf" big="models/chatglad-big.gguf"
names="0 the aperture terminal only
1 the terminal, with her voice reading her remarks (^] s)
2 the terminal, her voice, and chatglad with the small model and the C/C++ reference
3 the terminal, her voice, and chatglad with the 4B model and the C/C++ reference
4 the terminal, her voice, chatglad with the 4B model, the C/C++ reference and the code core
5 everything: both talk models, the C/C++ reference, her voice and the code core"
title=$(printf '%s\n' "$names" | sed -n "s/^$n //p")

if [ "$what" = install ]; then
    echo "make install PROFILE=$n ($title) will copy into $prefix:"
    step "copy" "$prefix/bin/aperture"
    [ "$n" -ge 1 ] && step "copy" "$prefix/share/aperture/piper and voice.onnx (her voice, $voice)"
    if [ "$n" -ge 2 ]; then
        step "copy" "$prefix/bin/chatglad"
        case "$n" in
        2) m="$small" ;;
        3) m="$big" ;;
        4) m="$big models/chatglad-coder.gguf models/chatglad-draft.gguf" ;;
        5) m="$small $big models/chatglad-coder.gguf models/chatglad-draft.gguf" ;;
        esac
        m="$m models/reference.txt"
        for f in $m; do
            if [ -e "$f" ]; then mb=$(($(wc -c < "$f") / 1048576)); step "copy $(size $mb)" "$prefix/share/aperture/${f#models/}"
            else step "build first" "$prefix/share/aperture/${f#models/} (it is downloaded first)"; fi
        done
    fi
else
    echo "make PROFILE=$n will build $title:"
    step "compile" "aperture, the terminal (needs ncursesw)"
    if [ "$n" -ge 1 ]; then
        item models/piper/piper 25 "Piper, the speech engine (MIT)"
        item "models/voice-$voice.onnx" 61 "the $voice voice (public domain), with the GLaDOS filter at level 3 (strong)"
    fi
    if [ "$n" -ge 2 ]; then
        item third_party/llama.cpp/CMakeLists.txt 41 "llama.cpp b13122 source (git clone)"
        if [ "$gpu" != 0 ] && [ "$gpu" != cpu ]; then step "compile" "llama.cpp with GPU=$gpu support (several minutes)"
        else step "compile" "llama.cpp for the CPU (several minutes the first time)"; fi
        step "compile" "chatglad, the local AI"
        case "$n" in
        2) item "$small" 1066 "Qwen2.5 1.5B Instruct, the talk model (Apache-2.0)" ;;
        3|4) item "$big" 2382 "Qwen3 4B Instruct 2507, the talk model (Apache-2.0)" ;;
        5) item "$small" 1066 "Qwen2.5 1.5B Instruct, the small talk model (chatglad --small)"
           item "$big" 2382 "Qwen3 4B Instruct 2507, the talk model" ;;
        esac
        item models/reference.txt 6 "cppreference offline archive, turned into 17 MB of text (CC-BY-SA)"
    fi
    if [ "$n" -ge 4 ]; then
        item models/chatglad-coder.gguf 4466 "Qwen2.5 Coder 7B Instruct, the code core (Apache-2.0)"
        item models/chatglad-draft.gguf 644 "Qwen2.5 Coder 0.5B, its fast helper (Apache-2.0)"
    fi
    echo
    if [ "$total" -gt 0 ]; then echo "  downloads: $(size $total) in all, each checked against its SHA-256"
    else echo "  nothing to download"; fi
    case "$n" in
    1) echo "  no AI: her usual remarks, read aloud when you turn the voice on with ^] s (or aperture -V)" ;;
    2) echo "  memory while chatting: about 2 GB" ;;
    3) echo "  memory while chatting: about 3.5 GB" ;;
    4|5) echo "  memory while chatting: about 3.5 GB, up to 6.2 GB on the code core with its helper and voice"
       echo "  memory limit (APERTURE_MAX_RAM): ${MAX_RAM_SHOWN:-6656} MB, room for all of it at once" ;;
    esac
fi
echo

if [ "$YES" = 1 ] || [ "$YES" = y ] || [ "$YES" = yes ]; then echo "(YES=1: going ahead)"; exit 0; fi
if ! (: </dev/tty) 2>/dev/null; then          # in a subshell: sh would exit on a failed exec
    echo "No terminal to ask on: run it again with YES=1 to go ahead without asking."
    exit 2
fi
printf 'Go ahead? [y/N] '
read -r answer </dev/tty
case "$answer" in
y|Y|yes|Yes|YES) exit 0 ;;
*) echo "Nothing was done."; exit 1 ;;
esac
