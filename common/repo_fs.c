// Repository API, the SD card part (core 0), see repo_fs.h and docs/unicard.md
//
// Buffers are static, not on the stack: the core 0 stack is only 2 KB and core 1's stack lies right below it.
// (Path buffers of 3.5 KB on the stack overflowed it and crashed core 1, step 13d.) Only core 0 runs this code.
//
// Step 13d: RESET, GETFREE, CHDIR, GETCWD, STAT, UNLINK, RENAME, MKDIR, READDIR, FILELIST, NEXT, OPEN, TRUNC, SYNC,
// CLOSE and the pages of the open file (CHMOD and UTIME: not implemented, FF_USE_CHMOD 0). SEEK, TELL, SIZE and the
// bytes themselves are on core 1 (repo.c).
//
// Names: the Z80 sends and gets KOI-8cs2 (common/koi8), FatFs keeps UTF-8. A name the Z80 got in a converted form
// (letters KOI-8cs2 does not have, cut to 31 bytes in a FILINFO record) is found again by comparing the converted
// forms of the directory entries ("look-up"), the exact name always wins.
// /DPI/SECRET.INI (passwords) is never listed, opened, renamed or deleted; /DPI itself is never renamed or deleted.
// Hidden and system entries (System Volume Information) are not listed.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "koi8.h"
#include "repo.h"
#include "repo_fs.h"
#include "sdhealth.h"

#define PATH_MAX_UTF8 512
#define SECRET_PATH "0:/DPI/SECRET.INI"
#define DPI_DIR     "0:/DPI"
#define NAME_FIELD  32                  // FILINFO record: name at 23, 32 bytes (31 + 00)

static DIR dir;
static bool dir_open;
static bool cfg_stream;                 // GETCONFIG: records of cfg_section follow (status bit 2, as a directory)
static unsigned cfg_index;
static char cfg_section[33];
static bool dir_is_dpi;                 // the open directory is /DPI: hide SECRET.INI
static bool dir_is_root;                // the open directory is the root: hide DPI.INI (step 12)
static FILINFO fno;                     // big (LFN buffer), keep it off the stack

// ---- paths ----

// FatFs CWD as "0:/A/B"
static bool get_cwd(char *out, size_t size) {
    return f_getcwd(out, (UINT)size) == FR_OK;
}

static bool ambiguous;                  // the last resolve() met a name without diacritics that fits several entries

// Find the real name of one path component in directory 'dir_path' (UTF-8, "0:/..."): the exact name first, then
// an entry whose KOI-8cs2 form (also cut to 31 bytes) equals 'koi_name' without regard to case, and at last one that
// equals it also without the diacritics (ZABA.TXT finds zaba with marks: CP/M command lines are 7-bit). That last one
// only for a name in plain ASCII, and only if a single entry fits: several (ZABA, zaba with marks, ...) are ambiguous,
// nothing is taken. Returns false if there is none.
static bool look_up(const char *dir_path, const char *utf8_name, const uint8_t *koi_name, char *real, size_t size) {
    static char full[PATH_MAX_UTF8];
    snprintf(full, sizeof(full), "%s%s%s", dir_path, dir_path[strlen(dir_path) - 1] == '/' ? "" : "/", utf8_name);
    if (f_stat(full, NULL) == FR_OK) {
        snprintf(real, size, "%s", utf8_name);
        return true;
    }
    DIR d;
    if (f_opendir(&d, dir_path) != FR_OK) {
        return false;
    }
    bool found = false;
    size_t klen = strlen((const char *)koi_name);
    while (!found && f_readdir(&d, &fno) == FR_OK && fno.fname[0]) {
        static uint8_t k[256];
        size_t n = utf8_to_koi8(fno.fname, k, sizeof(k));
        if ((n == klen && koi8_ncasecmp(k, koi_name, n) == 0) ||
            (n > NAME_FIELD - 1 && klen == NAME_FIELD - 1 && koi8_ncasecmp(k, koi_name, NAME_FIELD - 1) == 0)) {
            snprintf(real, size, "%s", fno.fname);
            found = true;
        }
    }
    f_closedir(&d);
    bool ascii = true;                  // only a 7-bit name is looked up without diacritics: a name with marks is meant
    for (size_t i = 0; i < klen; i++) { // as it is (a new file "zaba" with other marks must not overwrite this one)
        if (koi_name[i] >= 0x80) ascii = false;
    }
    if (found || !ascii || f_opendir(&d, dir_path) != FR_OK) {
        return found;
    }
    int fits = 0;                       // without the diacritics
    while (f_readdir(&d, &fno) == FR_OK && fno.fname[0]) {
        static uint8_t k[256];
        size_t n = utf8_to_koi8(fno.fname, k, sizeof(k));
        if ((n == klen && koi8_nplaincmp(k, koi_name, n) == 0) ||
            (n > NAME_FIELD - 1 && klen == NAME_FIELD - 1 && koi8_nplaincmp(k, koi_name, NAME_FIELD - 1) == 0)) {
            if (!fits++) snprintf(real, size, "%s", fno.fname);
        }
    }
    f_closedir(&d);
    if (fits > 1) ambiguous = true;
    return fits == 1;
}

