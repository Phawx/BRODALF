/* What contents look like: text, a type that is known by its mark, or neither;
 * and whether what follows is as it begins. Kept with each version
 * (versions.looks), as the file is read anyway for its checksum: files that
 * were text or pictures and are neither any more, many at a time, were
 * encrypted (changes.c), while a tagger, a photo editor, a build or
 * a git checkout leaves each with its type.
 *
 * Much ransomware leaves the first bytes of a file as they were, or encrypts
 * only parts of it. So the mark of a type alone says little: the file is
 * followed from its mark on, as it goes by (bd_follow_feed), from one place where
 * its type has something certain to the next: a JPEG's segments and the bytes
 * after each FF, the chunks of a PNG with their checksums, a ZIP's entries, the
 * boxes of a film. What lies between (a film's picture data, what a ZIP holds)
 * is as random as what is encrypted, and is not told: a file with much of that is
 * known, not whole. Of text, and of what has no mark, some blocks are looked at
 * beyond the first.
 *
 * It is broken only where something certain is missing and noise is in its
 * place. A type written in an odd way, or a file cut short, is neither. */
#include "internal.h"

#include <stddef.h>
#include <string.h>

static BD_THREAD_LOCAL int t_looks;

void bd_looks_set(int looks) { t_looks = looks; }
int bd_looks_last(void) { return t_looks; }

/* How a type is followed; T_NONE: it is not. */
enum { T_NONE = 0, T_JPEG, T_PNG, T_GIF, T_TIFF, T_ZIP, T_PDF, T_OLE, T_SQLITE, T_BOX, T_RIFF, T_ID3, T_FLAC, T_OGG, T_MKV, T_7Z, T_GZIP, T_BZIP, T_XZ, T_PSD, T_ASF, T_SOUND, T_BMP, T_MZ };
typedef struct { uint8_t at, len; char mark[9]; uint8_t type; } mark;
static const mark MARKS[] = {
    {0, 3, "\xFF\xD8\xFF", T_JPEG}, {0, 4, "\x89PNG", T_PNG}, {0, 4, "GIF8", T_GIF}, {0, 4, "II*\0", T_TIFF}, {0, 4, "MM\0*", T_TIFF}, {0, 4, "IIRO", T_TIFF}, {0, 4, "IIU\0", T_TIFF}, {0, 4, "FUJI", 0},
    {0, 4, "8BPS", T_PSD}, {0, 2, "\xFF\x0A", 0}, {0, 4, "\0\0\1\0", 0}, {0, 8, "\0\0\0\x0CjP  ", T_BOX}, {0, 8, "\0\0\0\x0CJXL ", T_BOX}, {0, 4, "%!PS", 0},
    {0, 4, "PK\3\4", T_ZIP}, {0, 4, "PK\5\6", 0}, {0, 4, "PK\7\x08", 0}, {0, 6, "7z\xBC\xAF\x27\x1C", T_7Z}, {0, 4, "Rar!", 0}, {0, 3, "\x1F\x8B\x08", T_GZIP}, {0, 2, "\x1F\x9D", 0}, {0, 3, "BZh", T_BZIP}, {0, 6, "\xFD" "7zXZ\0", T_XZ}, {0, 4, "\x28\xB5\x2F\xFD", 0},
    {0, 4, "\x04\x22\x4D\x18", 0}, {0, 4, "MSCF", 0}, {0, 4, "LZIP", 0}, {0, 5, "\x5D\0\0\x80\0", 0}, {0, 5, "\x5D\0\0\0\x04", 0}, {0, 2, "\x78\x01", 0}, {0, 2, "\x78\x5E", 0}, {0, 2, "\x78\x9C", 0}, {0, 2, "\x78\xDA", 0},
    {0, 5, "%PDF-", T_PDF}, {0, 8, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", T_OLE}, {0, 4, "!BDN", 0}, {0, 4, "ITSF", 0}, {0, 6, "SQLite", T_SQLITE}, {4, 8, "Standard", 0},
    {0, 3, "ID3", T_ID3}, {0, 4, "fLaC", T_FLAC}, {0, 4, "OggS", T_OGG}, {0, 4, "RIFF", T_RIFF}, {0, 4, "FORM", 0}, {0, 4, "MThd", 0}, {0, 4, "MAC ", 0}, {0, 4, "wvpk", 0}, {0, 4, "ADIF", 0},
    {4, 4, "ftyp", T_BOX}, {4, 4, "moov", T_BOX}, {4, 4, "mdat", T_BOX}, {4, 4, "wide", T_BOX}, {4, 4, "free", T_BOX}, {0, 4, "\x1A\x45\xDF\xA3", T_MKV}, {0, 4, "\x30\x26\xB2\x75", T_ASF}, {0, 3, "FLV", 0},
    {0, 4, "\0\0\1\xBA", 0}, {0, 4, "\0\0\1\xB3", 0}, {0, 4, ".RMF", 0},
    {0, 2, "MZ", T_MZ}, {0, 4, "\x7F" "ELF", 0}, {0, 4, "\xCA\xFE\xBA\xBE", 0}, {0, 4, "\xCF\xFA\xED\xFE", 0}, {0, 4, "\xCE\xFA\xED\xFE", 0}, {0, 4, "\0asm", 0}, {0, 7, "!<arch>", 0},
    {0, 4, "wOFF", 0}, {0, 4, "wOF2", 0}, {0, 4, "OTTO", 0}, {0, 5, "\0\1\0\0\0", 0}, {0, 4, "PACK", 0}, {0, 4, "DIRC", 0}, {0, 4, "\xFFtOc", 0},
    {0, 6, "BRDLFE", 0}, {0, 6, "BRODAL", 0}, {0, 4, "\x03\xD9\xA2\x9A", 0}, /* KeePass */
    /* What converters and exporters write that is as random as noise behind its first bytes. */
    {0, 8, "AT&TFORM", 0}, {0, 4, "TTA1", 0}, {0, 4, "MPCK", 0}, {0, 3, "MP+", 0}, {0, 4, "OFR ", 0}, {0, 4, "caff", 0}, {0, 5, "#!AMR", 0}, {0, 4, "BPG\xFB", 0}, {0, 4, "FLIF", 0}, {0, 4, "qoif", 0},
    {0, 4, "\x76\x2F\x31\x01", 0}, {0, 4, "FWS\x0A", 0}, {0, 3, "CWS", 0}, {0, 3, "ZWS", 0}, {0, 4, "FOVb", 0}, {0, 4, "\x89HDF", 0}, {0, 4, "PAR1", 0}, {0, 4, "GGUF", 0},
    {0, 8, "MSWIM\0\0\0", 0}, {0, 8, "vhdxfile", 0}, {0, 4, "KDMV", 0}, {0, 4, "QFI\xFB", 0}, {0, 4, "LRZI", 0}, {0, 4, "7kSt", 0}, {0, 4, "ArC\1", 0}, {7, 7, "**ACE**", 0}, {2, 3, "-lh", 0}, {0, 5, "StuffIt", 0},
    {0, 4, "hsqs", 0}, {0, 4, "xar!", 0}, {0, 4, "Cr24", 0}, {0, 4, "\xED\xAB\xEE\xDB", 0}, {0, 8, "mozLz40\0", 0}, {0, 8, "bplist00", 0},
};

/* Text in UTF-8, or in an older 8-bit code: no control characters but those of
 * lines and pages, and not mostly bytes over 127, unless they are UTF-8. */
static int is_text(const uint8_t *p, size_t n)
{
    size_t odd = 0, high = 0, bad = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (c >= 0x80) high++;
        else if ((c < 0x20 && !(c >= 8 && c <= 13) && c != 0x1A && c != 0x1B) || c == 0x7F) odd++;
    }
    if (odd > n / 512) return 0;
    for (size_t i = 0; i < n && high;) {
        uint8_t c = p[i];
        size_t k = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
        size_t j = 1;
        while (k < 9 && j <= k && i + j < n && (p[i + j] & 0xC0) == 0x80) j++;
        if (k == 9 || (j <= k && i + j < n)) bad++; /* cut at the end is no fault */
        i += k == 9 ? 1 : j;
    }
    return !high || bad * 100 < high || high * 10 < n * 3 || n >= 256;
}

/* MP3 and AAC without a tag: eleven bits set, a layer, and a bit rate and a
 * sample rate that there are. How long that frame is, after which the next
 * begins alike; 0: neither of them. */
