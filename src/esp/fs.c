/*
 * fs.c - SPIFFS filesystem on the dedicated flash partition.
 *
 * The filesystem is mounted directly through the SPIFFS API (instead of the
 * SDK helper) so the runtime controls the mount configuration, can format on
 * first use, and can enumerate directory entries.
 */
#include <string.h>
#include <stdlib.h>

#include "esp_common.h"
#include "spiffs/spiffs.h"
#include "spi_flash.h"

#include "lisp/lisp.h"
#include "esp_runtime.h"
#include "lisp/features.h"

#if LISP_FEATURE_FS

static spiffs fs;
static spiffs_config fs_cfg;
static uint8_t *fs_work;
static uint8_t *fs_fds;
static uint8_t *fs_cache;
static int fs_mounted;

#define FS_WORK_SIZE   (2 * SPIFFS_PAGE_SIZE)
#define FS_FD_SIZE     (16 * 4)
#define FS_CACHE_SIZE  ((SPIFFS_PAGE_SIZE + 32) * 4)

static s32_t hal_read(u32_t addr, u32_t size, u8_t *dst)
{
    while (size) {
        uint32_t aligned = addr & ~3u;
        uint32_t off = addr & 3u;
        uint32_t word = 0xFFFFFFFF;
        if (spi_flash_read(aligned, &word, 4) != SPI_FLASH_RESULT_OK)
            return SPIFFS_ERR_INTERNAL;
        uint32_t n = 4 - off;
        if (n > size)
            n = size;
        memcpy(dst, ((uint8_t *)&word) + off, n);
        addr += n;
        dst += n;
        size -= n;
    }
    return SPIFFS_OK;
}

static s32_t hal_write(u32_t addr, u32_t size, u8_t *src)
{
    while (size) {
        uint32_t aligned = addr & ~3u;
        uint32_t off = addr & 3u;
        uint32_t n = 4 - off;
        if (n > size)
            n = size;
        uint32_t word;
        if (off != 0 || n != 4) {
            if (spi_flash_read(aligned, &word, 4) != SPI_FLASH_RESULT_OK)
                return SPIFFS_ERR_INTERNAL;
            memcpy(((uint8_t *)&word) + off, src, n);
        } else {
            memcpy(&word, src, 4);
        }
        if (spi_flash_write(aligned, &word, 4) != SPI_FLASH_RESULT_OK)
            return SPIFFS_ERR_INTERNAL;
        addr += n;
        src += n;
        size -= n;
    }
    return SPIFFS_OK;
}

static s32_t hal_erase(u32_t addr, u32_t size)
{
    for (u32_t a = addr; a < addr + size; a += 4096)
        if (spi_flash_erase_sector(a / 4096) != SPI_FLASH_RESULT_OK)
            return SPIFFS_ERR_INTERNAL;
    return SPIFFS_OK;
}

int esp_fs_init(void)
{
    fs_work = (uint8_t *)malloc(FS_WORK_SIZE);
    fs_fds = (uint8_t *)malloc(FS_FD_SIZE);
    fs_cache = (uint8_t *)malloc(FS_CACHE_SIZE);
    if (!fs_work || !fs_fds || !fs_cache)
        return -1;

    memset(&fs_cfg, 0, sizeof(fs_cfg));
    fs_cfg.phys_addr = SPIFFS_BASE;
    fs_cfg.phys_size = SPIFFS_SIZE;
    fs_cfg.phys_erase_block = 4096;
    fs_cfg.log_block_size = SPIFFS_BLOCK_SIZE;
    fs_cfg.log_page_size = SPIFFS_PAGE_SIZE;
    fs_cfg.hal_read_f = hal_read;
    fs_cfg.hal_write_f = hal_write;
    fs_cfg.hal_erase_f = hal_erase;

    memset(&fs, 0, sizeof(fs));
    s32_t r = SPIFFS_mount(&fs, &fs_cfg, fs_work, fs_fds, FS_FD_SIZE,
                          fs_cache, FS_CACHE_SIZE, NULL);
    if (r != SPIFFS_OK) {
        esp_console_printf("SPIFFS mount failed (%d), formatting...\n", (int)r);
        SPIFFS_format(&fs);
        r = SPIFFS_mount(&fs, &fs_cfg, fs_work, fs_fds, FS_FD_SIZE,
                        fs_cache, FS_CACHE_SIZE, NULL);
    }
    if (r != SPIFFS_OK) {
        esp_console_printf("SPIFFS unavailable (%d)\n", (int)r);
        return -1;
    }
    fs_mounted = 1;
    return 0;
}

/* Copy a Scheme path into a SPIFFS name buffer (exact form). */
static int fs_name(const char *path, char *buf, size_t n)
{
    size_t len = strlen(path);
    if (len >= n)
        return 0;
    memcpy(buf, path, len + 1);
    return 1;
}

/* Alternate spelling used by mkspiffs images: with/without leading '/'. */
static int fs_alt_name(const char *path, char *buf, size_t n)
{
    size_t len = strlen(path);
    if (path[0] == '/') {
        if (len - 1 >= n)
            return 0;
        memcpy(buf, path + 1, len);
        return 1;
    }
    if (len + 1 >= n)
        return 0;
    buf[0] = '/';
    memcpy(buf + 1, path, len + 1);
    return 1;
}

