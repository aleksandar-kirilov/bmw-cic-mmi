/* volbar -p LOG OUT: what the iPhone sent, from CarPlay's own log (the rest names the phone, and is far too long for the
 * CIC's grep: it was still at it when the stick was pulled). Only the log's end, and only for so long. */
#ifndef VB_IPHONE_H
#define VB_IPHONE_H
#include "plat.h"
#define PHONE_LAST 0x2000000                   /* bytes */
#define PHONE_MS 20000
#define PHONE_LINE 1000                        /* the rest of a longer line is left out */

static int iphone_wants(const char *s)
{
    static const char *const what[] = {" command type=", "phone command", "event rx request", "key not handled"};
    u32 i;
    if (has(s, "event tx")) return 0;
    for (i = 0; i < sizeof what / sizeof what[0]; ++i) if (has(s, what[i])) return 1;
    return 0;
}
static int iphone_lines(const char *from, const char *to)
{
    static char in[32768], s[PHONE_LINE + 2], b[100];
    int f = open(from, O_RD), out, got, i, n = 0;
    u32 t = now_ms(), lines = 0, kept = 0, k;
    long size;
    if (f < 0) return 1;
    if ((out = open(to, O_WR | O_CREATE | O_TRUNCATE, 0644)) < 0) { close(f); return 1; }
    size = lseek(f, 0, 2);
    lseek(f, size > PHONE_LAST ? size - PHONE_LAST : 0, 0);
    while (now_ms() - t < PHONE_MS && (got = read(f, in, sizeof in)) > 0)
        for (i = 0; i < got; ++i) {
            if (in[i] != '\n') { if (n < PHONE_LINE && in[i]) s[n++] = in[i]; continue; }
            s[n] = 0;
            ++lines;
            if (iphone_wants(s)) { s[n] = '\n'; write(out, s, (u32)n + 1); ++kept; }
            n = 0;
        }
    k = put_s(b, 0, "log bytes "); k = put_u(b, k, (u32)size);
    k = put_s(b, k, " lines "); k = put_u(b, k, lines);
    k = put_s(b, k, " kept "); k = put_u(b, k, kept);
    k = put_s(b, k, " ms "); k = put_u(b, k, now_ms() - t);
    b[k++] = '\n';
    write(out, b, k);
    fsync(out);
    close(out); close(f);
    return 0;
}
#endif
