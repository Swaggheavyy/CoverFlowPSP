/* Cover Flow PSP - UI sounds and background music.
 * One hardware channel: a mixer thread adds the music (decoded ahead into a ring by a
 * second thread, with minimp3) and up to 8 sound effects. */
#include "audio.h"
#include <pspaudio.h>
#include <malloc.h>
#include <ctype.h>

#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"

#define FRAMES   1024                 /* per hardware buffer: 23 ms */
#define RING     (1 << 15)            /* music frames buffered ahead: 0.74 s */
#define NVOICES  8
#define MAX_TRACKS 48

const char *sfx_style_names[NUM_SFX_STYLES] = {"Off", "XMB", "Alien", "Computer", "Aero", "Imperial", "Arcade"};
static const char *sfx_style_files[NUM_SFX_STYLES] = {NULL, "xmb", "alien", "computer", "aero", "imperial", "arcade"};

static int g_ch = -1;
static volatile int g_run;
static SceUID g_audio_th = -1, g_dec_th = -1;
static short __attribute__((aligned(64))) g_out[2][FRAMES * 2];

/* ---- effects */
typedef struct {
    const short *data;
    volatile int len, pos;
} Voice;
static Voice g_voice[NVOICES];
static short *g_bank_mem;
static const short *g_bank[SND_COUNT];
static int g_bank_len[SND_COUNT];
static volatile int g_bank_ready;
static volatile int g_sfx_vol = 7;
static int g_next_voice;

/* ---- music */
static short __attribute__((aligned(64))) g_ring[RING * 2];
static volatile unsigned g_rd, g_wr;
static volatile int g_flush;
static char g_track_path[MAX_TRACKS][160];
static char g_track_name[MAX_TRACKS][48];
static int g_ntracks;
static volatile int g_choice;           /* 0 off, 1 shuffle, 2+i fixed */
static volatile int g_gen;              /* bumped to make the decoder change track */
static volatile int g_cur = -1;
static volatile int g_music_vol = 5;
static volatile float g_duck = 1.0f;

/* ---- test recording */
static SceUID g_rec_fd = -1;
static int g_rec_left;

/* ------------------------------------------------------------------ mixer */

