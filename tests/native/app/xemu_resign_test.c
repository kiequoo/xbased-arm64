/*
 * The xemu importer's re-signing (native/app/ui/xemu_import.c resign) on
 * saves laid out as games make them, signed with a stand-in for xemu's title
 * key: every signature must come out xbased's (the zero title key), the ones
 * covering others after them.
 *
 *   EA ("20CM", #646): the header [0, 56) signed at 56; in it at 0x10 the
 *   signature of the 192-byte block after it, at 0x24 that of the data
 *   after that (their sizes at 8 and 12).
 *   Conker: [0, 12) at 12, then [0, end - 20) at the end.
 *   Neversoft (#646): the whole file signed at 0, that place zeros while
 *   it's signed.
 */
#include "native/app/ui/xemu_import.c"

#include <stdio.h>
#include <unistd.h>

/* the library and settings the importer links to (unused here) */
int lib_count(void) { return 0; }
LibGame *lib_get(int i) { (void)i; return NULL; }
bool xd_read_game(const char *path, XdGame *g) { (void)path; memset(g, 0, sizeof(*g)); return false; }
void xd_free_game(XdGame *g) { (void)g; }
const char *cfg_data_dir(void) { return "./"; }

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const uint8_t k_xemu[16] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xf0, 0x0f};

static void put_sig(uint8_t *d, uint32_t at, const uint8_t key[16], uint32_t a, uint32_t b)
{
    hmac(key, 16, d + a, b - a, d + at);
}

