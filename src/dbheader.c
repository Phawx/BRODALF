/* See dbheader.h. The bytes, all numbers little endian:
 *
 *      0  magic "BRODALF\x1a"     8  format        12  flags
 *     16  catalog id             32  save id       48  line id
 *     64  number                 72  saved, ms
 *     80  ancestors given        84  ancestors in all
 *     88  32 times line id (16), numbers sure and last (8 each), save id (16)
 *   1624  key block (96)       1720  recovery key block (96)
 *   1816  file id              1832  id of the file before it
 *   1848  sequence number      1856  page size    1860  fan
 *   1864  pages                1868  log frames folded
 *   1872  log generation       1880  log id
 *   1896  64 times what a topmost guard page must be (16)
 *   2920  zeros
 *   4032  BLAKE3 of the 4,032 bytes above
 *   4064  encrypted: BLAKE3 of the 4,064 bytes above, keyed; else zeros */
#include "dbheader.h"

#include "blake3.h"
#include "monocypher.h"
#include "pagefile.h"
#include "platform.h"

#include <string.h>

static const uint8_t MAGIC[8] = {'B', 'R', 'O', 'D', 'A', 'L', 'F', 0x1a};
enum { HASH_AT = BD_DBH_SIZE - 64, MAC_AT = BD_DBH_SIZE - 32 };

static void p32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static void p64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t g64(const uint8_t *p) { return (uint64_t)g32(p) | (uint64_t)g32(p + 4) << 32; }

static void hash_of(const uint8_t *in, uint8_t out[32])
{
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, in, HASH_AT);
    blake3_hasher_finalize(&h, out, 32);
}

static void mac_of(const uint8_t *in, const uint8_t key[32], uint8_t out[32])
{
    uint8_t k[32];
    blake3_hasher h;
    blake3_hasher_init_derive_key(&h, "BRODALF database header, format 3");
    blake3_hasher_update(&h, key, 32);
    blake3_hasher_finalize(&h, k, 32);
    blake3_hasher_init_keyed(&h, k);
    blake3_hasher_update(&h, in, MAC_AT);
    blake3_hasher_finalize(&h, out, 32);
    crypto_wipe(k, sizeof(k));
    crypto_wipe(&h, sizeof(h));
}

void bd_dbh_encode(const bd_dbheader *h, const uint8_t *key, uint8_t out[BD_DBH_SIZE])
{
    memset(out, 0, BD_DBH_SIZE);
    memcpy(out, MAGIC, 8);
    p32(out + 8, BD_DBH_FORMAT);
    p32(out + 12, h->flags);
    memcpy(out + 16, h->catalog_id, 16);
    memcpy(out + 32, h->save_id, 16);
    memcpy(out + 48, h->line_id, 16);
    p64(out + 64, h->number);
    p64(out + 72, (uint64_t)h->saved_ms);
    uint32_t n = h->n_ancestors < BD_DBH_ANCESTORS ? h->n_ancestors : BD_DBH_ANCESTORS;
    p32(out + 80, n);
    p32(out + 84, h->ancestors_total);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *a = out + 88 + 48 * i;
        memcpy(a, h->ancestor[i].line, 16);
        p64(a + 16, h->ancestor[i].sure);
        p64(a + 24, h->ancestor[i].last);
        memcpy(a + 32, h->ancestor[i].save, 16);
    }
    memcpy(out + 1624, h->key_block, 96);
    memcpy(out + 1720, h->recovery_block, 96);
    memcpy(out + 1816, h->file_id, 16);
    memcpy(out + 1832, h->prev_file_id, 16);
    p64(out + 1848, h->seq);
    p32(out + 1856, h->page_size);
    p32(out + 1860, h->fan);
    p32(out + 1864, h->n_pages);
    p32(out + 1868, h->log_frames);
    p64(out + 1872, h->log_gen);
    memcpy(out + 1880, h->log_id, 16);
    memcpy(out + 1896, h->root, sizeof(h->root));
    hash_of(out, out + HASH_AT);
    if (key) mac_of(out, key, out + MAC_AT);
}