int lisp_plat_open(const char *path, int for_write, int append)
{
    if (!fs_mounted)
        return -1;
    char name[SPIFFS_OBJ_NAME_LEN];
    if (!fs_name(path, name, sizeof(name)))
        return -1;
    spiffs_flags flags;
    if (for_write)
        flags = SPIFFS_CREAT | SPIFFS_WRONLY |
                (append ? SPIFFS_APPEND : SPIFFS_TRUNC);
    else
        flags = SPIFFS_RDONLY;
    spiffs_file fd = SPIFFS_open(&fs, name, flags, 0);
    if (fd < 0 && !for_write) {
        char alt[SPIFFS_OBJ_NAME_LEN];
        if (fs_alt_name(path, alt, sizeof(alt)))
            fd = SPIFFS_open(&fs, alt, flags, 0);
    }
    return (int)fd;
}

int lisp_plat_read(int fd, void *buf, int len)
{
    if (!fs_mounted)
        return -1;
    s32_t r = SPIFFS_read(&fs, (spiffs_file)fd, buf, len);
    return r < 0 ? -1 : (int)r;
}

int lisp_plat_write(int fd, const void *buf, int len)
{
    if (!fs_mounted)
        return -1;
    s32_t r = SPIFFS_write(&fs, (spiffs_file)fd, (void *)buf, len);
    return r < 0 ? -1 : (int)r;
}

int lisp_plat_close(int fd)
{
    if (!fs_mounted)
        return -1;
    SPIFFS_fflush(&fs, (spiffs_file)fd);
    SPIFFS_close(&fs, (spiffs_file)fd);
    return 0;
}

int lisp_plat_unlink(const char *path)
{
    if (!fs_mounted)
        return -1;
    char name[SPIFFS_OBJ_NAME_LEN];
    if (!fs_name(path, name, sizeof(name)))
        return -1;
    if (SPIFFS_remove(&fs, name) == SPIFFS_OK)
        return 0;
    char alt[SPIFFS_OBJ_NAME_LEN];
    if (fs_alt_name(path, alt, sizeof(alt)) &&
        SPIFFS_remove(&fs, alt) == SPIFFS_OK)
        return 0;
    return -1;
}

int lisp_plat_rename(const char *from, const char *to)
{
    if (!fs_mounted)
        return -1;
    char a[SPIFFS_OBJ_NAME_LEN], b[SPIFFS_OBJ_NAME_LEN];
    if (!fs_name(from, a, sizeof(a)) || !fs_name(to, b, sizeof(b)))
        return -1;
    return SPIFFS_rename(&fs, a, b) == SPIFFS_OK ? 0 : -1;
}

long lisp_plat_size(int fd)
{
    if (!fs_mounted)
        return -1;
    spiffs_stat st;
    if (SPIFFS_fstat(&fs, (spiffs_file)fd, &st) != SPIFFS_OK)
        return -1;
    return (long)st.size;
}

int lisp_plat_list(const char *dir,
                   void (*cb)(const char *name, uint32_t size, void *ud),
                   void *ud)
{
    (void)dir;
    if (!fs_mounted)
        return -1;
    spiffs_DIR d;
    struct spiffs_dirent e;
    struct spiffs_dirent *pe;
    int n = 0;
    SPIFFS_opendir(&fs, "/", &d);
    while ((pe = SPIFFS_readdir(&d, &e)) != NULL) {
        cb((const char *)pe->name, (uint32_t)pe->size, ud);
        n++;
    }
    SPIFFS_closedir(&d);
    return n;
}

void esp_boot_fs(void)
{
    if (!fs_mounted)
        return;
    int fd = lisp_plat_open("init.scm", 0, 0);
    if (fd < 0)
        return;
    lisp_plat_close(fd);
    esp_console_printf("loading init.scm...\n");
    lisp_load_file("init.scm");
}

#else /* !LISP_FEATURE_FS: no filesystem, the platform API still exists */

int esp_fs_init(void)
{
    return -1;
}

int lisp_plat_open(const char *path, int for_write, int append)
{
    (void)path; (void)for_write; (void)append;
    return -1;
}

int lisp_plat_read(int fd, void *buf, int len)
{
    (void)fd; (void)buf; (void)len;
    return -1;
}

int lisp_plat_write(int fd, const void *buf, int len)
{
    (void)fd; (void)buf; (void)len;
    return -1;
}

int lisp_plat_close(int fd)
{
    (void)fd;
    return -1;
}

int lisp_plat_unlink(const char *path)
{
    (void)path;
    return -1;
}

int lisp_plat_rename(const char *from, const char *to)
{
    (void)from; (void)to;
    return -1;
}

long lisp_plat_size(int fd)
{
    (void)fd;
    return -1;
}

int lisp_plat_list(const char *dir,
                   void (*cb)(const char *name, uint32_t size, void *ud),
                   void *ud)
{
    (void)dir; (void)cb; (void)ud;
    return -1;
}

void esp_boot_fs(void)
{
}

#endif /* LISP_FEATURE_FS */