static int audio_thread(SceSize args, void *argp)
{
    int b = 0;
    float mv = 0;
    (void)args;
    (void)argp;
    while (g_run) {
        short *out = g_out[b];
        float vol = g_music_vol / 10.0f;
        float target = (g_choice ? vol * vol : 0.0f) * g_duck;
        int sv = g_sfx_vol * g_sfx_vol * 256 / 100;
        int i, v;
        if (g_flush) {
            g_rd = g_wr;
            g_flush = 0;
        }
        for (i = 0; i < FRAMES; i++) {
            int l = 0, r = 0;
            if (g_wr != g_rd) {
                unsigned k = g_rd & (RING - 1);
                mv += (target - mv) * 0.0002f;
                l = (int)(g_ring[k * 2] * mv);
                r = (int)(g_ring[k * 2 + 1] * mv);
                g_rd++;
            }
            if (g_bank_ready)
                for (v = 0; v < NVOICES; v++) {
                    Voice *vc = &g_voice[v];
                    if (vc->pos < vc->len) {
                        int s = (vc->data[vc->pos++] * sv) >> 8;
                        l += s;
                        r += s;
                    }
                }
            out[i * 2] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
            out[i * 2 + 1] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        }
        if (!g_bank_ready)
            for (v = 0; v < NVOICES; v++)
                g_voice[v].len = 0;
        if (g_rec_fd >= 0) {
            sceIoWrite(g_rec_fd, out, sizeof(g_out[0]));
            if (--g_rec_left <= 0) {
                sceIoClose(g_rec_fd);
                g_rec_fd = -1;
            }
        }
        sceAudioOutputBlocking(g_ch, PSP_AUDIO_VOLUME_MAX, out);
        b ^= 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ effects */

void sfx_set_volume(int v) { g_sfx_vol = v < 0 ? 0 : v > 10 ? 10 : v; }

void sfx_set_style(int style)
{
    char path[300];
    SceUID fd;
    unsigned char h[8];
    u32 lens[SND_COUNT];
    int total = 0, i;
    short *mem = NULL;
    g_bank_ready = 0;
    sceKernelDelayThread(60000);            /* let the mixer finish with the old sounds */
    free(g_bank_mem);
    g_bank_mem = NULL;
    if (style <= 0 || style >= NUM_SFX_STYLES)
        return;
    snprintf(path, sizeof(path), "%s/data/sounds/%s.snd", g_app_dir, sfx_style_files[style]);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        log_printf("sounds missing: %s", path);
        return;
    }
    sceIoRead(fd, h, 8);
    if (memcmp(h, "CFSN", 4) != 0 || (h[4] | h[5] << 8) != SND_COUNT) {
        sceIoClose(fd);
        return;
    }
    sceIoRead(fd, lens, sizeof(lens));
    for (i = 0; i < SND_COUNT; i++)
        total += lens[i];
    mem = malloc(total * 2);
    if (!mem) {
        sceIoClose(fd);
        return;
    }
    sceIoRead(fd, mem, total * 2);
    sceIoClose(fd);
    total = 0;
    for (i = 0; i < SND_COUNT; i++) {
        g_bank[i] = mem + total;
        g_bank_len[i] = lens[i];
        total += lens[i];
    }
    g_bank_mem = mem;
    g_bank_ready = 1;
}

void sfx_play(int id)
{
    Voice *v;
    int i;
    if (!g_bank_ready || id < 0 || id >= SND_COUNT || g_ch < 0)
        return;
    /* a free voice, or the oldest */
    for (i = 0; i < NVOICES; i++)
        if (g_voice[i].pos >= g_voice[i].len)
            break;
    if (i == NVOICES) {
        i = g_next_voice;
        g_next_voice = (g_next_voice + 1) % NVOICES;
    }
    v = &g_voice[i];
    v->len = 0;                              /* the mixer skips it while we rewrite it */
    v->pos = 0;
    v->data = g_bank[id];
    v->len = g_bank_len[id];
}

/* ------------------------------------------------------------------ music */

static void push_frames(const short *pcm, int frames, int channels, int hz, float *gain, float gain_step)
{
    /* resample to 44.1 kHz if needed (linear, inside the frame) */
    float step = hz / 44100.0f, src = 0;
    while (src < frames) {
        int s0 = (int)src, s1 = s0 + 1 < frames ? s0 + 1 : s0;
        float f = src - s0;
        float l = pcm[s0 * channels] * (1 - f) + pcm[s1 * channels] * f;
        float r = channels > 1 ? pcm[s0 * channels + 1] * (1 - f) + pcm[s1 * channels + 1] * f : l;
        unsigned k;
        while (RING - (g_wr - g_rd) < 4 && g_run && !g_flush)
            sceKernelDelayThread(4000);
        k = g_wr & (RING - 1);
        g_ring[k * 2] = (short)(l * *gain);
        g_ring[k * 2 + 1] = (short)(r * *gain);
        g_wr++;
        if (*gain < 1.0f) {
            *gain += gain_step;
            if (*gain > 1.0f)
                *gain = 1.0f;
        }
        src += step;
    }
}

static int pick_track(void)
{
    int c = g_choice;
    if (!g_ntracks)
        return -1;
    if (c >= 2)
        return (c - 2) % g_ntracks;
    if (g_ntracks == 1)
        return 0;
    {
        int t;
        do
            t = rand() % g_ntracks;
        while (t == g_cur);
        return t;
    }
}

static int decoder_thread(SceSize args, void *argp)
{
    static mp3dec_t dec;
    static unsigned char in[16384];
    static short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    SceUID fd = -1;
    int inlen = 0, eof = 0, gen = -1, fails = 0;
    float gain = 1;
    (void)args;
    (void)argp;
    while (g_run) {
        mp3dec_frame_info_t info;
        int samples;
        if (gen != g_gen) {
            gen = g_gen;
            if (fd >= 0)
                sceIoClose(fd);
            fd = -1;
            g_flush = 1;
            g_cur = g_choice ? pick_track() : -1;
            fails = 0;
        }
        if (!g_choice || g_cur < 0) {
            sceKernelDelayThread(20000);
            continue;
        }
        if (fd < 0) {
            fd = sceIoOpen(g_track_path[g_cur], PSP_O_RDONLY, 0);
            if (fd < 0) {
                log_printf("music: can't open %s", g_track_path[g_cur]);
                if (++fails > g_ntracks) {
                    sceKernelDelayThread(500000);
                    continue;
                }
                g_cur = (g_cur + 1) % g_ntracks;
                continue;
            }
            mp3dec_init(&dec);
            inlen = 0;
            eof = 0;
            gain = 0;
            log_printf("music: playing %s", g_track_name[g_cur]);
        }
        if (RING - (g_wr - g_rd) < 2400) {
            sceKernelDelayThread(6000);
            continue;
        }
        if (!eof && inlen < (int)sizeof(in) / 2) {
            int n = sceIoRead(fd, in + inlen, sizeof(in) - inlen);
            if (n <= 0)
                eof = 1;
            else
                inlen += n;
        }
        samples = mp3dec_decode_frame(&dec, in, inlen, pcm, &info);
        if (info.frame_bytes > 0) {
            memmove(in, in + info.frame_bytes, inlen - info.frame_bytes);
            inlen -= info.frame_bytes;
        }
        if (samples > 0 && info.hz > 0)
            push_frames(pcm, samples, info.channels, info.hz, &gain, 1.0f / (44100 * 1.5f));
        if (info.frame_bytes == 0 && eof) {
            /* end of the song: the next one (shuffle), or the same again */
            sceIoClose(fd);
            fd = -1;
            if (g_choice == 1)
                g_cur = pick_track();
            fails = 0;
        }
    }
    if (fd >= 0)
        sceIoClose(fd);
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }

int music_scan(void)
{
    char dir[300];
    SceUID d;
    SceIoDirent ent;
    int i;
    g_ntracks = 0;
    snprintf(dir, sizeof(dir), "%s/data/music", g_app_dir);
    d = sceIoDopen(dir);
    if (d < 0)
        return 0;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0 && g_ntracks < MAX_TRACKS) {
        const char *x = strrchr(ent.d_name, '.');
        if (!FIO_S_ISDIR(ent.d_stat.st_mode) && x && !strcasecmp(x, ".mp3"))
            snprintf(g_track_path[g_ntracks++], sizeof(g_track_path[0]), "%s/%s", dir, ent.d_name);
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
    qsort(g_track_path, g_ntracks, sizeof(g_track_path[0]), cmp_str);
    for (i = 0; i < g_ntracks; i++) {
        const char *n = strrchr(g_track_path[i], '/') + 1, *dot = strrchr(n, '.');
        int len;
        while (isdigit((u8)*n))                 /* "01 Aqua.mp3" -> "Aqua" */
            n++;
        while (*n == ' ' || *n == '-' || *n == '_')
            n++;
        if (!*n || n >= dot)
            n = strrchr(g_track_path[i], '/') + 1;
        len = dot - n;
        if (len > (int)sizeof(g_track_name[0]) - 1)
            len = sizeof(g_track_name[0]) - 1;
        memcpy(g_track_name[i], n, len);
        g_track_name[i][len] = 0;
    }
    log_printf("music: %d tracks", g_ntracks);
    return g_ntracks;
}

int music_count(void) { return g_ntracks; }
const char *music_name(int i) { return i >= 0 && i < g_ntracks ? g_track_name[i] : ""; }

const char *music_now_playing(void)
{
    int c = g_cur;
    return g_choice && c >= 0 && c < g_ntracks ? g_track_name[c] : NULL;
}

void music_select(int choice)
{
    if (choice > 1 + g_ntracks)
        choice = 1;
    g_choice = choice;
    g_gen++;
    /* the decoder needs the extra speed; the menu alone is fine at the default clock */
    if (choice)
        scePowerSetClockFrequency(333, 333, 166);
    else
        scePowerSetClockFrequency(222, 222, 111);
}

void music_next(void)
{
    if (g_choice == 1)
        g_gen++;
}

void music_set_volume(int v) { g_music_vol = v < 0 ? 0 : v > 10 ? 10 : v; }
void music_duck(float level) { g_duck = clampf(level, 0, 1); }

/* ------------------------------------------------------------------ setup */

void audio_init(void)
{
    g_ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, FRAMES, PSP_AUDIO_FORMAT_STEREO);
    if (g_ch < 0) {
        log_printf("audio: no channel (%08X)", g_ch);
        return;
    }
    g_run = 1;
    g_audio_th = sceKernelCreateThread("mixer", audio_thread, 0x12, 0x4000, PSP_THREAD_ATTR_USER, NULL);
    g_dec_th = sceKernelCreateThread("mp3", decoder_thread, 0x18, 0x10000, PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU, NULL);
    if (g_audio_th >= 0)
        sceKernelStartThread(g_audio_th, 0, NULL);
    if (g_dec_th >= 0)
        sceKernelStartThread(g_dec_th, 0, NULL);
}

void audio_shutdown(void)
{
    if (g_ch < 0)
        return;
    g_run = 0;
    if (g_audio_th >= 0)
        sceKernelWaitThreadEnd(g_audio_th, NULL);
    if (g_dec_th >= 0)
        sceKernelWaitThreadEnd(g_dec_th, NULL);
    sceAudioChRelease(g_ch);
    g_ch = -1;
}

void audio_record(const char *path, int seconds)
{
    unsigned char h[44];
    int bytes = seconds * 44100 / FRAMES * FRAMES * 4, rate = 44100, brate = 44100 * 4;
    SceUID fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0)
        return;
    memset(h, 0, sizeof(h));
    memcpy(h, "RIFF", 4);
    *(int *)(h + 4) = 36 + bytes;
    memcpy(h + 8, "WAVEfmt ", 8);
    h[16] = 16;
    h[20] = 1;
    h[22] = 2;
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &brate, 4);
    h[32] = 4;
    h[34] = 16;
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &bytes, 4);
    sceIoWrite(fd, h, 44);
    g_rec_left = bytes / (FRAMES * 4);
    g_rec_fd = fd;
}
