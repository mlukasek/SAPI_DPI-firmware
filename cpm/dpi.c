/* DPI.COM - files on the SD card of the DPI-1L and DPI-1 from CP/M on SAPI-1 (Repository API on B0h/B1h, docs/unicard.md)
 *
 *   DPI INFO                       card, version, current directory, free space; the version of DPI.COM
 *   DPI DIR [path]                 list a directory (FILELIST)
 *   DPI CD path    DPI PWD         change / show the current directory on the SD card
 *   DPI GET sdfile [cpmfile]       SD card -> CP/M (the CP/M name: ASCII 8.3 made from the SD name)
 *   DPI PUT cpmfile [sdfile]       CP/M -> SD card (whole 128-byte records, as CP/M keeps the file)
 *   DPI DEL sdfile   DPI REN old new   DPI MD dir
 *   DPI SDCARD [PC|SAPI]           where the SD card is; to the PC as a USB disk; back for SAPI (SDCARD B0h)
 *
 * Names on the SD card come and go in KOI-8cs2 (the SAPI character set); CP/M names must be 7-bit, so GET turns
 * Czech letters into plain ones. The CCP makes the command line upper case; the SD card does not care.
 *
 * Build: z88dk (E:\SAPI_GIT\Tools\z88dk):  zcc +cpm -O2 -o dpi.com dpi.c   (see cpm/README.md)
 * Port I/O uses inp()/outp() with a 16-bit port, so B = 0 as on the bench (docs/pracoviste.md).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* The version of DPI.COM: the firmware it came with. "+" = after that release, not released yet. A release sets it
 * with DPI_VERSION (firmware/CMakeLists.txt) and common/repo.h; tools/release.py checks it is in the .COM. */
#define DPI_COM_VERSION "0.5.3+"

#define CMDP 0x00B0                     /* command (OUT) / status (IN) */
#define DATP 0x00B1                     /* data */

#define ST_PARAMRQ 0x01
#define ST_DOUTRQ  0x02
#define ST_DIR     0x04
#define ST_EOF     0x20
#define ST_ERROR   0x80

static unsigned char st[4];
static unsigned char buf[256];

static void cmd(unsigned char c)   { outp(CMDP, c); }
static void put(unsigned char d)   { outp(DATP, d); }
static unsigned char get(void)     { return inp(DATP); }

/* GET and PUT move the data in blocks: INIR / OTIR on the data port, n_io bytes (1-255, 0 = 256) at the buffer in
   HL. Byte by byte with fputc / fgetc it was ~4000 T per byte, ~1 KB/s (2026-10-25); the DPI gives >30 KB/s. */
unsigned char n_io;

static void in_block(unsigned char *p) __z88dk_fastcall __naked
{
#asm
    ld a,(_n_io)
    ld b,a
    ld c,0B1h
    inir
    ret
#endasm
}

static void out_block(unsigned char *p) __z88dk_fastcall __naked
{
#asm
    ld a,(_n_io)
    ld b,a
    ld c,0B1h
    otir
    ret
#endasm
}

/* the 4 status bytes, from the first one (STSR) */
static void status(void)
{
    unsigned char i;
    cmd(0x03);
    for (i = 0; i < 4; i++) st[i] = inp(CMDP);
}

/* a string parameter ended by 00 */
static void puts_param(const char *s)
{
    while (*s) put((unsigned char)*s++);
    put(0);
}

/* error texts: the repository error (status byte 2) and, for 6, the FatFs result (byte 3) */
static const char *const repo_err[] = {
    "error", "not implemented", "bad parameter", "too long", "no file open", "busy", "SD card error", "cloud error"
};
static const char *const fatfs_err[] = {
    "ok", "disk error", "internal error", "SD card not ready", "file not found", "path not found",
    "invalid or ambiguous name", "access denied (read only, full, or not empty)", "already exists",
    "invalid object", "write protected", "invalid drive",
    "the SD card is on the PC (DPI SDCARD SAPI)", "no FAT file system", "format aborted", "timeout",
    "file in use", "out of memory", "too many open files", "invalid parameter"
};

static int failed(const char *what)
{
    status();
    if (st[0] & ST_ERROR) {
        if (st[2] == 6 && st[3] < sizeof(fatfs_err) / sizeof(fatfs_err[0]))
            printf("%s: %s (FatFs %u)\n", what, fatfs_err[st[3]], st[3]);
        else if (st[2] < sizeof(repo_err) / sizeof(repo_err[0]))
            printf("%s: %s (error %u)\n", what, repo_err[st[2]], st[2]);
        else
            printf("%s: error %u\n", what, st[2]);
        return 1;
    }
    return 0;
}

