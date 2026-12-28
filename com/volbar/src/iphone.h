/* volbar -p LOG OUT: what the iPhone sent, from CarPlay's own log (the rest names the phone, and is far too long for the
 * CIC's grep: it was still at it when the stick was pulled). Only the log's end, and only for so long. */
#ifndef VB_IPHONE_H
#define VB_IPHONE_H
#include "plat.h"
#define PHONE_LAST 0x2000000                   /* bytes */
#ifndef PHONE_MS
#define PHONE_MS 60000
#endif
#define PHONE_BLOCK 262144
#define PHONE_ROOM 524288
#define PHONE_LINE 1000                        /* the rest of a longer line is left out */

static int iphone_wants(const char *s)
{
    static const char *const what[] = {" command type=", "phone command", "event rx request", "key not handled"};
    u32 i;
    if (has(s, "event tx")) return 0;
    for (i = 0; i < sizeof what / sizeof what[0]; ++i) if (has(s, what[i])) return 1;
    return 0;
}
/* The newest part first: what there is no time or room for is the oldest. The file is in the log's order all the same. */
static int iphone_lines(const char *from, const char *to)
{
    static char in[PHONE_BLOCK + 1], out[PHONE_ROOM], b[160];
    int f = open(from, O_RD), g;
    u32 t = now_ms(), lines = 0, kept = 0, k, at = PHONE_ROOM;
    long size, end, first;
    struct vb_time clock;
    if (f < 0) return 1;
    size = end = lseek(f, 0, 2);
    first = size > PHONE_LAST ? size - PHONE_LAST : 0;
    while (end > first && (end == size || now_ms() - t < PHONE_MS)) { /* the newest block in any case */
        long start = end - first > PHONE_BLOCK ? end - PHONE_BLOCK : first;
        int n = 0, got, stop, i;
        lseek(f, start, 0);
        while (n < end - start && (got = read(f, in + n, (u32)(end - start - n))) > 0) n += got;
        if (n < end - start) break;
        stop = n;                              /* lines from the last one up; the first may have begun in the block before */
        for (i = n; i > 0; ) {
            char *line;
            u32 len;
            --i;
            if (i && in[i - 1] != '\n') continue;
            if (!i && start > first) break;
            line = in + i;
            len = (u32)(stop - i);
            stop = i;
            if (len && line[len - 1] == '\n') --len;
            if (len > PHONE_LINE) len = PHONE_LINE;
            line[len] = 0;
            ++lines;
            if (!iphone_wants(line)) continue;
            if (at < len + 1) goto full;
            out[--at] = '\n';
            for (k = len; k; ) { --k; out[--at] = line[k] ? line[k] : ' '; }
            ++kept;
        }
        end = stop == n ? start : start + stop;  /* a block without an end of a line: left out */
    }
full:
    close(f);
    if ((g = open(to, O_WR | O_CREATE | O_TRUNCATE, 0644)) < 0) return 1;
    write(g, out + at, PHONE_ROOM - at);
    clock_gettime(0, &clock);
    k = put_s(b, 0, "log bytes "); k = put_u(b, k, (u32)size);
    k = put_s(b, k, " read "); k = put_u(b, k, (u32)(size - end));
    k = put_s(b, k, " lines "); k = put_u(b, k, lines);
    k = put_s(b, k, " kept "); k = put_u(b, k, kept);
    k = put_s(b, k, " ms "); k = put_u(b, k, now_ms() - t);
    k = put_s(b, k, " up "); k = put_u(b, k, now_ms() / 1000);
    k = put_s(b, k, " clock "); k = put_u(b, k, (u32)clock.sec);
    b[k++] = '\n';
    write(g, b, k);
    fsync(g);
    close(g);
    return 0;
}
#endif