static size_t sound_frame(const uint8_t *p, size_t n)
{
    static const uint16_t RATES[2][16] = {{0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}, {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}};
    static const uint16_t HZ[4] = {441, 480, 320, 1}; /* hundreds, of MPEG 1; half of it for MPEG 2, a quarter for 2.5 */
    if (n < 6 || p[0] != 0xFF) return 0;
    if (p[1] == 0xF1 || p[1] == 0xF9) return (p[2] & 0x3C) < 0x34 ? ((size_t)(p[3] & 3) << 11 | (size_t)p[4] << 3 | p[5] >> 5) : 0;
    if ((p[1] != 0xFB && p[1] != 0xFA && p[1] != 0xF3 && p[1] != 0xF2 && p[1] != 0xE3 && p[1] != 0xE2) || p[2] < 0x10 || p[2] >= 0xF0 || (p[2] & 0x0C) == 0x0C || (p[3] & 3) == 2) return 0;
    int one = p[1] >= 0xFA;
    size_t rate = RATES[one][p[2] >> 4], hz = HZ[p[2] >> 2 & 3];
    return (p[1] < 0xF0 ? 2880 : 1440) * rate / hz + (p[2] >> 1 & 1);
}


/* Every byte as often as any other, as encryption leaves it: the sum of
 * (count - expected)^2 / expected is about 255 then, and far more for
 * anything that has a structure. */
static int is_noise(const uint8_t *p, size_t n)
{
    uint16_t count[4][256] = {{0}}; /* a block at most; in four, as the same byte again and again is slow in one */
    double expect = (double)n / 256, off = 0;
    size_t i = 0;
    if (n < 32) return 0;
    for (; i + 4 <= n; i += 4) {
        count[0][p[i]]++;
        count[1][p[i + 1]]++;
        count[2][p[i + 2]]++;
        count[3][p[i + 3]]++;
    }
    for (; i < n; i++) count[0][p[i]]++;
    for (int b = 0; b < 256; b++) {
        const double each = (double)(count[0][b] + count[1][b] + count[2][b] + count[3][b]) - expect;
        off += each * each / expect;
    }
    return off < 400;
}

/* Text, with noise written over pieces of it from 16 bytes on, which is too little of each for
 * is_noise. In cells of 16 bytes: a quarter of them or more are text throughout, or the first 128 bytes; and of the
 * others the bytes that no text has come each as often as any other. What a program writes among
 * text (lengths, zeros, short codes) has a few of them again and again. */
static int is_pieced(const uint8_t *p, size_t n)
{
    enum { CELL = 16, MOST = 256 - 98 }; /* bytes that no ASCII text has */
    uint16_t count[256] = {0};
    size_t text = 0, cells = 0, odd = 0, begins = 0;
    int bins = 0;
    for (size_t i = 0; i + CELL <= n; i += CELL, cells++) {
        int in = 0, high = 0;
        for (size_t k = 0; k < CELL; k++) {
            const uint8_t c = p[i + k];
            if (c >= 0x80) high++;
            else if ((c < 0x20 && c != 9 && c != 10 && c != 13) || c == 0x7F) in++;
        }
        if (!in && (!high || is_text(p + i, CELL))) {
            begins += text == cells;
            text++;
            continue;
        }
        for (size_t k = 0; k < CELL; k++) {
            const uint8_t c = p[i + k];
            if (c >= 0x80 || (c < 0x20 && c != 9 && c != 10 && c != 13) || c == 0x7F) {
                count[c]++;
                odd++;
            }
        }
    }
    if (odd < 40 || (text * 4 < cells && begins < 8)) return 0;
    const double expect = (double)odd / MOST;
    double off = 0;
    for (int b = 0; b < 256; b++) {
        if (b >= 0x20 && b < 0x7F) continue;
        if (b == 9 || b == 10 || b == 13) continue;
        const double each = (double)count[b] - expect;
        off += each * each / expect;
        bins++;
    }
    /* About as much as there are of those bytes; for few of them it varies more. */
    const double vary = (double)bins * (2 + 1 / expect), over = off - bins;
    return over < 0 || over * over < 25 * vary;
}

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return be16(p) << 16 | be16(p + 2); }
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[1] << 8 | p[0]; }
static uint32_t le32(const uint8_t *p) { return le16(p + 2) << 16 | le16(p); }
static int64_t le64(const uint8_t *p) { return (int64_t)((uint64_t)le32(p + 4) << 32 | le32(p)); }
static int64_t be64(const uint8_t *p) { return (int64_t)((uint64_t)be32(p) << 32 | be32(p + 4)); }
static int printable(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) if ((p[i] < 0x20 || p[i] > 0x7E) && p[i] != 0xA9) return 0;
    return 1;
}
static int zeros(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) if (p[i]) return 0;
    return 1;
}

/* The checksum of a PNG's chunks. */
static BD_THREAD_LOCAL uint32_t t_crc[8][256];
static uint32_t crc_more(uint32_t c, const uint8_t *p, size_t n)
{
    if (!t_crc[0][1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t x = i;
            for (int k = 0; k < 8; k++) x = x & 1 ? x >> 1 ^ 0xEDB88320u : x >> 1;
            t_crc[0][i] = x;
        }
        for (int t = 1; t < 8; t++)
            for (int i = 0; i < 256; i++) t_crc[t][i] = t_crc[t - 1][i] >> 8 ^ t_crc[0][t_crc[t - 1][i] & 255];
    }
    for (; n >= 8; p += 8, n -= 8) {
        uint32_t a = c ^ le32(p), b = le32(p + 4);
        c = t_crc[7][a & 255] ^ t_crc[6][a >> 8 & 255] ^ t_crc[5][a >> 16 & 255] ^ t_crc[4][a >> 24] ^
            t_crc[3][b & 255] ^ t_crc[2][b >> 8 & 255] ^ t_crc[1][b >> 16 & 255] ^ t_crc[0][b >> 24];
    }
    while (n--) c = c >> 8 ^ t_crc[0][(c ^ *p++) & 255];
    return c;
}

/* ---- Along a file ------------------------------------------------------------
 *
 * What is to be looked at next lies at want: need bytes, or with scan the next
 * byte that is scan_for from there on, and need bytes from it. Those go to the
 * type's function (kind says which part of it), which says what comes next: place()
 * for a place further on, of which there may be several, the first comes first. */
enum { WALKS = 0, WHOLE_TO_THE_END, ODD, BROKEN };
enum { FAR = 512 }; /* a longer stretch of which nothing was told, or a quarter of the file, may have been encrypted */
enum { K_NEXT = 0, K_NAME, K_SIG, K_DATA, K_SEGMENT, K_IFD, K_IFD_ALL, K_JPEG_AT, K_FAT, K_ROOT, K_PAGES, K_ILOC, K_ITEM, K_FRAME, K_AGAIN, K_NOISE };

static void place(bd_follow *l, int64_t at, size_t need, int kind)
{
    int i = l->n_places;
    if (at < l->done || need > BD_LOOKS_HEAD) return; /* it went by */
    if (i == BD_FOLLOW_PLACES) {
        if (l->place[i - 1].at <= at) return;
        i--;
    } else {
        l->n_places++;
    }
    for (; i > 0 && l->place[i - 1].at > at; i--) l->place[i] = l->place[i - 1];
    l->place[i].at = at;
    l->place[i].need = (uint16_t)need;
    l->place[i].kind = (uint8_t)kind;
}

static void scan(bd_follow *l, int64_t from, int byte, size_t need, int kind)
{
    place(l, from, need, kind);
    if (l->n_places) l->place[0].scan = 1;
    l->scan_for = (uint8_t)byte;
}

/* Something certain is missing at `at`: broken when noise is there, else odd. */
static void missing(bd_follow *l, int64_t at)
{
    l->n_places = 0;
    memset(l->place, 0, sizeof(l->place));
    l->broken_at = at;
    place(l, l->done, BD_LOOKS_HEAD, K_NOISE);
}

static void ends(bd_follow *l, int how)
{
    l->n_places = 0;
    l->walk = how;
}

/* The byte at offset at of the file, one of the last that went by, or of the piece now. */
static int byte_before(const bd_follow *l, int64_t at)
{
    int64_t i = at - (l->pos - (int64_t)l->n_tail);
    if (at >= l->pos) return at - l->pos < (int64_t)l->n_now ? l->now[at - l->pos] : -1;
    return i >= 0 ? l->tail[i] : -1;
}

