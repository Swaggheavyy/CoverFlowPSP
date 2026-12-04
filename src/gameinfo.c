/* Cover Flow PSP - reading titles and IDs out of EBOOT.PBP, ISO and CSO files */
#include "gameinfo.h"
#include <zlib.h>
#include <malloc.h>

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return p[0] | p[1] << 8; }

static void sfo_parse(const u8 *b, int len, GameInfo *out)
{
    u32 kt, dt, n, i;
    if (len < 20 || memcmp(b, "\0PSF", 4) != 0)
        return;
    kt = rd32(b + 8);
    dt = rd32(b + 12);
    n = rd32(b + 16);
    for (i = 0; i < n && 20 + i * 16 + 16 <= (u32)len; i++) {
        const u8 *e = b + 20 + i * 16;
        const char *key = (const char *)b + kt + rd16(e);
        u32 dlen = rd32(e + 4), doff = rd32(e + 12);
        char *dst = NULL;
        int max = 0;
        if (kt + rd16(e) >= (u32)len || dt + doff + dlen > (u32)len)
            continue;
        if (!strcmp(key, "TITLE")) {
            dst = out->title;
            max = sizeof(out->title);
        } else if (!strcmp(key, "DISC_ID")) {
            dst = out->disc_id;
            max = sizeof(out->disc_id);
        } else if (!strcmp(key, "CATEGORY")) {
            dst = out->category;
            max = sizeof(out->category);
        }
        if (dst) {
            int k = dlen < (u32)max - 1 ? (int)dlen : max - 1;
            memcpy(dst, b + dt + doff, k);
            dst[k] = 0;
        }
    }
}

int file_magic(const char *path, u32 *magic)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    u8 b[4];
    int r;
    if (fd < 0)
        return -1;
    r = sceIoRead(fd, b, 4);
    sceIoClose(fd);
    if (r != 4)
        return -1;
    *magic = rd32(b);
    return 0;
}

int pbp_info(const char *path, GameInfo *out)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    u8 head[40];
    u8 *sfo;
    u32 a, b;
    memset(out, 0, sizeof(*out));
    if (fd < 0)
        return -1;
    if (sceIoRead(fd, head, 40) != 40 || memcmp(head, "\0PBP", 4) != 0) {
        sceIoClose(fd);
        return -2;
    }
    a = rd32(head + 8);
    b = rd32(head + 12);
    if (b <= a || b - a > 64 * 1024) {
        sceIoClose(fd);
        return -3;
    }
    sfo = malloc(b - a);
    sceIoLseek32(fd, a, PSP_SEEK_SET);
    sceIoRead(fd, sfo, b - a);
    sceIoClose(fd);
    sfo_parse(sfo, b - a, out);
    free(sfo);
    return 0;
}

/* ------------------------------------------------------------------ ISO / CSO */

typedef struct {
    SceUID fd;
    int cso;
    u32 block_size;
    int align;
    u32 nblocks;
    u32 *index;
    u8 *cbuf, *dbuf;
    int cached;
} Disc;

static int disc_open(Disc *d, const char *path)
{
    u8 h[24];
    memset(d, 0, sizeof(*d));
    d->cached = -1;
    d->fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (d->fd < 0)
        return -1;
    if (sceIoRead(d->fd, h, 24) != 24)
        return -1;
    if (!memcmp(h, "CISO", 4)) {
        u32 total_lo = rd32(h + 8), total_hi = rd32(h + 12);
        unsigned long long total = ((unsigned long long)total_hi << 32) | total_lo;
        d->cso = 1;
        d->block_size = rd32(h + 16);
        d->align = h[21];
        if (d->block_size == 0 || d->block_size > 0x10000)
            return -2;
        d->nblocks = (u32)((total + d->block_size - 1) / d->block_size);
        /* we only need the first few hundred blocks for the filesystem */
        {
            u32 want = d->nblocks + 1 < 16384 ? d->nblocks + 1 : 16384;   /* the first 32 MB */
            d->index = malloc(want * 4);
            sceIoLseek32(d->fd, 24, PSP_SEEK_SET);
            sceIoRead(d->fd, d->index, want * 4);
            if (d->nblocks + 1 > want)
                d->nblocks = want - 1;
        }
        d->cbuf = malloc(d->block_size + 1024);
        d->dbuf = malloc(d->block_size);
    }
    return 0;
}

static void disc_close(Disc *d)
{
    if (d->fd >= 0)
        sceIoClose(d->fd);
    free(d->index);
    free(d->cbuf);
    free(d->dbuf);
}

static int cso_block(Disc *d, u32 blk)
{
    u32 a, b, pos, end, len;
    if (blk == (u32)d->cached)
        return 0;
    if (blk >= d->nblocks)
        return -1;
    a = d->index[blk];
    b = d->index[blk + 1];
    pos = (a & 0x7FFFFFFF) << d->align;
    end = (b & 0x7FFFFFFF) << d->align;
    len = end - pos;
    if (len > d->block_size + 1024)
        len = d->block_size + 1024;
    sceIoLseek32(d->fd, pos, PSP_SEEK_SET);
    if (a & 0x80000000) {
        sceIoRead(d->fd, d->dbuf, d->block_size);
    } else {
        z_stream z;
        memset(&z, 0, sizeof(z));
        sceIoRead(d->fd, d->cbuf, len);
        if (inflateInit2(&z, -15) != Z_OK)
            return -1;
        z.next_in = d->cbuf;
        z.avail_in = len;
        z.next_out = d->dbuf;
        z.avail_out = d->block_size;
        inflate(&z, Z_FINISH);
        inflateEnd(&z);
    }
    d->cached = blk;
    return 0;
}

