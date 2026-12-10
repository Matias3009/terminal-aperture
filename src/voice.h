/* voice.h - GLaDOS reads her replies aloud (optional: make voice).
 *
 * Text goes to Piper (a fast neural text-to-speech program), its raw audio
 * through a small filter written here (a metallic resonance, a synthetic
 * chorus and a slightly higher pitch: "AI", not anyone's real voice), and then
 * to whichever player exists: pw-play (PipeWire), paplay (PulseAudio) or aplay
 * (ALSA). Code, commands and paths are not read aloud. */
#ifndef APERTURE_VOICE_H
#define APERTURE_VOICE_H

#include <stddef.h>

/* find Piper and a voice: next to the model (dir/piper/piper, dir/voice.onnx),
 * $APERTURE_VOICE (a .onnx file, or 0 to turn the voice off), piper in PATH.
 * Returns 1 when the voice can be used; why it can't goes in why. */
int voice_open(const char *model_dir, char *why, size_t why_cap);
int voice_text_console(void);       /* a Linux tty without a desktop: the voice stays off */

int voice_available(void);
void voice_enable(int on);
int voice_enabled(void);
void voice_set_fx(int level);       /* 0 plain .. 3 strong; default 3 */
int voice_fx(void);
const char *voice_describe(void);   /* "en_US-kristin-medium through pw-play" */

/* a reply starts (stops what she was still saying), streams, ends */
void voice_begin(void);
void voice_feed(const char *text, size_t n);
void voice_end(void);
void voice_stop(void);              /* Ctrl+C, /voice off, exit */
void voice_poll(void);              /* clean up after speech that has ended (call now and then) */

/* speak text with the filter; to a WAV file when wav is not NULL. 0 on success */
int voice_say(const char *text, const char *wav);

/* the audio filter process: chatglad --voice-filter RATE FX PLAYER [WAV] */
int voice_filter_main(int argc, char **argv);

#endif