static void jpeg_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (n < 2) return;
    if (kind == K_DATA) { /* after a FF among the picture's data */
        const int c = p[1];
        if (c == 0 || (c >= 0xD0 && c <= 0xD7)) {
            scan(l, at + 2, 0xFF, 2, K_DATA);
        } else if (c == 0xFF) {
            scan(l, at + 1, 0xFF, 2, K_DATA);
        } else if (!l->faults && c == 0xD9) {
            l->over = 1; /* another picture may follow, a small one or one of more colours */
            place(l, at + 2, 8, K_NEXT);
        } else if (!l->faults && (c == 0xC4 || (c >= 0xDA && c <= 0xDD) || c == 0xFE || (c >= 0xE0 && c <= 0xEF))) {
            place(l, at, 8, K_NEXT);
        } else if (++l->faults >= 4) {
            ends(l, BROKEN);
        } else {
            scan(l, at + 1, 0xFF, 2, K_DATA);
        }
        return;
    }
    if (n < 8) return;
    if (l->over && (p[0] != 0xFF || p[1] != 0xD8)) {
        ends(l, WHOLE_TO_THE_END);
        return;
    }
    l->over = 0;
    if (p[0] != 0xFF || (p[1] < 0xC0 && p[1] != 1)) {
        missing(l, at);
    } else if (p[1] == 0xFF) {
        place(l, at + 1, 8, K_NEXT);
    } else if (p[1] == 1 || (p[1] >= 0xD0 && p[1] <= 0xD8)) {
        place(l, at + 2, 8, K_NEXT);
    } else if (p[1] == 0xD9) {
        ends(l, WHOLE_TO_THE_END);
    } else if (be16(p + 2) < 2) {
        missing(l, at);
    } else if (p[1] == 0xF7) {
        ends(l, ODD); /* JPEG-LS, which marks its data in another way */
    } else {
        const int64_t after = at + 2 + be16(p + 2);
        /* The first part says what it is; each other one is there where the one before ends. */
        if (at > 2 || memcmp(p + 4, "JFIF", 4) == 0 || memcmp(p + 4, "Exif", 4) == 0 || memcmp(p + 4, "http", 4) == 0) l->steps++;
        if (p[1] == 0xDA) l->since = after;
        if (p[1] == 0xDA) scan(l, after, 0xFF, 2, K_DATA);
        else place(l, after, 8, K_NEXT);
    }
}

static void png_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n)
{
    const uint8_t *head = p + n - 8;
    if (n < 8) return;
    if (at > 8 && be32(p) != ~l->crc) {
        missing(l, at);
        return;
    }
    const int64_t data = at + (int64_t)n, len = be32(head);
    if (len > INT32_MAX || !printable(head + 4, 4) || (at == 8 && (len != 13 || memcmp(head + 4, "IHDR", 4) != 0))) {
        missing(l, at);
        return;
    }
    l->steps++;
    if (memcmp(head + 4, "IEND", 4) == 0) {
        ends(l, WHOLE_TO_THE_END);
        return;
    }
    l->crc = crc_more(~0u, head + 4, 4);
    l->crc_at = data;
    l->crc_end = data + len;
    place(l, data + len, 12, K_NEXT);
}

static void gif_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_SIG) {
        if (n < 13) return;
        if ((memcmp(p, "GIF87a", 6) != 0 && memcmp(p, "GIF89a", 6) != 0)) missing(l, at);
        else {
            l->steps++;
            place(l, 13 + (p[10] & 0x80 ? 3 << ((p[10] & 7) + 1) : 0), 10, K_NEXT);
        }
    } else if (kind == K_DATA) { /* blocks, up to one of no length */
        if (n) place(l, at + 1 + p[0], p[0] ? 1 : 10, p[0] ? K_DATA : K_NEXT);
    } else if (n && p[0] == 0x3B) {
        ends(l, WHOLE_TO_THE_END);
    } else if (n >= 2 && p[0] == 0x21 && (p[1] >= 0xF9 || p[1] == 1)) {
        place(l, at + 2, 1, K_DATA);
    } else if (n >= 10 && p[0] == 0x2C) {
        place(l, at + 11 + (p[9] & 0x80 ? 3 << ((p[9] & 7) + 1) : 0), 1, K_DATA);
    } else if (n >= 10 || (n && p[0] != 0x21 && p[0] != 0x2C)) {
        if (n && !p[0]) place(l, at + 1, 10, K_NEXT);
        else missing(l, at);
    }
}

/* TIFF, and what most cameras write their raw pictures as: lists of entries,
 * each with where another begins. */
static void tiff_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
#define T16(q) (l->little ? le16(q) : be16(q))
#define T32(q) (l->little ? le32(q) : be32(q))
    if (kind == K_SIG) {
        if (n < 8) return;
        l->little = p[0] == 'I';
        const int64_t first = T32(p + 4);
        if (first < 8) missing(l, at);
        else place(l, first, 14, K_IFD);
    } else if (kind == K_JPEG_AT) {
        if (n >= 2 && be16(p) != 0xFFD8) missing(l, at);
        else if (n >= 2) l->steps++;
    } else if (kind == K_IFD) {
        if (n < 14) return;
        const uint32_t count = T16(p), type = T16(p + 4);
        if (!count || count > 4096 || !type || type > 18) missing(l, at);
        else if (2 + 12 * (size_t)count + 4 <= BD_LOOKS_HEAD) place(l, at, 2 + 12 * (size_t)count + 4, K_IFD_ALL);
        else l->steps++;
    } else if (n >= 2 && n >= 2 + 12 * (size_t)T16(p) + 4) {
        const uint32_t count = T16(p);
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *e = p + 2 + 12 * i;
            if (!T16(e + 2) || T16(e + 2) > 18) {
                missing(l, at);
                return;
            }
        }
        l->steps++;
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *e = p + 2 + 12 * i;
            const uint32_t tag = T16(e), v = T32(e + 8);
            if (tag == 0x8769 || (tag == 0x14A && T32(e + 4) == 1)) place(l, v, 14, K_IFD);
            if (tag == 0x201) place(l, v, 2, K_JPEG_AT);
        }
        if (T32(p + 2 + 12 * count)) place(l, T32(p + 2 + 12 * count), 14, K_IFD);
    }
#undef T16
#undef T32
}

static void zip_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_DATA) { /* the end of an entry whose size stands behind it */
        if (n < 4) return;
        if (memcmp(p, "PK\7\x08", 4) == 0 && n >= 12 && (int64_t)le32(p + 8) == ((at - l->since) & 0xFFFFFFFF)) {
            if (at - l->since > l->untold) l->untold = at - l->since;
            scan(l, at + 16, 'P', 16, K_SIG);
        }
        else if (memcmp(p, "PK\3\4", 4) == 0 || memcmp(p, "PK\1\2", 4) == 0) {
            if (at - l->since > l->untold) l->untold = at - l->since;
            place(l, at, 4, K_NEXT);
        } else {
            scan(l, at + 1, 'P', 16, K_DATA);
        }
        return;
    }
    if (kind == K_SIG) { /* what follows an entry's data: 12, 16 or 24 bytes, then the next */
        if (n >= 4 && p[1] == 'K' && p[2] != 7) place(l, at, 4, K_NEXT);
        else scan(l, at + 1, 'P', 16, K_SIG);
        return;
    }
    if (n < 4) return;
    if (memcmp(p, "PK\3\4", 4) == 0) {
        if (n < 30) {
            place(l, at, 30, K_NEXT);
            return;
        }
        const uint32_t method = le16(p + 8), name = le16(p + 26), extra = le16(p + 28), flags = le16(p + 6), size = le32(p + 18);
        if (p[4] > 63 || p[5] > 30 || (method > 20 && method != 93 && (method < 95 || method > 99)) || name > 2048 || extra > 32768) {
            missing(l, at);
            return;
        }
        l->steps++;
        l->since = at + 30 + name + extra;
        if (size == 0xFFFFFFFF || (flags & 8 && !size)) scan(l, l->since, 'P', 16, K_DATA);
        else if (flags & 8) scan(l, l->since + size, 'P', 16, K_SIG);
        else place(l, l->since + size, 4, K_NEXT);
    } else if (memcmp(p, "PK\1\2", 4) == 0) {
        if (n < 46) place(l, at, 46, K_NEXT);
        else place(l, at + 46 + le16(p + 28) + le16(p + 30) + le16(p + 32), 4, K_NEXT);
    } else if (memcmp(p, "PK\6\6", 4) == 0) {
        if (n < 12) place(l, at, 12, K_NEXT);
        else if (le64(p + 4) >= 0 && le64(p + 4) < 65536) place(l, at + 12 + le64(p + 4), 4, K_NEXT);
    } else if (memcmp(p, "PK\6\7", 4) == 0) {
        place(l, at + 20, 4, K_NEXT);
    } else if (memcmp(p, "PK\5\6", 4) == 0) {
        ends(l, WHOLE_TO_THE_END);
    } else {
        missing(l, at);
    }
}