static int disc_read(Disc *d, u32 lba, u8 *out, u32 bytes)
{
    if (!d->cso) {
        sceIoLseek32(d->fd, lba * 2048, PSP_SEEK_SET);
        return sceIoRead(d->fd, out, bytes) == (int)bytes ? 0 : -1;
    } else {
        u32 pos = lba * 2048, done = 0;
        while (done < bytes) {
            u32 blk = (pos + done) / d->block_size, off = (pos + done) % d->block_size;
            u32 take = d->block_size - off;
            if (take > bytes - done)
                take = bytes - done;
            if (cso_block(d, blk) < 0)
                return -1;
            memcpy(out + done, d->dbuf + off, take);
            done += take;
        }
        return 0;
    }
}

/* finds NAME in a directory extent; returns lba/size */
static int iso_find(Disc *d, u32 dir_lba, u32 dir_size, const char *name, u32 *lba, u32 *size)
{
    u8 *buf;
    u32 i = 0, n = strlen(name);
    if (dir_size > 64 * 1024)
        dir_size = 64 * 1024;
    buf = malloc((dir_size + 2047) & ~2047);
    if (disc_read(d, dir_lba, buf, (dir_size + 2047) & ~2047) < 0) {
        free(buf);
        return -1;
    }
    while (i < dir_size) {
        u8 len = buf[i];
        if (len == 0) {
            i = (i / 2048 + 1) * 2048;
            continue;
        }
        if (buf[i + 32] >= n && !strncasecmp((char *)buf + i + 33, name, n) &&
            (buf[i + 32] == n || buf[i + 33 + n] == ';')) {
            *lba = rd32(buf + i + 2);
            *size = rd32(buf + i + 10);
            free(buf);
            return 0;
        }
        i += len;
    }
    free(buf);
    return -1;
}

int iso_info(const char *path, GameInfo *out)
{
    Disc d;
    u8 pvd[2048];
    u32 root_lba, root_size, lba, size, slba, ssize;
    memset(out, 0, sizeof(*out));
    if (disc_open(&d, path) < 0) {
        disc_close(&d);
        return -1;
    }
    if (disc_read(&d, 16, pvd, 2048) < 0 || memcmp(pvd + 1, "CD001", 5) != 0) {
        disc_close(&d);
        return -2;
    }
    root_lba = rd32(pvd + 156 + 2);
    root_size = rd32(pvd + 156 + 10);
    if (iso_find(&d, root_lba, root_size, "PSP_GAME", &lba, &size) < 0) {
        disc_close(&d);
        return -3;
    }
    if (iso_find(&d, lba, size, "SYSDIR", &slba, &ssize) == 0) {
        u32 a, b;
        out->has_eboot_old = iso_find(&d, slba, ssize, "EBOOT.OLD", &a, &b) == 0;
    }
    if (iso_find(&d, lba, size, "PARAM.SFO", &slba, &ssize) == 0 && ssize < 32 * 1024) {
        u8 *sfo = malloc((ssize + 2047) & ~2047);
        if (disc_read(&d, slba, sfo, (ssize + 2047) & ~2047) == 0)
            sfo_parse(sfo, ssize, out);
        free(sfo);
    }
    disc_close(&d);
    return 0;
}

/* ------------------------------------------------------------------ pictures */

int pbp_section(const char *path, int idx, u8 **out, int *len)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    u8 head[40];
    u32 a, b;
    *out = NULL;
    *len = 0;
    if (fd < 0)
        return -1;
    if (idx < 0 || idx > 6 || sceIoRead(fd, head, 40) != 40 || memcmp(head, "\0PBP", 4) != 0) {
        sceIoClose(fd);
        return -2;
    }
    a = rd32(head + 8 + idx * 4);
    b = rd32(head + 8 + (idx + 1) * 4);
    if (b <= a || b - a > (1 << 20)) {
        sceIoClose(fd);
        return -3;                       /* not there (or too big to be a picture) */
    }
    *out = malloc(b - a);
    if (!*out) {
        sceIoClose(fd);
        return -4;
    }
    sceIoLseek32(fd, a, PSP_SEEK_SET);
    *len = sceIoRead(fd, *out, b - a);
    sceIoClose(fd);
    if (*len != (int)(b - a)) {          /* a cut-short or damaged file */
        free(*out);
        *out = NULL;
        *len = 0;
        return -5;
    }
    return 0;
}

int iso_game_file(const char *path, const char *name, u8 **out, int *len)
{
    Disc d;
    u8 pvd[2048];
    u32 root_lba, root_size, lba, size, flba, fsize;
    int r = -1;
    *out = NULL;
    *len = 0;
    if (disc_open(&d, path) < 0) {
        disc_close(&d);
        return -1;
    }
    if (disc_read(&d, 16, pvd, 2048) == 0 && !memcmp(pvd + 1, "CD001", 5)) {
        root_lba = rd32(pvd + 156 + 2);
        root_size = rd32(pvd + 156 + 10);
        if (iso_find(&d, root_lba, root_size, "PSP_GAME", &lba, &size) == 0 &&
            iso_find(&d, lba, size, name, &flba, &fsize) == 0 && fsize > 0 && fsize < (1 << 20)) {
            u32 padded = (fsize + 2047) & ~2047;
            *out = malloc(padded);
            if (*out && disc_read(&d, flba, *out, padded) == 0) {
                *len = fsize;
                r = 0;
            } else {
                free(*out);
                *out = NULL;
            }
        }
    }
    disc_close(&d);
    return r;
}
