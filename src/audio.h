#ifndef AUDIO_H
#define AUDIO_H

#include "common.h"

/* UI sounds, in the order of the .snd banks (tools/gen_sfx.py) */
enum { SND_MOVE, SND_TAB, SND_OPEN, SND_CLOSE, SND_CHANGE, SND_CONFIRM, SND_COUNT };

#define NUM_SFX_STYLES 7          /* 0 = off */
extern const char *sfx_style_names[NUM_SFX_STYLES];

void audio_init(void);
void audio_shutdown(void);

void sfx_set_style(int style);    /* loads data/sounds/<style>.snd; 0 = no sounds */
void sfx_set_volume(int v);       /* 0..10 */
void sfx_play(int id);

/* music: every .mp3 in data/music (the built-in stations and your own) */
int  music_scan(void);
int  music_count(void);
const char *music_name(int i);    /* "Aqua", or the file name without .mp3 */
void music_select(int choice);    /* 0 off, 1 shuffle all, 2 + i: always track i */
void music_set_volume(int v);     /* 0..10 */
void music_duck(float level);     /* 0..1 multiplier, eased (fades out on launch) */
const char *music_now_playing(void);
void music_next(void);

/* tests: record what is played to a WAV for this many seconds */
void audio_record(const char *path, int seconds);

#endif