/* The words around each stream take turns. */
static void pdf_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_SIG) {
        if (n < 8) return;
        if (p[5] < '1' || p[5] > '9' || p[6] != '.' || p[7] < '0' || p[7] > '9') {
            missing(l, at);
            return;
        }
        l->steps++;
        l->since = 0;
        scan(l, 8, 's', 7, K_DATA);
        return;
    }
    if (n == 7 && memcmp(p, "stream", 6) == 0) {
        const int end = byte_before(l, at - 3) == 'e' && byte_before(l, at - 2) == 'n' && byte_before(l, at - 1) == 'd';
        int64_t i = at - 1;
        while (i > at - 8 && (byte_before(l, i) == '\r' || byte_before(l, i) == '\n' || byte_before(l, i) == ' ')) i--;
        if (end || ((p[6] == '\r' || p[6] == '\n' || p[6] == ' ') && byte_before(l, i) == '>')) {
            if (end != (l->since != 0)) l->faults++;
            else if (end && at - l->since > l->untold) l->untold = at - l->since;
            l->since = end ? 0 : at;
        }
    }
    scan(l, at + 1, 's', 7, K_DATA);
}

/* Word, Excel and PowerPoint of old, and mails of Outlook. */
static void ole_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_SIG) {
        if (n < 80) return;
        if (be16(p + 28) != 0xFEFF || (p[30] != 9 && p[30] != 12) || p[31] || p[32] != 6 || p[33]) {
            missing(l, at);
            return;
        }
        l->steps++;
        const uint32_t root = le32(p + 48), fat = le32(p + 76);
        if (root < 0x00FFFFFF) place(l, ((int64_t)root + 1) << p[30], 8, K_ROOT);
        if (fat < 1u << (p[30] - 2)) place(l, (((int64_t)fat + 1) << p[30]) + 4 * (int64_t)fat, 4, K_FAT);
    } else if (kind == K_ROOT) {
        if (n >= 8 && (p[1] || p[3] || !p[0] || !p[2])) missing(l, at);
        else if (n >= 8) l->steps++;
    } else {
        if (n >= 4 && le32(p) != 0xFFFFFFFD) missing(l, at);
        else if (n >= 4) l->steps++;
    }
}

/* Each page of a database begins with what it is, or with the number of another. */
static void sqlite_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_SIG) {
        if (n < 24) return;
        const uint32_t page = be16(p + 16) == 1 ? 65536 : be16(p + 16);
        if (memcmp(p, "SQLite format 3", 16) != 0 || page < 512 || (page & (page - 1)) || p[18] > 2 || p[19] > 2 || p[21] != 64 || p[22] != 32 || p[23] != 32) {
            missing(l, at);
            return;
        }
        l->steps++;
        l->since = page;
        place(l, page, 4, K_PAGES);
        return;
    }
    if (n < 4) return;
    if (p[0] > 5 && p[0] != 10 && p[0] != 13 && ++l->faults >= 2) {
        ends(l, BROKEN);
        return;
    }
    place(l, at + l->since, 4, K_PAGES);
}

/* MP4, MOV, M4A, HEIC, JPEG 2000: boxes in boxes. */
static void box_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_ITEM) { /* a picture of a HEIC: its first part and how long that is */
        if (n >= 8 && be32(p) > 0x00FFFFFF && be16(p) != 0xFFD8 && !printable(p, 8)) missing(l, at);
        return;
    }
    if (kind == K_ILOC) {
        /* Where the pictures lie: items, each with parts. */
        if (n < 16) return;
        const int ver = p[8], off = p[12] >> 4, len = p[12] & 15, base = p[13] >> 4, idx = ver ? p[13] & 15 : 0;
        size_t i = ver < 2 ? 16 : 18;
        uint32_t items = ver < 2 ? be16(p + 14) : n >= 18 ? be32(p + 14) : 0;
        int64_t first = 0, last = 0;
        if (ver > 2 || (off != 4 && off != 0) || (len != 4 && len != 8 && len) || (base != 4 && base) || (idx != 4 && idx)) return;
        for (; items; items--) {
            const size_t head = (ver == 2 ? 4 : 2) + (ver ? 2 : 0) + 2 + (size_t)base + 2;
            if (i + head > n) break;
            const int inside = ver && (p[i + (ver == 2 ? 5 : 3)] & 15);
            const int64_t from = base ? be32(p + i + head - 2 - 4) : 0;
            const uint32_t parts = be16(p + i + head - 2);
            i += head;
            if (parts && i + (size_t)idx + (size_t)off <= n && !inside) {
                const int64_t where = from + (off ? be32(p + i + idx) : 0);
                if (!first || where < first) first = where;
                if (where > last) last = where;
            }
            i += parts * (size_t)(idx + off + len);
        }
        if (first) place(l, first, 8, K_ITEM);
        if (last > first) place(l, last, 8, K_ITEM);
        return;
    }
    if (n < 8) return;
    int64_t size = be32(p), head = 8;
    if (n < 16 && size == 1) {
        place(l, at, 16, K_NEXT);
        return;
    }
    if (size == 1) {
        size = be64(p + 8);
        head = 16;
    }
    if (!printable(p + 4, 4) || (size && size < head)) {
        if (size == 0 && zeros(p, 8)) ends(l, ODD);
        else missing(l, at);
        return;
    }
    if (!at && memcmp(p + 4, "ftyp", 4) == 0) {
        if (size > 4096 || n < 12 || !printable(p + 8, 4)) {
            missing(l, at);
            return;
        }
        l->pictures = memcmp(p + 8, "hei", 3) == 0 || memcmp(p + 8, "hev", 3) == 0 || memcmp(p + 8, "mif1", 4) == 0;
    }
    l->steps++;
    if (!size) { /* up to the end */
        l->untold = INT64_MAX;
        ends(l, WHOLE_TO_THE_END);
        return;
    }
    static const char *const in[] = {"moov", "trak", "mdia", "minf", "stbl"};
    for (size_t i = 0; i < sizeof(in) / sizeof(in[0]); i++)
        if (memcmp(p + 4, in[i], 4) == 0) {
            place(l, at + head, 8, K_NEXT);
            return;
        }
    if (l->pictures && memcmp(p + 4, "meta", 4) == 0) {
        place(l, at + head + 4, 8, K_NEXT);
        return;
    }
    if (l->pictures && memcmp(p + 4, "iloc", 4) == 0) place(l, at, size < BD_LOOKS_HEAD ? (size_t)size : BD_LOOKS_HEAD, K_ILOC);
    if (size > INT64_MAX - at) ends(l, ODD);
    else place(l, at + size, 8, K_NEXT);
}

/* WAV, AVI, WebP. */
static void riff_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_SIG) {
        if (n < 12) return;
        if (!printable(p + 8, 4)) {
            missing(l, at);
            return;
        }
        l->steps++;
        l->since = 8 + (int64_t)le32(p + 4); /* where it ends */
        l->wave = memcmp(p + 8, "WAVE", 4) == 0;
        place(l, 12, 8, K_NEXT);
        return;
    }
    if (n < 8) return;
    if (at >= l->since) {
        ends(l, WHOLE_TO_THE_END);
        return;
    }
    if (!printable(p, 4)) {
        missing(l, at);
        return;
    }
    l->steps++;
    const int64_t size = le32(p + 4);
    if (l->wave && memcmp(p, "fmt ", 4) == 0) {
        if (n < 24) {
            place(l, at, 24, K_NEXT);
            return;
        }
        l->plain = (le16(p + 8) == 1 && le16(p + 22) >= 16) || le16(p + 8) == 3;
    }
    if (memcmp(p, "LIST", 4) == 0 && n < 12) place(l, at, 12, K_NEXT);
    else if (memcmp(p, "LIST", 4) == 0 && (memcmp(p + 8, "movi", 4) == 0 || memcmp(p + 8, "rec ", 4) == 0)) place(l, at + 12, 8, K_NEXT);
    else place(l, at + 8 + size + (size & 1), 8, K_NEXT);
}

