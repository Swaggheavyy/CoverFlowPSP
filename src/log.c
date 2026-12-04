/* Cover Flow PSP - log.txt next to the EBOOT (overwritten each start) */
#include "common.h"
#include <stdarg.h>

static SceUID g_log = -1;

void log_open(void)
{
    char path[300];
    snprintf(path, sizeof(path), "%s/log.txt", g_app_dir);
    g_log = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    log_printf("%s %s", APP_NAME, APP_VERSION);
}

void log_printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    int n;
    if (g_log < 0)
        return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if (n > (int)sizeof(buf) - 2)
        n = sizeof(buf) - 2;
    buf[n++] = '\n';
    sceIoWrite(g_log, buf, n);
}
