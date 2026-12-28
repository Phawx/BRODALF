/* What contents look like by their first bytes: text, a type that is known by
 * its mark, or neither. Kept with each version (versions.looks), as the file is
 * read anyway for its checksum: files that were text or pictures and are
 * neither any more, many at a time, were encrypted (bd_changes_look_back), while a tagger,
 * a photo editor, a build or a git checkout leaves each with its type. */
#include "internal.h"

#include <string.h>

static BD_THREAD_LOCAL int t_looks;

void bd_looks_set(int looks) { t_looks = looks; }
int bd_looks_last(void) { return t_looks; }

typedef struct { uint8_t at, len; char mark[9]; } mark;
static const mark MARKS[] = {
    {0, 3, "\xFF\xD8\xFF"}, {0, 4, "\x89PNG"}, {0, 4, "GIF8"}, {0, 4, "II*\0"}, {0, 4, "MM\0*"}, {0, 4, "IIRO"}, {0, 4, "IIU\0"}, {0, 4, "FUJI"},
    {0, 4, "8BPS"}, {0, 2, "\xFF\x0A"}, {0, 4, "\0\0\1\0"}, {0, 8, "\0\0\0\x0CjP  "}, {0, 8, "\0\0\0\x0CJXL "}, {0, 4, "%!PS"},
    {0, 4, "PK\3\4"}, {0, 4, "PK\5\6"}, {0, 4, "PK\7\x08"}, {0, 6, "7z\xBC\xAF\x27\x1C"}, {0, 4, "Rar!"}, {0, 3, "\x1F\x8B\x08"}, {0, 2, "\x1F\x9D"}, {0, 3, "BZh"}, {0, 6, "\xFD" "7zXZ\0"}, {0, 4, "\x28\xB5\x2F\xFD"},
    {0, 4, "\x04\x22\x4D\x18"}, {0, 4, "MSCF"}, {0, 4, "LZIP"}, {0, 5, "\x5D\0\0\x80\0"}, {0, 5, "\x5D\0\0\0\x04"}, {0, 2, "\x78\x01"}, {0, 2, "\x78\x5E"}, {0, 2, "\x78\x9C"}, {0, 2, "\x78\xDA"},
    {0, 5, "%PDF-"}, {0, 8, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1"}, {0, 4, "!BDN"}, {0, 4, "ITSF"}, {0, 6, "SQLite"}, {4, 8, "Standard"},
    {0, 3, "ID3"}, {0, 4, "fLaC"}, {0, 4, "OggS"}, {0, 4, "RIFF"}, {0, 4, "FORM"}, {0, 4, "MThd"}, {0, 4, "MAC "}, {0, 4, "wvpk"}, {0, 4, "ADIF"},
    {4, 4, "ftyp"}, {4, 4, "moov"}, {4, 4, "mdat"}, {4, 4, "wide"}, {4, 4, "free"}, {0, 4, "\x1A\x45\xDF\xA3"}, {0, 4, "\x30\x26\xB2\x75"}, {0, 3, "FLV"},
    {0, 4, "\0\0\1\xBA"}, {0, 4, "\0\0\1\xB3"}, {0, 4, ".RMF"},
    {0, 2, "MZ"}, {0, 4, "\x7F" "ELF"}, {0, 4, "\xCA\xFE\xBA\xBE"}, {0, 4, "\xCF\xFA\xED\xFE"}, {0, 4, "\xCE\xFA\xED\xFE"}, {0, 4, "\0asm"}, {0, 7, "!<arch>"},
    {0, 4, "wOFF"}, {0, 4, "wOF2"}, {0, 4, "OTTO"}, {0, 5, "\0\1\0\0\0"}, {0, 4, "PACK"}, {0, 4, "DIRC"}, {0, 4, "\xFFtOc"},
    {0, 6, "BRDLFE"}, {0, 6, "BRODAL"}, {0, 4, "\x03\xD9\xA2\x9A"}, /* KeePass */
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
    static const uint16_t HZ[4] = {441, 480, 320, 1}; /* hundreds, of MPEG 1; half of it for MPEG 2 */
    if (n < 64 || p[0] != 0xFF) return 0;
    if (p[1] == 0xF1 || p[1] == 0xF9) return (p[2] & 0x3C) < 0x34 ? ((size_t)(p[3] & 3) << 11 | (size_t)p[4] << 3 | p[5] >> 5) : 0;
    if ((p[1] != 0xFB && p[1] != 0xFA && p[1] != 0xF3 && p[1] != 0xF2) || p[2] < 0x10 || p[2] >= 0xF0 || (p[2] & 0x0C) == 0x0C || (p[3] & 3) == 2) return 0;
    int one = p[1] >= 0xFA;
    size_t rate = RATES[one][p[2] >> 4], hz = HZ[p[2] >> 2 & 3];
    return 1440 * rate / hz + (p[2] >> 1 & 1);
}

int bd_looks_of(const void *data, size_t n)
{
    const uint8_t *p = data;
    uint32_t count[256] = {0};
    int weak = 0, wide = n >= 2 && ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF)); /* UTF-16 */
    if (n > BD_LOOKS_HEAD) n = BD_LOOKS_HEAD;
    if (!n) return BD_LOOKS_UNKNOWN;
    for (size_t i = 0; i < sizeof(MARKS) / sizeof(MARKS[0]); i++)
        if (n >= (size_t)MARKS[i].at + MARKS[i].len && memcmp(p + MARKS[i].at, MARKS[i].mark, MARKS[i].len) == 0) {
            if (MARKS[i].len > 2) return BD_LOOKS_KNOWN;
            weak = 1; /* two bytes alone say little of what is noise after them */
        }
    /* A picture (BMP): two letters, and four bytes that are always zero. */
    if (n >= 10 && p[0] == 'B' && p[1] == 'M' && !p[6] && !p[7] && !p[8] && !p[9]) return BD_LOOKS_KNOWN;
    size_t frame = sound_frame(p, n);
    if (frame && frame + 2 <= n && p[frame] == 0xFF && p[frame + 1] == p[1]) return BD_LOOKS_KNOWN;
    if (frame && frame + 2 > n) weak = 1;
    if (is_text(p, n) || (wide && n < 32)) return BD_LOOKS_TEXT;
    if (n < 32) return weak ? BD_LOOKS_WEAK : BD_LOOKS_OTHER;
    /* Every byte as often as any other, as encryption leaves it: the sum of
     * (count - expected)^2 / expected is about 255 then, and far more for
     * anything that has a structure. */
    for (size_t i = 0; i < n; i++) count[p[i]]++;
    double expect = (double)n / 256, off = 0;
    for (int i = 0; i < 256; i++) off += ((double)count[i] - expect) * ((double)count[i] - expect) / expect;
    if (off >= 400) return wide ? BD_LOOKS_TEXT : weak ? BD_LOOKS_KNOWN : BD_LOOKS_OTHER;
    return wide || weak ? BD_LOOKS_WEAK : BD_LOOKS_NOISE;
}