/* MP3 and AAC: frame after frame, and what players put before and after them. */
static void sound_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_SIG) {
        if (n < 10) return;
        if (p[3] < 2 || p[3] > 4 || p[4] == 0xFF || p[5] & 15 || (p[6] | p[7] | p[8] | p[9]) & 0x80) {
            missing(l, at);
            return;
        }
        l->steps++;
        place(l, at + 10 + ((int64_t)p[6] << 21 | (int64_t)p[7] << 14 | (int64_t)p[8] << 7 | p[9]) + (p[5] & 16 ? 10 : 0), 6, K_FRAME);
        return;
    }
    if (kind == K_AGAIN) { /* films and radio cut to pieces: does it go on nearby? */
        for (size_t i = 0; i + 8 < n; i++) {
            size_t len = p[i] == 0xFF ? sound_frame(p + i, n - i) : 0;
            if (len && i + len + 2 <= n && p[i + len] == 0xFF && p[i + len + 1] == p[i + 1]) {
                place(l, at + (int64_t)i, 6, K_FRAME);
                return;
            }
        }
        l->broken_at = at;
        ends(l, is_noise(p, n) ? BROKEN : ODD);
        return;
    }
    if (n < 6) return;
    const size_t len = sound_frame(p, n);
    if (len) {
        l->steps++;
        place(l, at + (int64_t)len, 6, K_FRAME);
    } else if (memcmp(p, "fLaC", 4) == 0 && l->steps < 3) {
        l->type = T_FLAC;
        place(l, at + 4, 4, K_NEXT);
    } else if (memcmp(p, "ID3", 3) == 0) {
        place(l, at, 10, K_SIG);
    } else if (memcmp(p, "TAG", 3) == 0 || memcmp(p, "APETAG", 6) == 0 || memcmp(p, "LYRICS", 6) == 0) {
        ends(l, WHOLE_TO_THE_END);
    } else if (!p[0] && !p[1]) {
        scan(l, at + 2, 0xFF, 6, K_FRAME);
    } else {
        place(l, at, BD_LOOKS_HEAD, K_AGAIN);
    }
}

static void flac_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_FRAME) {
        if (n >= 2 && (p[0] != 0xFF || (p[1] & 0xFC) != 0xF8)) missing(l, at);
        else if (n >= 2) l->steps++;
        return;
    }
    if (n < 4) return;
    const int64_t size = (int64_t)p[1] << 16 | be16(p + 2);
    if ((p[0] & 0x7F) > 6 || (!l->since && ((p[0] & 0x7F) || size != 34))) {
        missing(l, at);
        return;
    }
    l->since = 1;
    l->steps++;
    place(l, at + 4 + size, p[0] & 0x80 ? 2 : 4, p[0] & 0x80 ? K_FRAME : K_NEXT);
}

static void ogg_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (n < 27) return;
    if (memcmp(p, "OggS", 4) != 0 || p[4] || p[5] > 7) {
        missing(l, at);
        return;
    }
    const size_t segments = p[26];
    if (kind == K_NEXT) {
        place(l, at, 27 + segments, K_DATA);
        return;
    }
    if (n < 27 + segments) return;
    int64_t size = 27 + (int64_t)segments;
    for (size_t i = 0; i < segments; i++) size += p[27 + i];
    l->steps++;
    place(l, at + size, 27, K_NEXT);
}

/* MKV and WebM. */
static void mkv_next(bd_follow *l, int64_t at, const uint8_t *p, size_t n)
{
    static const uint32_t in[] = {0x114D9B74, 0x1549A966, 0x1654AE6B, 0x1F43B675, 0x1C53BB6B, 0x1254C367, 0x1043A770, 0x1941A469};
    if (n < 12) return;
    const uint32_t id = be32(p);
    int known = !at || id == 0x18538067 || p[0] == 0xEC || p[0] == 0xBF, len = 1;
    size_t i = p[0] == 0xEC || p[0] == 0xBF ? 1 : 4;
    for (size_t k = 0; k < sizeof(in) / sizeof(in[0]); k++) known |= id == in[k];
    while (len <= 8 && !(p[i] & 0x80 >> (len - 1))) len++;
    if (!known || len > 8 || i + (size_t)len > n) {
        missing(l, at);
        return;
    }
    int64_t size = p[i] & (0x7F >> (len - 1)), all = size == 0x7F >> (len - 1);
    for (int k = 1; k < len; k++) {
        size = size << 8 | p[i + (size_t)k];
        all &= p[i + (size_t)k] == 0xFF;
    }
    if (at) l->steps++;
    if (id == 0x18538067) place(l, at + (int64_t)i + len, 12, K_NEXT);
    else if (all) {
        l->untold = INT64_MAX; /* as it was sent: its parts have no length */
        ends(l, WHOLE_TO_THE_END);
    } else {
        place(l, at + (int64_t)i + len + size, 12, K_NEXT);
    }
}

/* Those of which only the beginning or one more place says anything. */
static void few_places(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    int64_t next = 0;
    int good = 1;
    switch (l->type) {
    case T_7Z:
        if (kind == K_NEXT) {
            good = !n || p[0] == 1 || p[0] == 0x17;
        } else if (n < 32) {
            return;
        } else {
            const int64_t off = le64(p + 12), size = le64(p + 20);
            good = !p[6] && off >= 0 && size >= 0 && off < (int64_t)1 << 48 && size < (int64_t)1 << 32;
            next = 32 + off;
            if (good && size) place(l, next, 1, K_NEXT);
        }
        break;
    case T_GZIP:
        if (n < 10) return;
        good = !(p[3] & 0xE0) && (!p[8] || p[8] == 2 || p[8] == 4) && (p[9] <= 13 || p[9] == 255);
        break;
    case T_BZIP:
        if (n < 10) return;
        good = p[3] >= '1' && p[3] <= '9' && (memcmp(p + 4, "1AY&SY", 6) == 0 || memcmp(p + 4, "\x17\x72\x45\x38\x50\x90", 6) == 0);
        break;
    case T_PSD:
        if (kind == K_NEXT) { /* three parts with their length, then the picture */
            if (++l->since == 4) good = n < 2 || be16(p) <= 3;
            else if (n >= 4) place(l, at + 4 + be32(p), l->since == 3 ? 2 : 4, K_NEXT);
        } else if (n >= 26) {
            good = !p[4] && (p[5] == 1 || p[5] == 2) && zeros(p + 6, 6);
            if (good && p[5] == 1) place(l, 26, 4, K_NEXT);
        }
        break;
    case T_ASF:
        if (kind == K_NEXT) {
            good = n < 8 || memcmp(p, "\x36\x26\xB2\x75\x8E\x66\xCF\x11", 8) == 0;
        } else if (n >= 24) {
            good = memcmp(p + 4, "\x8E\x66\xCF\x11\xA6\xD9\x00\xAA\x00\x62\xCE\x6C", 12) == 0;
            if (good && le64(p + 16) > 0) place(l, le64(p + 16), 8, K_NEXT);
        }
        break;
    case T_BMP:
        if (n < 34) return;
        good = p[14] >= 12 && p[14] <= 124 && zeros(p + 15, 3);
        l->plain = p[14] == 12 || !p[30];
        break;
    case T_MZ: /* two letters: what stands there may be no program at all */
        if (kind == K_SIG && n >= 64 && le32(p + 60) >= 64) place(l, le32(p + 60), 4, K_NEXT);
        else if (kind == K_NEXT && n >= 2 && memcmp(p, "PE", 2) == 0) l->steps++;
        return;
    default: return;
    }
    if (!good) missing(l, at);
    else if (kind == K_SIG) l->steps++;
}