int bd_dbh_decode(const uint8_t in[BD_DBH_SIZE], bd_dbheader *h)
{
    static const uint8_t none[32];
    memset(h, 0, sizeof(*h));
    if (memcmp(in, MAGIC, 8) != 0) return BD_DBH_NOT_OURS;
    uint8_t hash[32];
    hash_of(in, hash);
    if (memcmp(hash, in + HASH_AT, 32) != 0) return g32(in + 8) == BD_DBH_FORMAT ? BD_DBH_DAMAGED : BD_DBH_OTHER_FORMAT;
    if (g32(in + 8) != BD_DBH_FORMAT) return BD_DBH_OTHER_FORMAT;
    h->flags = g32(in + 12);
    memcpy(h->catalog_id, in + 16, 16);
    memcpy(h->save_id, in + 32, 16);
    memcpy(h->line_id, in + 48, 16);
    h->number = g64(in + 64);
    h->saved_ms = (int64_t)g64(in + 72);
    h->n_ancestors = g32(in + 80);
    h->ancestors_total = g32(in + 84);
    if (h->n_ancestors > BD_DBH_ANCESTORS || (!(h->flags & BD_DBH_ENCRYPTED) && memcmp(in + MAC_AT, none, 32) != 0))
        return BD_DBH_DAMAGED;
    for (uint32_t i = 0; i < h->n_ancestors; i++) {
        const uint8_t *a = in + 88 + 48 * i;
        memcpy(h->ancestor[i].line, a, 16);
        h->ancestor[i].sure = g64(a + 16);
        h->ancestor[i].last = g64(a + 24);
        memcpy(h->ancestor[i].save, a + 32, 16);
    }
    memcpy(h->key_block, in + 1624, 96);
    memcpy(h->recovery_block, in + 1720, 96);
    memcpy(h->file_id, in + 1816, 16);
    memcpy(h->prev_file_id, in + 1832, 16);
    h->seq = g64(in + 1848);
    h->page_size = g32(in + 1856);
    h->fan = g32(in + 1860);
    h->n_pages = g32(in + 1864);
    h->log_frames = g32(in + 1868);
    h->log_gen = g64(in + 1872);
    memcpy(h->log_id, in + 1880, 16);
    memcpy(h->root, in + 1896, sizeof(h->root));
    return BD_DBH_OK;
}

int bd_dbh_check_key(const uint8_t in[BD_DBH_SIZE], const uint8_t key[32])
{
    uint8_t mac[32];
    mac_of(in, key, mac);
    int bad = crypto_verify32(mac, in + MAC_AT);
    crypto_wipe(mac, sizeof(mac));
    return bad ? BD_DBH_KEY_WRONG : BD_DBH_OK;
}

int bd_dbh_read(const char *path, bd_dbheader *out)
{
    memset(out, 0, sizeof(*out));
    /* On POSIX, closing any descriptor of a file drops the locks this
     * process holds on it. */
    if (bd_pf_header_if_open(path, out)) return BD_DBH_OK;
    FILE *f = bd_fopen_own(path);
    if (!f) return BD_DBH_CANNOT_READ;
    uint8_t buf[2 * BD_DBH_SIZE];
    size_t n = fread(buf, 1, sizeof(buf), f);
    int bad = ferror(f);
    fclose(f);
    if (bad) return BD_DBH_CANNOT_READ;
    if (n < sizeof(buf)) memset(buf + n, 0, sizeof(buf) - n);
    bd_dbheader b;
    int ra = bd_dbh_decode(buf, out), rb = bd_dbh_decode(buf + BD_DBH_SIZE, &b);
    if (ra == BD_DBH_OK && (out->flags & BD_DBH_PACKED)) return ra;
    if (rb != BD_DBH_OK || (ra == BD_DBH_OK && out->seq > b.seq)) return ra == BD_DBH_NOT_OURS && rb == BD_DBH_DAMAGED ? rb : ra;
    *out = b;
    return BD_DBH_OK;
}

/* Is the save that a's file is part of what h's file came from? */
static int came_from(const bd_dbheader *h, const bd_dbheader *a)
{
    static const uint8_t none[16];
    for (uint32_t i = 0; i < h->n_ancestors; i++) {
        const bd_dbh_ancestor *x = &h->ancestor[i];
        if (memcmp(x->line, a->line_id, 16) != 0) continue;
        if (a->number <= x->sure) return 1;
        if (a->number == x->last && (memcmp(x->save, a->save_id, 16) == 0 || memcmp(x->save, none, 16) == 0)) return 1;
    }
    return 0;
}

int bd_dbh_order(const bd_dbheader *a, const bd_dbheader *b)
{
    if (memcmp(a->catalog_id, b->catalog_id, 16) != 0) return BD_DBH_APART;
    if (memcmp(a->line_id, b->line_id, 16) == 0) {
        if (a->number != b->number) return a->number < b->number ? BD_DBH_OLDER : BD_DBH_NEWER;
        /* One number saved twice: the file was copied and both were used. */
        return memcmp(a->save_id, b->save_id, 16) == 0 ? BD_DBH_SAME : BD_DBH_APART;
    }
    if (came_from(b, a)) return BD_DBH_OLDER;
    if (came_from(a, b)) return BD_DBH_NEWER;
    return BD_DBH_APART;
}