/* output of a command (status byte 2 = length) into buf */
static unsigned int output(void)
{
    unsigned int i, n;
    status();
    if (!(st[0] & ST_DOUTRQ) || (st[0] & ST_ERROR)) return 0;
    n = st[2];
    for (i = 0; i < n; i++) buf[i] = get();
    return n;
}

static unsigned long dword(const unsigned char *b)
{
    return b[0] | ((unsigned int)b[1] << 8) | ((unsigned long)b[2] << 16) | ((unsigned long)b[3] << 24);
}

/* text output ends with 0Dh */
static void print_text(unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n && buf[i] != 0x0D; i++) putchar(buf[i]);
}

static int found(void)
{
    cmd(0x06);                          /* REVD: status 02 06 04, then 4 bytes, 3rd = 'D' for the DPI */
    if (output() != 4 || st[1] != 0x06) {
        printf("No DPI card on port %02Xh (REVD gave %02X %02X %02X)\n", CMDP, st[0], st[1], st[2]);
        return 0;
    }
    return 1;
}

static void do_info(void)
{
    unsigned int n;
    cmd(0x05);                          /* REV */
    n = output();
    printf("Card:      ");
    print_text(n);
    cmd(0x06);
    output();
    printf("  (REVD %u.%u '%c', board %02X)\n", buf[0], buf[1], buf[2], buf[3]);
    cmd(0x22);                          /* GETCWD */
    n = output();
    printf("Directory: ");
    print_text(n);
    cmd(0x20);                          /* GETFREE: total and free sectors */
    if (output() == 8) {
        printf("\nSD card:   %lu MB free of %lu MB\n", dword(buf + 4) / 2048, dword(buf) / 2048);
    } else {
        printf("\n");
    }
    cmd(0xB1);                          /* WIFIINFO (DPI extension, firmware after 0.5.3): an older one has none */
    if (output() >= 7) {
        int dbm = buf[5];               /* a signed byte: the cast to signed char does not extend the sign in z88dk */
        if (dbm > 127) dbm -= 256;
        if (buf[0] == 3)
            printf("Wi-Fi:     %u.%u.%u.%u (%s.local), %d dBm\n", buf[1], buf[2], buf[3], buf[4], (char *)buf + 6,
                   dbm);
        else
            printf("Wi-Fi:     %s\n", buf[0] == 2 ? "connecting" : buf[0] == 6 ? "none" : "not connected");
    }
    printf("DPI.COM:   " DPI_COM_VERSION "\n");
}

static void do_dir(const char *path)
{
    unsigned int files = 0, dirs = 0;
    cmd(0x42);                          /* FILELIST: records "name[/]" 0D "size" 0D */
    puts_param(path ? path : ".");
    if (failed("DIR")) return;
    for (;;) {
        unsigned int i, n;
        status();
        if (!(st[0] & ST_DIR) || st[2] == 0) break;
        n = st[2];
        for (i = 0; i < n; i++) buf[i] = get();
        buf[n] = 0;
        for (i = 0; i < n && buf[i] != 0x0D; i++) ;
        buf[i] = 0;                     /* name */
        if (i > 0 && buf[i - 1] == '/') {
            printf("  %-40s  <DIR>\n", (char *)buf);
            dirs++;
        } else {
            char *size = (char *)buf + i + 1;
            char *end = strchr(size, 0x0D);
            if (end) *end = 0;
            printf("  %-40s %9s\n", (char *)buf, size);
            files++;
        }
    }
    printf("%u files, %u directories\n", files, dirs);
}

static void do_path_cmd(unsigned char c, const char *what, const char *a, const char *b)
{
    cmd(c);
    puts_param(a);
    if (b) puts_param(b);
    if (!failed(what)) printf("OK\n");
}

/* CP/M name from the SD name: last part of the path, KOI-8cs2 letters to plain ones, 8.3, upper case */
static const char koi_plain[33] = "_A_CDER_UIULLONOOARSTU_EAYZ_____";   /* C0h-DFh; E0h-FFh are the same letters */

static void cpm_name(const char *sd, char *out)
{
    const char *p = strrchr(sd, '/');
    unsigned char n = 0, e = 0, ext = 0;
    p = p ? p + 1 : sd;
    for (; *p && n + e < 12; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 0xC0) c = (unsigned char)koi_plain[(c & 0x1F)];
        else if (c >= 0x80 || c == ' ') c = '_';
        c = (unsigned char)toupper(c);
        if (c == '.') {
            if (ext) continue;
            ext = 1;
            *out++ = '.';
            continue;
        }
        if (!ext && n < 8) { *out++ = c; n++; }
        else if (ext && e < 3) { *out++ = c; e++; }
    }
    *out = 0;
}