static void step(bd_follow *l, int64_t at, const uint8_t *p, size_t n, int kind)
{
    if (kind == K_NOISE) { /* near the end of the file: what is before it */
        ends(l, (n < 256 && l->n_tail >= 256 ? is_noise(l->tail, l->n_tail) : is_noise(p, n)) ? BROKEN : ODD);
        return;
    }
    switch (l->type) {
    case T_JPEG: jpeg_next(l, at, p, n, kind); break;
    case T_PNG: png_next(l, at, p, n); break;
    case T_GIF: gif_next(l, at, p, n, kind); break;
    case T_TIFF: tiff_next(l, at, p, n, kind); break;
    case T_ZIP: zip_next(l, at, p, n, kind); break;
    case T_PDF: pdf_next(l, at, p, n, kind); break;
    case T_OLE: ole_next(l, at, p, n, kind); break;
    case T_SQLITE: sqlite_next(l, at, p, n, kind); break;
    case T_BOX: box_next(l, at, p, n, kind); break;
    case T_RIFF: riff_next(l, at, p, n, kind); break;
    case T_ID3:
    case T_SOUND: sound_next(l, at, p, n, kind); break;
    case T_FLAC: flac_next(l, at, p, n, kind); break;
    case T_OGG: ogg_next(l, at, p, n, kind); break;
    case T_MKV: mkv_next(l, at, p, n); break;
    default: few_places(l, at, p, n, kind);
    }
    if (l->walk == WALKS && !l->n_places) l->walk = WHOLE_TO_THE_END;
}

static void walk_begin(bd_follow *l)
{
    switch (l->type) {
    case T_NONE: l->walk = ODD; return;
    case T_JPEG: place(l, 2, 8, K_NEXT); return;
    case T_PNG: place(l, 8, 8, K_NEXT); return;
    case T_TIFF: place(l, 0, 8, K_SIG); return;
    case T_ZIP: place(l, 0, 30, K_NEXT); return;
    case T_BOX: place(l, 0, 16, K_NEXT); return;
    case T_GIF: place(l, 0, 13, K_SIG); return;
    case T_PDF: place(l, 0, 8, K_SIG); return;
    case T_OLE: place(l, 0, 80, K_SIG); return;
    case T_SQLITE: place(l, 0, 24, K_SIG); return;
    case T_RIFF: place(l, 0, 12, K_SIG); return;
    case T_ID3: place(l, 0, 10, K_SIG); return;
    case T_SOUND: place(l, 0, 6, K_FRAME); return;
    case T_FLAC: place(l, 4, 4, K_NEXT); return;
    case T_OGG: place(l, 0, 27, K_NEXT); return;
    case T_MKV: place(l, 0, 12, K_NEXT); return;
    case T_7Z: place(l, 0, 32, K_SIG); return;
    case T_GZIP:
    case T_BZIP: place(l, 0, 10, K_SIG); return;
    case T_PSD: place(l, 0, 26, K_SIG); return;
    case T_ASF: place(l, 0, 24, K_SIG); return;
    case T_BMP: place(l, 0, 34, K_SIG); return;
    case T_MZ: place(l, 0, 64, K_SIG); return;
    default: l->walk = WHOLE_TO_THE_END; l->untold = INT64_MAX; /* XZ: by its last bytes (look_end) */
    }
}

/* A piece may begin in what went by before p: some of a piece is looked at again. */
static void walk(bd_follow *l, const uint8_t *p, size_t n)
{
    const int64_t end = l->pos + (int64_t)n;
    while (l->walk == WALKS && l->n_places) {
        if (l->crc_at < l->crc_end && l->crc_at < end) {
            const int64_t to = l->crc_end < end ? l->crc_end : end;
            l->crc = crc_more(l->crc, p + (l->crc_at - l->pos), (size_t)(to - l->crc_at));
            l->crc_at = to;
        }
        int64_t at = l->place[0].at;
        const size_t need = l->place[0].need;
        const uint8_t *const old = l->tail + l->n_tail; /* what is right before p */
        if (l->pos - at > (int64_t)l->n_tail) {
            ends(l, ODD);
            return;
        }
        if (l->place[0].scan && !l->n_piece) {
            const uint8_t *hit = NULL;
            if (at < l->pos && (hit = memchr(old - (l->pos - at), l->scan_for, (size_t)(l->pos - at))) != NULL) at = l->pos - (old - hit);
            else if (at < l->pos) at = l->pos;
            if (!hit && at < end) {
                hit = memchr(p + (at - l->pos), l->scan_for, (size_t)(end - at));
                at = hit ? l->pos + (hit - p) : end;
            }
            l->place[0].at = at;
        }
        if (at + (int64_t)l->n_piece >= end) return;
        const uint8_t *piece = at >= l->pos ? p + (at - l->pos) : NULL;
        if (!piece || l->n_piece || (int64_t)need > end - at) { /* in more than one part */
            while (l->n_piece < need && at + (int64_t)l->n_piece < end) {
                const int64_t from = at + (int64_t)l->n_piece, to = from < l->pos ? l->pos : end;
                size_t more = need - l->n_piece;
                if ((int64_t)more > to - from) more = (size_t)(to - from);
                memcpy(l->piece + l->n_piece, from < l->pos ? old - (l->pos - from) : p + (from - l->pos), more);
                l->n_piece += more;
            }
            if (l->n_piece < need) return;
            piece = l->piece;
        }
        const int kind = l->place[0].kind, scanned = l->place[0].scan;
        l->n_piece = 0;
        memmove(&l->place[0], &l->place[1], (size_t)--l->n_places * sizeof(l->place[0]));
        memset(&l->place[l->n_places], 0, sizeof(l->place[0]));
        if (!scanned && at - l->done > l->untold) l->untold = at - l->done;
        /* What comes next begins at the earliest within the piece, but behind it
         * where a place further on was read from it. */
        l->done = kind == K_SIG || kind == K_IFD_ALL ? at + (int64_t)need : at;
        step(l, at, piece, need, kind);
        if (l->done == at) l->done = scanned ? at + 1 : at + (int64_t)need;
    }
}

/* Of what follows the first block: all blocks of the first 64 KB, one in 64 KB of
 * the first MB, one in each MB from there, never at the same place of it. */
static int64_t block_after(int64_t at)
{
    at += BD_LOOKS_HEAD;
    enum { NEAR = 65536, MB = 1 << 20 };
    if (at < NEAR) return at;
    const int64_t of = at < MB ? NEAR : MB, k = (at + of - 1) / of;
    if (k * of >= MB && of == NEAR) return MB + 5 * BD_LOOKS_HEAD;
    return k * of + (of == NEAR ? (k * 7 + 3) % 15 : (k * 37 + 11) % 255) * BD_LOOKS_HEAD;
}

static void block(bd_follow *l, const uint8_t *p, size_t n)
{
    if (n >= 512) {
        l->blocks++;
        if (is_noise(p, n)) {
            l->noisy++;
            l->doubts++;
            return;
        }
    }
    if ((l->first == BD_LOOKS_TEXT || l->first == BD_LOOKS_OTHER) && !l->pieced && !is_text(p, n)) l->pieced = is_pieced(p, n);
    for (size_t at = 0; at + 256 <= n && !l->doubts; at += 512) l->doubts = is_noise(p + at, n - at < 512 ? n - at : 512);
}

static void blocks(bd_follow *l, const uint8_t *p, size_t n)
{
    const int64_t end = l->pos + (int64_t)n;
    while (l->block_at + (int64_t)l->n_block < end) {
        const int64_t from = l->block_at + (int64_t)l->n_block;
        size_t more = BD_LOOKS_HEAD - l->n_block;
        if (more == BD_LOOKS_HEAD && (int64_t)more <= end - from) {
            block(l, p + (from - l->pos), more);
        } else {
            if ((int64_t)more > end - from) more = (size_t)(end - from);
            memcpy(l->block + l->n_block, p + (from - l->pos), more);
            l->n_block += more;
            if (l->n_block < BD_LOOKS_HEAD) return;
            block(l, l->block, l->n_block);
        }
        l->n_block = 0;
        l->block_at = block_after(l->block_at);
    }
}

static void goes_by(bd_follow *l, const uint8_t *p, size_t n)
{
    if (!n) return;
    l->now = p;
    l->n_now = n;
    if (l->walk == WALKS) walk(l, p, n);
    /* A picture or a film is told by its walk: no use in counting its bytes. */
    if (l->type != T_JPEG && l->type != T_PNG && l->type != T_SOUND && l->type != T_ID3) blocks(l, p, n);
    if (n >= sizeof(l->tail)) {
        memcpy(l->tail, p + n - sizeof(l->tail), sizeof(l->tail));
        l->n_tail = sizeof(l->tail);
    } else {
        const size_t keep = l->n_tail + n > sizeof(l->tail) ? sizeof(l->tail) - n : l->n_tail;
        memmove(l->tail, l->tail + l->n_tail - keep, keep);
        memcpy(l->tail + keep, p, n);
        l->n_tail = keep + n;
    }
    l->pos += (int64_t)n;
}