// KOI-8cs2 path from the Z80 -> absolute FatFs path "0:/A/B" with the real names. '.' and '..' are resolved here.
// A component that does not exist (MKDIR, RENAME target) is kept as it was given. Returns false if the path is bad.
static bool resolve(const uint8_t *koi_path, char *out, size_t size) {
    static char cwd[PATH_MAX_UTF8];
    ambiguous = false;
    const uint8_t *p = koi_path;
    if (p[0] == '0' && p[1] == ':') {
        p += 2;                         // "0:" drive prefix, accepted as the Unicard
    }
    if (*p == '/' || *p == '\\') {
        snprintf(out, size, "0:");
    } else {
        if (!get_cwd(cwd, sizeof(cwd))) return false;
        snprintf(out, size, "%s", cwd);
        size_t l = strlen(out);
        if (l > 0 && out[l - 1] == '/') out[l - 1] = 0;  // "0:/" -> "0:"
    }
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        static uint8_t comp[256];
        size_t n = 0;
        while (*p && *p != '/' && *p != '\\' && n < sizeof(comp) - 1) comp[n++] = *p++;
        comp[n] = 0;
        if (strcmp((char *)comp, ".") == 0) continue;
        if (strcmp((char *)comp, "..") == 0) {
            char *slash = strrchr(out, '/');
            if (slash) *slash = 0;      // at the root ".." stays at the root
            continue;
        }
        static char utf8[PATH_MAX_UTF8], real[PATH_MAX_UTF8];
        koi8_to_utf8(comp, utf8, sizeof(utf8));
        const char *parent = strcmp(out, "0:") == 0 ? "0:/" : out;
        if (!look_up(parent, utf8, comp, real, sizeof(real))) {
            snprintf(real, sizeof(real), "%s", utf8);
        }
        size_t l = strlen(out);
        if (l + 1 + strlen(real) + 1 > size) return false;
        snprintf(out + l, size - l, "/%s", real);
    }
    if (strcmp(out, "0:") == 0) snprintf(out, size, "0:/");
    return true;
}

// /DPI.INI in the root is where step 12 keeps the Wi-Fi password until it moves to /DPI/SECRET.INI: hidden as well
#define OLD_SECRET_PATH "0:/DPI.INI"

static bool is_secret(const char *path) {
    return strcasecmp(path, SECRET_PATH) == 0 || strcasecmp(path, OLD_SECRET_PATH) == 0;
}

static bool is_protected(const char *path) {    // never rename or delete these
    return is_secret(path) || strcasecmp(path, DPI_DIR) == 0;
}

// ---- results ----

static void fatfs(repo_res_t *res, FRESULT fr) {
    if ((fr == FR_NO_FILE || fr == FR_NO_PATH) && ambiguous) fr = FR_INVALID_NAME;     // several fit without diacritics
    res->ff_res = (uint8_t)fr;
    if (fr != FR_OK) res->err_code = REPO_ERR_FATFS;
}