static void do_get(const char *sd, const char *cpm)
{
    char name[16];
    FILE *f;
    unsigned long size, i;
    unsigned int n;
    cmd(0x50);                          /* OPEN for reading */
    put(0x01);
    puts_param(sd);
    if (failed("GET")) return;
    cmd(0x56);                          /* SIZE */
    output();
    size = dword(buf);
    if (!cpm) {
        cpm_name(sd, name);
        cpm = name;
    }
    f = fopen(cpm, "wb");
    if (!f) {
        printf("Cannot create %s\n", cpm);
        cmd(0x54);
        return;
    }
    for (i = 0; i < size; i += n) {
        n = size - i > 128 ? 128 : (unsigned int)(size - i);
        n_io = (unsigned char)n;
        in_block(buf);
        if (fwrite(buf, 1, n, f) != n) {
            printf("Cannot write %s (disk full?)\n", cpm);
            fclose(f);
            cmd(0x54);
            return;
        }
    }
    fclose(f);
    cmd(0x54);                          /* CLOSE */
    printf("%s -> %s, %lu bytes\n", sd, cpm, size);
}

static void do_put(const char *cpm, const char *sd)
{
    FILE *f = fopen(cpm, "rb");
    unsigned long n = 0;
    unsigned int k;
    if (!f) {
        printf("No file %s\n", cpm);
        return;
    }
    cmd(0x50);                          /* OPEN: write, create always */
    put(0x0A);
    puts_param(sd ? sd : cpm);
    if (failed("PUT")) {
        fclose(f);
        return;
    }
    while ((k = fread(buf, 1, 128, f)) > 0) {
        n_io = (unsigned char)k;
        out_block(buf);
        n += k;
    }
    fclose(f);
    cmd(0x54);                          /* CLOSE */
    if (!failed("PUT")) printf("%s -> %s, %lu bytes\n", cpm, sd ? sd : cpm, n);
}

/* SDCARD B0h (DPI extension): 1 = the SD card to the PC as a USB disk, 0 = back for SAPI, FFh = only ask */
static void do_sdcard(const char *where)
{
    unsigned char p = 0xFF;
    if (where && !strcmp(where, "PC")) p = 1;
    else if (where && !strcmp(where, "SAPI")) p = 0;
    else if (where) {
        printf("DPI SDCARD [PC|SAPI]\n");
        return;
    }
    cmd(0xB0);
    put(p);
    if (failed("SDCARD")) {
        if (st[2] == 5 && p == 0) printf("The PC is still writing to the card: let it finish, then again.\n");
        else if (st[2] == 5) printf("No PC on the USB of the DPI.\n");
        return;
    }
    if (output() == 1 && buf[0] == 1) {
        printf("The SD card is on the PC (USB disk). DPI files give errors meanwhile.\n");
        if (p == 1) {
            printf("Done on the PC: DPI SDCARD SAPI. Not Eject in Windows: it switches off\n"
                   "the whole USB of the DPI until the cable is plugged in again.\n");
        }
    } else {
        printf("The SD card is with SAPI.\n");
    }
}

static void usage(void)
{
    printf("DPI.COM " DPI_COM_VERSION " - SD card of the DPI-1L / DPI-1 (B0h/B1h)\n"   /* 64 columns of AND-1V */
           "  DPI INFO               DPI DIR [path]\n"
           "  DPI CD path            DPI PWD\n"
           "  DPI GET sdfile [cpmfile]\n"
           "  DPI PUT cpmfile [sdfile]\n"
           "  DPI DEL sdfile         DPI REN old new        DPI MD dir\n"
           "  DPI SDCARD [PC|SAPI]   where the SD card is, to the PC, back\n");
}

int main(int argc, char **argv)
{
    const char *c;
    if (argc < 2) {
        usage();
        return 0;
    }
    if (!found()) return 1;
    c = argv[1];
    if (!strcmp(c, "INFO")) do_info();
    else if (!strcmp(c, "DIR")) do_dir(argc > 2 ? argv[2] : NULL);
    else if (!strcmp(c, "CD") && argc > 2) do_path_cmd(0x21, "CD", argv[2], NULL);
    else if (!strcmp(c, "PWD")) { unsigned int n; cmd(0x22); n = output(); print_text(n); printf("\n"); }
    else if (!strcmp(c, "GET") && argc > 2) do_get(argv[2], argc > 3 ? argv[3] : NULL);
    else if (!strcmp(c, "PUT") && argc > 2) do_put(argv[2], argc > 3 ? argv[3] : NULL);
    else if (!strcmp(c, "DEL") && argc > 2) do_path_cmd(0x31, "DEL", argv[2], NULL);
    else if (!strcmp(c, "REN") && argc > 3) do_path_cmd(0x34, "REN", argv[2], argv[3]);
    else if (!strcmp(c, "MD") && argc > 2) do_path_cmd(0x40, "MD", argv[2], NULL);
    else if (!strcmp(c, "SDCARD")) do_sdcard(argc > 2 ? argv[2] : NULL);
    else usage();
    return 0;
}