/* By the first block alone. */
static int first_look(bd_follow *l, const uint8_t *p, size_t n)
{
    int weak = 0, wide = n >= 2 && ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF)); /* UTF-16 */
    for (size_t i = 0; i < sizeof(MARKS) / sizeof(MARKS[0]); i++)
        if (n >= (size_t)MARKS[i].at + MARKS[i].len && memcmp(p + MARKS[i].at, MARKS[i].mark, MARKS[i].len) == 0) {
            l->type = MARKS[i].type;
            if (MARKS[i].len > 2) return BD_LOOKS_KNOWN;
            weak = 1; /* two bytes alone say little of what is noise after them */
        }
    /* A picture (BMP): two letters, and four bytes that are always zero. */
    if (n >= 10 && p[0] == 'B' && p[1] == 'M' && !p[6] && !p[7] && !p[8] && !p[9]) {
        l->type = T_BMP;
        return BD_LOOKS_KNOWN;
    }
    /* openssl enc: the mark of the one that encrypted it, and what that leaves. */
    if (n >= 64 && memcmp(p, "Salted__", 8) == 0 && is_noise(p + 8, n - 8)) return BD_LOOKS_MARK;
    size_t frame = n < 64 ? 0 : sound_frame(p, n);
    if (frame && frame + 2 <= n && p[frame] == 0xFF && p[frame + 1] == p[1]) {
        l->type = T_SOUND;
        return BD_LOOKS_KNOWN;
    }
    if (frame && frame + 2 > n) weak = 1;
    if (is_text(p, n) || (wide && n < 32)) return BD_LOOKS_TEXT;
    if (n < 32) return weak ? BD_LOOKS_WEAK : BD_LOOKS_OTHER;
    /* What a program writes says at its start what it is; what follows here has a structure, so something took its place. */
    if (n >= 1024 && !weak && !wide && is_noise(p, 256) && is_noise(p + 256, 256) && !is_noise(p, n)) l->pieced = 1;
    if (!is_noise(p, n)) return wide ? BD_LOOKS_TEXT : weak ? BD_LOOKS_KNOWN : BD_LOOKS_OTHER;
    l->type = T_NONE;
    return wide || weak ? BD_LOOKS_WEAK : BD_LOOKS_NOISE;
}

void bd_follow_begin(bd_follow *l) { memset(l, 0, offsetof(bd_follow, head)); }

static void head_done(bd_follow *l)
{
    l->first = first_look(l, l->head, l->n_head);
    l->told = l->first == BD_LOOKS_NOISE || l->first == BD_LOOKS_WEAK || l->first == BD_LOOKS_MARK; /* whatever follows */
    if (l->told) return;
    walk_begin(l);
    goes_by(l, l->head, l->n_head);
}

void bd_follow_feed(bd_follow *l, const void *data, size_t n)
{
    const uint8_t *p = data;
    if (l->told) return;
    if (l->n_head < BD_LOOKS_HEAD) {
        const size_t take = n < BD_LOOKS_HEAD - l->n_head ? n : BD_LOOKS_HEAD - l->n_head;
        memcpy(l->head + l->n_head, p, take);
        l->n_head += take;
        if (l->n_head < BD_LOOKS_HEAD) return;
        head_done(l);
        p += take;
        n -= take;
    }
    goes_by(l, p, n);
}

/* The file ended before what was looked for. */
static void walk_end(bd_follow *l)
{
    const size_t n = l->n_piece;
    const int kind = l->n_places ? l->place[0].kind : K_NEXT, scanned = l->n_places && l->place[0].scan;
    const int noise = is_noise(l->tail, l->n_tail);
    const int64_t at = l->n_places ? l->place[0].at : 0;
    if (l->type == T_GIF && !n) {
        l->walk = noise ? BROKEN : ODD; /* it has an end of its own */
    } else if (kind == K_NOISE || kind == K_AGAIN || l->type == T_GIF) {
        l->n_places = 0;
        step(l, at, l->piece, n, kind);
        if (l->walk == WALKS) l->walk = ODD;
    } else if (l->type == T_JPEG) {
        l->walk = l->faults || (l->since && at > l->pos) ? BROKEN : l->over ? WHOLE_TO_THE_END : ODD; /* since: in the picture's data */
    } else if (l->type == T_PDF && scanned) {
        int eof = 0;
        for (size_t i = 0; i + 5 <= l->n_tail && !eof; i++) eof = memcmp(l->tail + i, "%%EOF", 5) == 0;
        l->walk = l->faults > 1 || (l->faults && !eof) || (!eof && noise) ? BROKEN : eof && !l->faults ? WHOLE_TO_THE_END : ODD;
    } else if (l->type == T_ZIP) {
        l->walk = scanned && noise ? BROKEN : ODD;
    } else if (l->type == T_SQLITE) {
        l->walk = l->faults ? ODD : WHOLE_TO_THE_END;
    } else if (at > l->pos && l->done + 128 <= (int64_t)l->n_head && is_noise(l->head + l->done, l->n_head - (size_t)l->done)) {
        l->walk = BROKEN; /* the next would be where the file no longer goes, and here is noise */
    } else {
        l->walk = (at == l->pos && !n) || (kind == K_FRAME && l->steps > 1) ? WHOLE_TO_THE_END : ODD; /* right behind the last part of it */
    }
}

/* An XZ ends with its two letters. */
static int xz_cut(const bd_follow *l)
{
    size_t n = l->n_tail;
    while (n && !l->tail[n - 1]) n--;
    return (n < 2 || l->tail[n - 2] != 'Y' || l->tail[n - 1] != 'Z') && is_noise(l->tail, l->n_tail);
}

int bd_follow_end(bd_follow *l)
{
    if (!l->n_head) return BD_LOOKS_UNKNOWN;
    if (l->n_head < BD_LOOKS_HEAD) head_done(l);
    if (l->told) return l->first;
    if (l->n_block) block(l, l->block, l->n_block);
    else if (l->pos > BD_LOOKS_HEAD && l->block_at > l->pos) block(l, l->tail, l->n_tail);
    if (l->pieced) return BD_LOOKS_PART;
    if (l->first == BD_LOOKS_TEXT) return l->noisy ? BD_LOOKS_PART : l->doubts ? BD_LOOKS_MIXED : BD_LOOKS_TEXT;
    if (l->first == BD_LOOKS_OTHER) return l->doubts ? BD_LOOKS_MIXED : BD_LOOKS_OTHER;
    if (l->walk == WALKS) walk_end(l);
    if (l->type == T_XZ && xz_cut(l)) l->walk = BROKEN;
    if (l->plain && l->noisy > 1) l->walk = BROKEN;
    if (l->walk == BROKEN) return l->steps ? BD_LOOKS_PART : BD_LOOKS_MARK;
    /* The pages of a database in use stand like that now and then; and zeros are put behind a file to fill a block. */
    if (l->walk == ODD && l->type != T_NONE) return l->type == T_SQLITE || (l->n_tail >= 16 && zeros(l->tail + l->n_tail - 16, 16)) ? BD_LOOKS_KNOWN : BD_LOOKS_ODD;
    /* Of a structure wherever it was looked at; or each part of it is told by what
     * stands before and after. */
    if (l->type == T_PNG || l->type == T_SOUND || l->type == T_ID3) l->untold = 0; /* looked at throughout, whatever it holds */
    if (l->type == T_JPEG) l->untold = 0;
    if (l->type == T_PDF) l->untold = INT64_MAX; /* what its streams hold was not looked at */
    if (l->pos - l->done > l->untold) l->untold = l->pos - l->done;
    return (l->blocks && !l->doubts) || (l->type != T_NONE && l->untold <= (l->type == T_SQLITE ? BD_LOOKS_HEAD : l->pos / 4 < FAR ? l->pos / 4 : FAR)) ? BD_LOOKS_WHOLE : BD_LOOKS_KNOWN;
}

