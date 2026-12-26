/* start.S under qemu: argc, argv, environment and the auxiliary vector reach libc's setup and main. Exit code 42 = right. */
static int ok, fp;
void __set_fpscr(unsigned v) { fp = v == 0xC0000; }
void exit(int c) { register int r3 __asm__("r3") = 1; register int r4 __asm__("r4") = c; __asm__ volatile("trapa #0x11" : : "r"(r3), "r"(r4)); for (;;) ; }
void _init_libc(int c, char **v, char **e, unsigned *aux, void *f)
{
    char **p = e;
    (void)f;
    while (*p) ++p;
    ok = c == 3 && v[2][0] == 'b' && !v[3] && e == v + 4 && e[0] && (void *)(p + 1) == (void *)aux && aux[0] && aux[0] < 64;
}
int main(int c, char **v, char **e) { return ok && fp && c == 3 && v[1][0] == 'a' && e == v + 4 ? 42 : 1; }