static void put32(uint8_t *b, uint32_t v) {
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

// 55-byte FILINFO record (docs/unicard.md 6): size, date, time, attributes, 8.3 name, name length, name
static uint16_t record(const FILINFO *f, uint8_t *b) {
    static uint8_t name[256];
    memset(b, 0, 55);
    put32(b, (uint32_t)f->fsize);
    b[4] = (uint8_t)f->fdate;
    b[5] = (uint8_t)(f->fdate >> 8);
    b[6] = (uint8_t)f->ftime;
    b[7] = (uint8_t)(f->ftime >> 8);
    b[8] = f->fattrib;
    utf8_to_koi8(f->altname, b + 9, 13);
    size_t n = utf8_to_koi8(f->fname, name, sizeof(name));
    if (n > NAME_FIELD - 1) n = NAME_FIELD - 1;     // found again by look_up()
    memcpy(b + 23, name, n);
    b[22] = (uint8_t)n;
    return 55;
}

// FILELIST text record: name['/'] 0Dh size 0Dh
static uint16_t text_record(const FILINFO *f, uint8_t *b) {
    static uint8_t name[256];
    size_t n = utf8_to_koi8(f->fname, name, 200);
    memcpy(b, name, n);
    if (f->fattrib & AM_DIR) b[n++] = '/';
    b[n++] = 0x0D;
    n += (size_t)snprintf((char *)b + n, 20, "%lu", (f->fattrib & AM_DIR) ? 0ul : (unsigned long)f->fsize);
    b[n++] = 0x0D;
    return (uint16_t)n;
}

// ---- the open file (repo_file in repo_fs.h, its page is filled and emptied here) ----

static FIL fil;

static FRESULT flush_page(void) {
    if (!repo_file.open || !repo_file.dirty) return FR_OK;
    UINT bw;
    FRESULT fr = f_lseek(&fil, repo_file.page_pos);
    if (fr == FR_OK) fr = f_write(&fil, repo_file.page, repo_file.page_len, &bw);
    sd_health_error("Repository write", fr);
    if (fr == FR_OK && bw != repo_file.page_len) fr = FR_DENIED;    // card full
    repo_file.dirty = false;
    return fr;
}

// the page with 'pos': bytes of the file, zeros after its end (a write there extends the file)
static FRESULT load_page(uint32_t pos) {
    FRESULT fr = flush_page();
    if (fr != FR_OK) return fr;
    repo_file.valid = false;
    repo_file.page_pos = pos & ~(REPO_PAGE - 1u);
    UINT br = 0;
    fr = f_lseek(&fil, repo_file.page_pos);
    if (fr == FR_OK && repo_file.page_pos < f_size(&fil)) fr = f_read(&fil, repo_file.page, REPO_PAGE, &br);
    sd_health_error("Repository read", fr);
    if (fr != FR_OK) return fr;
    memset(repo_file.page + br, 0, REPO_PAGE - br);
    repo_file.page_len = br;
    repo_file.valid = true;
    return FR_OK;
}

static FRESULT close_file(void) {
    if (!repo_file.open) return FR_OK;
    FRESULT fr = flush_page();
    FRESULT fr2 = f_close(&fil);
    repo_file.open = false;
    repo_file.valid = false;
    repo_file.dirty = false;
    return fr != FR_OK ? fr : fr2;
}

static void close_dir(void) {
    if (dir_open) {
        f_closedir(&dir);
        dir_open = false;
    }
    cfg_stream = false;
}

// next GETCONFIG record into res, or the end of the stream
static void cfg_next(repo_res_t *res) {
    cfg_stream = repo_config_record(cfg_section, cfg_index++, res->data);
    res->rec_len = cfg_stream ? 80 : 0;
}

// next directory record into res, or close the directory at the end
static void dir_next(uint8_t dir_cmd, repo_res_t *res) {
    while (true) {
        FRESULT fr = f_readdir(&dir, &fno);
        if (fr != FR_OK) {
            close_dir();
            fatfs(res, fr);
            return;
        }
        if (fno.fname[0] == 0) {        // end of the directory: closed, no error (status bit 2 goes off)
            close_dir();
            return;
        }
        if (strcmp(fno.fname, ".") == 0) continue;
        // hidden and system entries (System Volume Information of Windows) as on the web and in PMD32-SD
        if (fno.fattrib & (AM_HID | AM_SYS)) continue;
        if (dir_is_dpi && strcasecmp(fno.fname, "SECRET.INI") == 0) continue;
        if (dir_is_root && strcasecmp(fno.fname, "DPI.INI") == 0) continue;
        res->rec_len = (dir_cmd == 0x42) ? text_record(&fno, res->data) : record(&fno, res->data);
        return;
    }
}

// network commands, step 14b (common/net.c); without it: not implemented
void __attribute__((weak)) repo_net_execute(const repo_req_t *r, repo_res_t *res) {
    (void)r;
    res->err_code = REPO_ERR_NOT_IMPLEMENTED;
}

// RESET: NET leaves its room (common/netgame.c); without it: nothing
void __attribute__((weak)) repo_netgame_reset(void) {
}

// RESET: the TCP connection is closed (common/net.c); without it: nothing
void __attribute__((weak)) repo_net_reset(void) {
}

// GETCONFIG / SETCONFIG, step 15 (common/config.c); without it: no records, not implemented
bool __attribute__((weak)) repo_config_record(const char *section, unsigned n, uint8_t rec[80]) {
    (void)section;
    (void)n;
    (void)rec;
    return false;
}

int __attribute__((weak)) repo_config_set(const char *section, const char *key, const char *value) {
    (void)section;
    (void)key;
    (void)value;
    return -1;
}

// SDCARD, step 16 (common/usb.c); without it: never lent, not implemented
bool __attribute__((weak)) repo_sdcard_lent(void) {
    return false;
}

void __attribute__((weak)) repo_sdcard_execute(const repo_req_t *r, repo_res_t *res) {
    (void)r;
    res->err_code = REPO_ERR_NOT_IMPLEMENTED;
}

// WIFIINFO, 2026-12-04 (common/wifi.c); without it: not implemented
void __attribute__((weak)) repo_wifi_info(repo_res_t *res) {
    res->err_code = REPO_ERR_NOT_IMPLEMENTED;
}

// NET commands, step 14c (common/netgame.c); without it: not implemented
void __attribute__((weak)) repo_netgame_execute(const repo_req_t *r, repo_res_t *res) {
    (void)r;
    res->err_code = REPO_ERR_NOT_IMPLEMENTED;
}

// ---- the commands ----

void repo_fs_execute(const repo_req_t *r, repo_res_t *res) {
    memset(res, 0, sizeof(*res));
    static char path[PATH_MAX_UTF8], path2[PATH_MAX_UTF8];
    const uint8_t *s1 = r->param;                       // first string parameter (most commands)
    FRESULT fr;

    // the SD card is a USB disk on the PC: no file system here (RESET still leaves a NET room and succeeds)
    bool fs_cmd = r->cmd < 0x80 || r->cmd == 0x92 || r->cmd == 0x99 || r->cmd >= 0xF0;
    if (fs_cmd && repo_sdcard_lent()) {
        if (r->cmd == 0x00) {
            repo_netgame_reset();
            repo_net_reset();
        } else {
            fatfs(res, FR_NOT_ENABLED);
        }
        return;
    }

    switch (r->cmd) {
    case 0x00:                                          // RESET
        repo_netgame_reset();                           // leave a NET room (MZPico does, the Unicard not)
        repo_net_reset();                               // and close the TCP connection
        close_dir();
        fr = close_file();
        fatfs(res, fr != FR_OK ? fr : f_chdir("0:/"));
        break;

    case 0x20: {                                        // GETFREE: total and free sectors
        DWORD clusters;
        FATFS *fs;
        fr = f_getfree("0:", &clusters, &fs);
        fatfs(res, fr);
        if (fr == FR_OK) {
            put32(res->data, (uint32_t)(fs->n_fatent - 2) * fs->csize);
            put32(res->data + 4, (uint32_t)clusters * fs->csize);
            res->out_len = 8;
        }
        break;
    }

    case 0x21:                                          // CHDIR
        if (!resolve(s1, path, sizeof(path))) { res->err_code = REPO_ERR_BAD_PARAM; break; }
        fatfs(res, f_chdir(path));
        break;

    case 0x22:                                          // GETCWD: "/A/B" 0Dh
        fr = f_getcwd(path, sizeof(path));
        fatfs(res, fr);
        if (fr == FR_OK) {
            const char *p = strncmp(path, "0:", 2) == 0 ? path + 2 : path;
            size_t n = utf8_to_koi8(p, res->data, 254);
            res->data[n++] = 0x0D;
            res->out_len = (uint16_t)n;
        }
        break;

    case 0x30:                                          // STAT
        if (!resolve(s1, path, sizeof(path))) { res->err_code = REPO_ERR_BAD_PARAM; break; }
        fr = is_secret(path) ? FR_NO_FILE : f_stat(path, &fno);
        fatfs(res, fr);
        if (fr == FR_OK) res->out_len = record(&fno, res->data);
        break;

    case 0x31:                                          // UNLINK
        if (!resolve(s1, path, sizeof(path))) { res->err_code = REPO_ERR_BAD_PARAM; break; }
        // a secret file does not exist for the Z80 (no hint that it is there); /DPI itself may not go
        fatfs(res, is_secret(path) ? FR_NO_FILE : is_protected(path) ? FR_DENIED : f_unlink(path));
        break;

    case 0x32:                                          // CHMOD and UTIME: FF_USE_CHMOD is 0 in the FatFs
    case 0x33:                                          // library (submodule), parameters taken, then error 1
        res->err_code = REPO_ERR_NOT_IMPLEMENTED;
        break;

    case 0x34: {                                        // RENAME: old, new
        const uint8_t *s2 = s1 + strlen((const char *)s1) + 1;
        if (!resolve(s1, path, sizeof(path)) || !resolve(s2, path2, sizeof(path2))) {
            res->err_code = REPO_ERR_BAD_PARAM;
            break;
        }
        fatfs(res, is_secret(path) ? FR_NO_FILE
                   : (is_protected(path) || is_secret(path2)) ? FR_DENIED : f_rename(path, path2));
        break;
    }

    case 0x40:                                          // MKDIR
        if (!resolve(s1, path, sizeof(path))) { res->err_code = REPO_ERR_BAD_PARAM; break; }
        fatfs(res, f_mkdir(path));
        break;

    case 0x41:                                          // READDIR
    case 0x42:                                          // FILELIST
        close_dir();
        close_file();                                   // as the Unicard: a directory closes the file
        if (!resolve(s1[0] ? s1 : (const uint8_t *)".", path, sizeof(path))) {
            res->err_code = REPO_ERR_BAD_PARAM;
            break;
        }
        fr = f_opendir(&dir, path);
        fatfs(res, fr);
        if (fr == FR_OK) {
            dir_open = true;
            dir_is_dpi = strcasecmp(path, DPI_DIR) == 0;
            dir_is_root = strcmp(path, "0:/") == 0;
            dir_next(r->cmd, res);
        }
        break;

    case 0x43:                                          // NEXT: skip the rest of the record
    case REPO_REQ_DIRNEXT:                              // the record was read to its end
        if (cfg_stream) {
            cfg_next(res);
            break;
        }
        if (!dir_open) {
            if (r->cmd == 0x43) res->err_code = REPO_ERR_BAD_PARAM;
            break;
        }
        dir_next(r->dir_cmd, res);
        break;

    case 0x92:                                          // GETCONFIG: section -> records of 80 B (MZPico)
        close_dir();
        strncpy(cfg_section, (const char *)s1, sizeof(cfg_section) - 1);
        cfg_section[sizeof(cfg_section) - 1] = 0;
        cfg_index = 0;
        cfg_next(res);                                  // a missing section: no record, no error
        break;

    case 0x99: {                                        // SETCONFIG: section, key, value (MZPico)
        const char *key = (const char *)s1 + strlen((const char *)s1) + 1;
        const char *value = key + strlen(key) + 1;
        int rc = repo_config_set((const char *)s1, key, value);
        if (rc < 0) res->err_code = REPO_ERR_NOT_IMPLEMENTED;
        else if (rc == FR_INVALID_NAME) res->err_code = REPO_ERR_BAD_PARAM;
        else fatfs(res, (FRESULT)rc);
        break;
    }

    case 0x50: {                                        // OPEN: mode, path
        close_dir();
        fr = close_file();                              // the previous file is written back first (Unicard Q5)
        if (fr != FR_OK) { fatfs(res, fr); break; }
        if (!resolve(r->param + 1, path, sizeof(path))) { res->err_code = REPO_ERR_BAD_PARAM; break; }
        uint8_t mode = r->param[0] & (uint8_t)~0x20;    // 20h = Sharp ASCII conversion, not on the DPI
        if (is_secret(path)) {                          // never: reading "does not exist", writing denied
            fatfs(res, (mode & (FA_WRITE | FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS)) ? FR_DENIED : FR_NO_FILE);
            break;
        }
        BYTE fa = mode & 0x1F;
        if (fa & FA_WRITE) fa |= FA_READ;               // pages are read before they are written (Unicard Q7)
        fr = f_open(&fil, path, fa);
        sd_health_track(&fil);
        fatfs(res, fr);
        if (fr == FR_OK) {
            repo_file.open = true;
            repo_file.mode = mode;
            repo_file.size = (uint32_t)f_size(&fil);
            repo_file.pos = 0;
            repo_file.valid = false;
            repo_file.dirty = false;
            repo_file.page_len = 0;
        }
        break;
    }

    case 0x52:                                          // TRUNC: at the position
        fr = flush_page();
        if (fr == FR_OK) fr = f_lseek(&fil, repo_file.pos);
        if (fr == FR_OK) fr = f_truncate(&fil);
        fatfs(res, fr);
        if (fr == FR_OK) {
            repo_file.size = repo_file.pos;
            if (repo_file.pos <= repo_file.page_pos) repo_file.valid = false;
            else if (repo_file.page_len > repo_file.pos - repo_file.page_pos)
                repo_file.page_len = repo_file.pos - repo_file.page_pos;
        }
        break;

    case 0x53:                                          // SYNC
        fr = flush_page();
        fatfs(res, fr != FR_OK ? fr : f_sync(&fil));
        break;

    case 0x54:                                          // CLOSE (no file: OK)
        fatfs(res, close_file());
        break;

    case 0xB0:                                          // SDCARD (DPI): 1 = the card to the PC, 0 = back
        if (r->param[0] == 1) {
            close_dir();
            fr = close_file();                          // written back before FatFs lets go of the card
            if (fr != FR_OK) { fatfs(res, fr); break; }
        }
        repo_sdcard_execute(r, res);
        break;

    case 0xB1:                                          // WIFIINFO (DPI): state, IP address, signal, name
        repo_wifi_info(res);
        break;

    case REPO_REQ_PAGE:                                 // core 1 needs the page with pos
        fatfs(res, load_page(repo_file.pos));
        break;

    default:
        if (r->cmd >= 0x80 && r->cmd <= 0x89) {
            repo_net_execute(r, res);                   // TCP and DNS: common/net.c (weak default below)
        } else if (r->cmd >= 0xA0 && r->cmd <= 0xA9) {
            repo_netgame_execute(r, res);               // NET (game relay): common/netgame.c
        } else {
            res->err_code = REPO_ERR_NOT_IMPLEMENTED;
        }
    }
    res->flags = (dir_open || cfg_stream) ? REPO_ST_DIR : 0;
}