/* It looks like something: as a whole, or as far as it can be told. */
int bd_looks_something(int looks) { return looks == BD_LOOKS_TEXT || looks == BD_LOOKS_KNOWN || looks == BD_LOOKS_WHOLE || looks == BD_LOOKS_ODD; }

int bd_looks_turned(int was, int64_t was_size, int now, int64_t size)
{
    const int began = bd_looks_something(was);
    switch (now) {
    case BD_LOOKS_NOISE:
        return was == BD_LOOKS_NOISE ? BD_TURN_NOISY : was && was != BD_LOOKS_WEAK ? BD_TURN_NOISE : 0;
    case BD_LOOKS_MARK:
    case BD_LOOKS_PART:
        /* Cut short, it ends in the middle of what is as random. */
        if (size < was_size) return BD_TURN_UNTOLD;
        return began || (was == BD_LOOKS_PART && now == BD_LOOKS_MARK) ? BD_TURN_NOISE : was == BD_LOOKS_NOISE ? BD_TURN_NOISY : BD_TURN_UNTOLD;
    case BD_LOOKS_WEAK:
        return was == BD_LOOKS_TEXT || was == BD_LOOKS_WHOLE ? BD_TURN_NOISE : BD_TURN_UNTOLD;
    case BD_LOOKS_MIXED:
        if (was == BD_LOOKS_TEXT) return BD_TURN_NOISE;
        /* fall through */
    case BD_LOOKS_OTHER:
        return began || was == BD_LOOKS_PART || was == BD_LOOKS_MARK ? BD_TURN_OTHER : was == BD_LOOKS_NOISE ? BD_TURN_NOISY : now == BD_LOOKS_MIXED ? BD_TURN_UNTOLD : 0;
    case BD_LOOKS_ODD:
        /* It held together, and no more, in the same length, or with a little put behind it: no
         * program saves so. Noise in short pieces does that. */
        return (was == BD_LOOKS_KNOWN || was == BD_LOOKS_WHOLE) && size >= was_size && size - was_size <= 1024 ? BD_TURN_NOISE : BD_TURN_UNTOLD;
    case BD_LOOKS_KNOWN:
        return BD_TURN_UNTOLD;
    default:
        return 0;
    }
}

static int ending_in(const char *name, const char *const *ends, size_t count, int numbers)
{
    const char *dot = name ? strrchr(name, '.') : NULL;
    char low[9];
    size_t n = 0;
    if (!dot || !dot[1]) return 0;
    for (; dot[1 + n] && n < sizeof(low) - 1; n++) low[n] = (char)(dot[1 + n] >= 'A' && dot[1 + n] <= 'Z' ? dot[1 + n] + 32 : dot[1 + n]);
    if (dot[1 + n]) return 0;
    low[n] = '\0';
    if (numbers && strspn(low, "0123456789") == n) return 1; /* .1, .001 */
    for (size_t i = 0; i < count; i++) if (strcmp(low, ends[i]) == 0) return 1;
    return 0;
}
#define ENDING_IN(name, ends, numbers) ending_in(name, ends, sizeof(ends) / sizeof((ends)[0]), numbers)

/* The ending that a program or a person gives: what an archiver, a converter or a
 * hand puts behind a name. Ransomware has one of its own, or none. */
int bd_ending_usual(const char *name)
{
    static const char *const ENDS[] = {"7z", "aac", "age", "aiff", "ape", "asc", "avi", "avif", "axx", "bak", "bmp", "br", "bz2", "c9r", "c9s", "cbz", "copy", "cpt", "csv", "db", "doc", "docx", "eml", "epub", "flac", "gif", "gpg", "gz", "heic", "htm",
                                       "html", "ico", "jp2", "jpeg", "jpg", "json", "jxl", "log", "lz", "lz4", "lzma", "lzo", "m4a", "m4v", "md", "mkv", "mobi", "mov", "mp3", "mp4", "mpg", "npy", "npz", "odp", "ods", "odt", "ogg", "old", "opus", "orig",
                                       "par2", "pdf", "pgp", "png", "ppt", "pptx", "ps", "psd", "rar", "rtf", "sav", "sig", "sql", "svg", "tar", "tbz", "tgz", "tif", "tiff", "tmp", "torrent", "txt", "txz", "wav", "webm",
                                       "webp", "wma", "wmv", "xls", "xlsx", "xml", "xz", "z", "zip", "zst"};
    return ENDING_IN(name, ENDS, 1);
}

/* What holds looks, in the place of <name>, is <name>.<more> as a program gives it with which people encrypt or sign: those
 * that are usual, and AES Crypt, Picocrypt, S/MIME; .enc, which much else gives too, where openssl left its mark. */
int bd_ending_person(const char *name, int looks)
{
    static const char *const ENDS[] = {"aes", "p7m", "pcv"}, *const ENC[] = {"enc"};
    return bd_ending_usual(name) || ENDING_IN(name, ENDS, 0) || (looks == BD_LOOKS_MARK && ENDING_IN(name, ENC, 0));
}

/* An ending of files that are text, or begin with the mark of their type, in whatever program:
 * one that is neither can be opened by none. 2: of what holds others packed, which a person may have made of them. */
int bd_ending_typed(const char *name)
{
    static const char *const PACKED[] = {"7z", "bz2", "gz", "rar", "xz", "zip"};
    static const char *const ENDS[] = {"avi", "avif", "bmp", "c", "cpp", "cs", "css", "csv", "doc", "docx", "epub", "flac", "gif", "go", "h", "heic", "htm", "html", "ini", "java", "jpeg", "jpg", "js",
                                       "json", "jxl", "m4a", "m4v", "md", "mkv", "mov", "mp3", "mp4", "odp", "ods", "odt", "ogg", "opus", "pdf", "php", "png", "ppt", "pptx", "psd", "py", "rb", "rtf",
                                       "svg", "tex", "tif", "tiff", "txt", "wav", "webm", "webp", "wma", "wmv", "xls", "xlsx", "xml"};
    return ENDING_IN(name, PACKED, 0) ? 2 : ENDING_IN(name, ENDS, 0);
}

/* Beside those that are usual: an ending that a program with which people encrypt gives a new file (AES Crypt),
 * or what holds many (VeraCrypt, KeePass), and that of a download not done yet. Behind the whole name of a file
 * that went it proves nothing. */
int bd_ending_own(const char *name)
{
    static const char *const ENDS[] = {"!bt", "!qb", "!ut", "aes", "aria2", "bc!", "crdownload", "download", "filepart", "hc", "kdbx", "p7m", "part", "partial", "tc"};
    return ENDING_IN(name, ENDS, 0);
}

static void turned_fn(sqlite3_context *c, int n, sqlite3_value **v)
{
    (void)n;
    sqlite3_result_int(c, bd_looks_turned(sqlite3_value_int(v[0]), sqlite3_value_int64(v[1]), sqlite3_value_int(v[2]), sqlite3_value_int64(v[3])));
}

static void usual_fn(sqlite3_context *c, int n, sqlite3_value **v)
{
    (void)n;
    sqlite3_result_int(c, bd_ending_usual((const char *)sqlite3_value_text(v[0])));
}

static void typed_fn(sqlite3_context *c, int n, sqlite3_value **v)
{
    (void)n;
    sqlite3_result_int(c, bd_ending_typed((const char *)sqlite3_value_text(v[0])));
}

int bd_looks_register(bd_catalog *cat)
{
    return sqlite3_create_function_v2(cat->db, "bd_turned", 4, SQLITE_UTF8 | SQLITE_DETERMINISTIC, NULL, turned_fn, NULL, NULL, NULL) == SQLITE_OK &&
                   sqlite3_create_function_v2(cat->db, "bd_usual", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC, NULL, usual_fn, NULL, NULL, NULL) == SQLITE_OK &&
                   sqlite3_create_function_v2(cat->db, "bd_typed", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC, NULL, typed_fn, NULL, NULL, NULL) == SQLITE_OK
               ? 0 : -1;
}

void bd_follow_wipe(bd_follow *l)
{
    static void *(*const volatile set)(void *, int, size_t) = memset;
    const size_t n = l->n_head;
    set(l->head, 0, n);
    set(l->piece, 0, n);
    set(l->block, 0, n);
    set(l->tail, 0, n);
}

int bd_looks_of(const void *data, size_t n)
{
    bd_follow l;
    bd_follow_begin(&l);
    bd_follow_feed(&l, data, n);
    return bd_follow_end(&l);
}