static bool sig_ok(const uint8_t *d, uint32_t at, const uint8_t key[16], uint32_t a, uint32_t b)
{
    uint8_t s[20];
    hmac(key, 16, d + a, b - a, s);
    return !memcmp(d + at, s, 20);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static void save(const char *path, const uint8_t *d, size_t n)
{
    FILE *f = fopen(path, "wb");
    fwrite(d, 1, n, f);
    fclose(f);
}

static uint8_t *read_all(const char *path, size_t *n)
{
    return SDL_LoadFile(path, n);
}

static Run g_run;
static Keys g_keys;

static void run_resign(const char *root, const char *rel, uint32_t title)
{
    memset(&g_run, 0, sizeof(g_run));
    memset(&g_keys, 0, sizeof(g_keys));
    snprintf(g_run.files[0], sizeof(g_run.files[0]), "%s", rel);
    g_run.nfiles = 1;
    g_run.titles[0] = title;
    g_run.ntitles = 1;
    g_keys.n = 1;
    g_keys.ids[0] = title;
    memcpy(g_keys.auth[0], k_xemu, 16);
    g_keys.have[0] = true;
    XiReport rep = {0};
    resign(&g_run, root, &g_keys, &rep, false);
}

int main(void)
{
    char dir[256];
    if (getenv("TMP") && chdir(getenv("TMP")) != 0) {     /* (the files where the tests keep theirs) */
        return 1;
    }
    SDL_CreateDirectory("resign_test/UDATA/45410049/11C90F515484");
    SDL_CreateDirectory("resign_test/UDATA/4d530004/000000000001");
    SDL_CreateDirectory("resign_test/UDATA/41560049/300FAEFDBE90");
    snprintf(dir, sizeof(dir), "resign_test");

    /* EA: 20764 bytes, a 192-byte block at 76 and 20496 bytes of data at 268 */
    {
        const uint32_t n = 20764;
        uint8_t *d = calloc(1, n);
        memcpy(d, "20CM", 4);
        wr32(d + 4, n);
        wr32(d + 8, 192);
        wr32(d + 12, 20496);
        for (uint32_t i = 76; i < n; i++) {
            d[i] = (uint8_t)(i * 7 + 3);
        }
        put_sig(d, 0x10, k_xemu, 76, 268);
        put_sig(d, 0x24, k_xemu, 268, n);
        put_sig(d, 56, k_xemu, 0, 56);
        save("resign_test/UDATA/45410049/11C90F515484/PLAYER1", d, n);
        run_resign(dir, "UDATA/45410049/11C90F515484/PLAYER1", 0x45410049);
        size_t m = 0;
        uint8_t *o = read_all("resign_test/UDATA/45410049/11C90F515484/PLAYER1", &m);
        CHECK(o && m == n, "EA: read back");
        if (o) {
            CHECK(sig_ok(o, 0x10, k_zero, 76, 268), "EA: the block's signature at 0x10");
            CHECK(sig_ok(o, 0x24, k_zero, 268, n), "EA: the data's signature at 0x24");
            CHECK(sig_ok(o, 56, k_zero, 0, 56), "EA: the header's at 56, over the two new ones");
        }
        SDL_free(o);
        free(d);
    }
    /* Conker: [0, 12) at 12, the whole before the end at the end */
    {
        const uint32_t n = 4096;
        uint8_t *d = calloc(1, n);
        for (uint32_t i = 0; i < n; i++) {
            d[i] = (uint8_t)(i * 13 + 1);
        }
        put_sig(d, 12, k_xemu, 0, 12);
        put_sig(d, n - 20, k_xemu, 0, n - 20);
        save("resign_test/UDATA/4d530004/000000000001/save", d, n);
        run_resign(dir, "UDATA/4d530004/000000000001/save", 0x4d530004);
        size_t m = 0;
        uint8_t *o = read_all("resign_test/UDATA/4d530004/000000000001/save", &m);
        CHECK(o && m == n, "Conker: read back");
        if (o) {
            CHECK(sig_ok(o, 12, k_zero, 0, 12), "Conker: the first 12 bytes' signature");
            CHECK(sig_ok(o, n - 20, k_zero, 0, n - 20), "Conker: the whole file's, over the first");
        }
        SDL_free(o);
        free(d);
    }
    /* Neversoft (Tony Hawk): the whole 98304 bytes signed at 0, that place zeros while signed */
    {
        const uint32_t n = 98304;
        uint8_t *d = calloc(1, n);
        for (uint32_t i = 20; i < n; i++) {
            d[i] = i < 45928 ? (uint8_t)(i * 5 + 9) : 0x69;
        }
        put_sig(d, 0, k_xemu, 0, n);
        save("resign_test/UDATA/41560049/300FAEFDBE90/300FAEFDBE90", d, n);
        run_resign(dir, "UDATA/41560049/300FAEFDBE90/300FAEFDBE90", 0x41560049);
        size_t m = 0;
        uint8_t *o = read_all("resign_test/UDATA/41560049/300FAEFDBE90/300FAEFDBE90", &m);
        CHECK(o && m == n, "Tony Hawk: read back");
        if (o) {
            uint8_t s[20];
            memcpy(s, o, 20);
            memset(o, 0, 20);
            uint8_t want[20];
            hmac(k_zero, 16, o, n, want);
            CHECK(!memcmp(s, want, 20), "Tony Hawk: the signature over the file, its place zeros");
            CHECK(!memcmp(o + 20, d + 20, n - 20), "Tony Hawk: the data as it was");
        }
        SDL_free(o);
        free(d);
    }
    /* The BIOS key's files: each way it can't be taken says why (a real boot
     * ROM and BIOS aren't here: they aren't ours to ship). */
    {
        uint8_t key[16];
        char why[400];
        uint8_t *junk = calloc(1, 0x40000);
        for (uint32_t i = 0; i < 0x40000; i++) {
            junk[i] = (uint8_t)(i * 31 + 7);
        }
        save("resign_test/rom_512.bin", junk, 512);
        save("resign_test/rom_256.bin", junk, 256);
        save("resign_test/bios_small.bin", junk, 0x10000);
        save("resign_test/bios.bin", junk, 0x40000);
        CHECK(!cert_from_files("", "resign_test/bios.bin", key, why, sizeof(why)) && strstr(why, "bootrom_path"),
              "no boot ROM named: %s", why);
        CHECK(!cert_from_files("resign_test/rom_512.bin", "", key, why, sizeof(why)) && strstr(why, "flashrom_path"),
              "no BIOS named: %s", why);
        CHECK(!cert_from_files("resign_test/none.bin", "resign_test/bios.bin", key, why, sizeof(why)) &&
                  strstr(why, "boot ROM none.bin can't be read"), "boot ROM missing: %s", why);
        CHECK(!cert_from_files("resign_test/rom_512.bin", "resign_test/none.bin", key, why, sizeof(why)) &&
                  strstr(why, "BIOS none.bin can't be read"), "BIOS missing: %s", why);
        CHECK(!cert_from_files("resign_test/rom_256.bin", "resign_test/bios.bin", key, why, sizeof(why)) &&
                  strstr(why, "256 bytes"), "boot ROM size: %s", why);
        CHECK(!cert_from_files("resign_test/rom_512.bin", "resign_test/bios.bin", key, why, sizeof(why)) &&
                  strstr(why, "isn't the MCPX 1.0"), "another boot ROM: %s", why);
        free(junk);
    }
    /* More title folders than the 512 the list once held (#721): every one
     * counted, so every one is re-signed */
    {
        SDL_CreateDirectory("resign_test/many/UDATA");
        for (unsigned t = 0; t < 600; t++) {
            char d[160], f[200];
            snprintf(d, sizeof(d), "resign_test/many/UDATA/%08x/000000000001", 0x4d530100u + t);
            SDL_CreateDirectory(d);
            snprintf(f, sizeof(f), "%s/save", d);
            save(f, (const uint8_t *)"data", 4);
        }
        memset(&g_run, 0, sizeof(g_run));
        SDL_CreateDirectory("resign_test/p1");
        copy_titles(&g_run, "resign_test/many/UDATA", "resign_test/p1", "UDATA");
        CHECK(g_run.ntitles == 600 && !g_run.titles_full, "600 titles: %d listed", g_run.ntitles);
        CHECK(g_run.nfiles == 600 && !g_run.files_full, "600 files: %d listed", g_run.nfiles);
    }
    /* A whole import from a folder whose boot ROM isn't the MCPX 1.0 (#721):
     * the saves copied, and the report and the log say why none was re-signed */
    {
        SDL_CreateDirectory("resign_test/saves/UDATA/4d530004/000000000001");
        save("resign_test/saves/UDATA/4d530004/000000000001/save", (const uint8_t *)"data", 4);
        /* an EEPROM whose encrypted section opens (as a console's: its hash
         * over the section, the section under RC4 of the hash's HMAC) */
        uint8_t ee[256] = {0}, plain[0x1C], seed[20];
        for (int i = 0; i < (int)sizeof(plain); i++) {
            plain[i] = (uint8_t)(i * 9 + 1);
        }
        hmac_mid(0, plain, sizeof(plain), ee);
        hmac_mid(0, ee, 20, seed);
        memcpy(ee + 20, plain, sizeof(plain));
        NcRc4 rc;
        nc_rc4_key(&rc, seed, sizeof(seed));
        nc_rc4_crypt(&rc, ee + 20, sizeof(plain));
        uint8_t hd[16];
        CHECK(eeprom_hd_key(ee, hd) && !memcmp(hd, plain + 8, 16), "the test's EEPROM opens");
        save("resign_test/saves/UDATA/eeprom.bin", ee, sizeof(ee));
        const char *toml = "[sys.files]\nbootrom_path = 'resign_test/rom_512.bin'\n"
                           "flashrom_path = 'resign_test/bios.bin'\n";
        save("resign_test/xemu.toml", (const uint8_t *)toml, strlen(toml));
        SDL_CreateDirectory("resign_test/hdd");
        xi_start_folder("resign_test/saves/UDATA", "resign_test/xemu.toml", "resign_test/hdd");
        XiReport rep = {0};
        for (int i = 0; i < 1000 && !xi_take_report(&rep); i++) {
            SDL_Delay(10);
        }
        CHECK(rep.ok && rep.titles == 1 && rep.files >= 1, "folder import: %s (%d titles, %d files)", rep.error,
              rep.titles, rep.files);
        CHECK(rep.no_cert && strstr(rep.key_why, "isn't the MCPX 1.0"), "folder import's reason: %s", rep.key_why);
        size_t m = 0;
        char *log = SDL_LoadFile("save_import.log", &m);
        CHECK(log && strstr(log, "BIOS key not found: the boot ROM rom_512.bin isn't the MCPX 1.0"),
              "the reason in save_import.log");
        SDL_free(log);
        size_t n2 = 0;
        void *copied = SDL_LoadFile("resign_test/hdd/Partition1/UDATA/4d530004/000000000001/save", &n2);
        CHECK(copied && n2 == 4, "the save copied");
        SDL_free(copied);
    }
    printf("%s\n", g_fail ? "xemu_resign_test: FAILED" : "xemu_resign_test: ok");
    return g_fail != 0;
}
