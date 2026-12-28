/* What a disk says about itself: make, model, serial, bus, and SMART health.
 *
 * Windows: the volume is mapped to its physical disk, then
 *   - IOCTL_STORAGE_QUERY_PROPERTY (StorageDeviceProperty): vendor, model,
 *     firmware, serial, bus. Works without administrator rights.
 *   - IOCTL_DISK_GET_DRIVE_GEOMETRY_EX: disk size.
 *   - StorageDeviceTemperatureProperty (Windows 10+): temperature.
 *   - StorageDeviceWriteCacheProperty: whether the disk keeps a write cache
 *     it says it cannot be told to write out (warned of, not stored).
 *   - IOCTL_STORAGE_PREDICT_FAILURE: the drive's own failure prediction and,
 *     for ATA and SATA drives only, the SMART attribute table (no
 *     administrator needed). For NVMe, SCSI, USB and other buses the
 *     vendor-specific bytes are not an ATA table and are not parsed.
 *   - NVMe drives: the health log page through the protocol-specific query,
 *     the only place NVMe health is read from.
 *   - ATA drives, as a fallback: SMART READ DATA (needs administrator).
 * USB enclosures often do not pass SMART through; the note says so.
 * bd_drive_hw_identity stops after the size: no health is read.
 *
 * Linux (for tests and curiosity): model, vendor, serial and size from sysfs,
 * and the file system's UUID (from /dev/disk/by-uuid) as the volume serial.
 */
#include "brodalf.h"
#include "internal.h"
#include "platform.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* STORAGE_BUS_TYPE values whose IOCTL_STORAGE_PREDICT_FAILURE answer
 * carries the ATA SMART attribute table: BusTypeAta (3) and BusTypeSata
 * (11). Everything else (SCSI, SAS, USB, RAID, NVMe...) fills those bytes
 * with something else, or nothing. */
int bd_drive_hw_bus_is_ata(int bus_type)
{
    return bus_type == 3 || bus_type == 11;
}

static void hw_clear(bd_drive_hw *hw)
{
    memset(hw, 0, sizeof(*hw));
    hw->disk_bytes = -1;
    hw->temperature_c = -1;
    hw->power_on_hours = -1;
    hw->power_cycles = -1;
    hw->reallocated_sectors = -1;
    hw->pending_sectors = -1;
    hw->uncorrectable_sectors = -1;
    hw->percent_used = -1;
}

/* Copy trimming spaces (ATA strings are space-padded). */
static void copy_trim(char *out, size_t cap, const char *in, size_t n)
{
    while (n && (*in == ' ' || *in == '\t')) { in++; n--; }
    while (n && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\n' || in[n - 1] == '\0')) n--;
    if (n >= cap) n = cap - 1;
    memcpy(out, in, n);
    out[n] = '\0';
}

static void set_health(bd_drive_hw *hw, int predicted_failure)
{
    if (!hw->smart) return;
    if (predicted_failure) snprintf(hw->health, sizeof(hw->health), "failing");
    else if (hw->reallocated_sectors > 0 || hw->pending_sectors > 0 || hw->uncorrectable_sectors > 0 ||
             hw->percent_used >= 100)
        snprintf(hw->health, sizeof(hw->health), "warning");
    else if (!hw->health[0])
        snprintf(hw->health, sizeof(hw->health), "good");
}

/* The 512-byte ATA SMART data block: a 2-byte revision, then 30 attributes
 * of 12 bytes (id, flags[2], value, worst, raw[6], reserved). */
static int parse_ata_smart(bd_drive_hw *hw, const unsigned char *data)
{
    int found = 0;
    for (int i = 0; i < 30; i++) {
        const unsigned char *a = data + 2 + i * 12;
        if (a[0] == 0) continue;
        int64_t raw = 0;
        for (int b = 5; b >= 0; b--) raw = raw << 8 | a[5 + b];
        found = 1;
        switch (a[0]) {
        case 5: hw->reallocated_sectors = raw; break;
        case 9: hw->power_on_hours = raw & 0xFFFFFFFF; break;
        case 12: hw->power_cycles = raw & 0xFFFFFFFF; break;
        case 190: if (hw->temperature_c < 0) hw->temperature_c = (int)(raw & 0xFF); break;
        case 194: hw->temperature_c = (int)(raw & 0xFF); break;
        case 197: hw->pending_sectors = raw & 0xFFFFFFFF; break;
        case 198: hw->uncorrectable_sectors = raw & 0xFFFFFFFF; break;
        case 231: if (hw->percent_used < 0 && a[3] <= 100) hw->percent_used = 100 - a[3]; break; /* SSD life left */
        default: break;
        }
    }
    return found;
}

/* The NVMe SMART / health information log page (log id 2). */
static void parse_nvme_health(bd_drive_hw *hw, const unsigned char *log)
{
    int kelvin = log[1] | log[2] << 8;
    if (kelvin > 0) hw->temperature_c = kelvin - 273;
    hw->percent_used = log[5];
    uint64_t cycles = 0, hours = 0, errors = 0;
    for (int b = 7; b >= 0; b--) {
        cycles = cycles << 8 | log[112 + b];
        hours = hours << 8 | log[128 + b];
        errors = errors << 8 | log[160 + b];
    }
    hw->power_cycles = (int64_t)cycles;
    hw->power_on_hours = (int64_t)hours;
    hw->uncorrectable_sectors = (int64_t)errors; /* media and data integrity errors */
    hw->smart = 1;
    if (log[0] != 0) snprintf(hw->health, sizeof(hw->health), "warning"); /* critical warning bits */
}

/* Tests on one PC make their backup drives as disk image files (VHDX, or
 * Linux loop devices) on its own disk: with BRODALF_TEST_IMAGE_AS_DISK set,
 * each is taken for a disk of its own. */
static int image_as_disk(void)
{
#ifdef _WIN32
    size_t n = 0;
    return getenv_s(&n, NULL, 0, "BRODALF_TEST_IMAGE_AS_DISK") == 0 && n > 1;
#else
    const char *v = getenv("BRODALF_TEST_IMAGE_AS_DISK");
    return v && *v;
#endif
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <cfgmgr32.h>
#include <devpropdef.h>

/* Declared here so older SDK and MinGW headers are not a problem. */
typedef struct {
    DWORD ProtocolType;
    DWORD DataType;
    DWORD ProtocolDataRequestValue;
    DWORD ProtocolDataRequestSubValue;
    DWORD ProtocolDataOffset;
    DWORD ProtocolDataLength;
    DWORD FixedProtocolReturnData;
    DWORD ProtocolDataRequestSubValue2;
    DWORD ProtocolDataRequestSubValue3;
    DWORD ProtocolDataRequestSubValue4;
} bd_protocol_data;

typedef struct {
    WORD Index;
    SHORT Temperature;
    SHORT OverThreshold;
    SHORT UnderThreshold;
    BOOLEAN OverThresholdChangable;
    BOOLEAN UnderThresholdChangable;
    BOOLEAN EventGenerated;
    BYTE Reserved0;
    DWORD Reserved1;
} bd_temperature_info;

typedef struct {
    DWORD Version;
    DWORD Size;
    SHORT CriticalTemperature;
    SHORT WarningTemperature;
    WORD InfoCount;
    BYTE Reserved0[2];
    DWORD Reserved1[2];
    bd_temperature_info TemperatureInfo[1];
} bd_temperature_descriptor;

/* STORAGE_WRITE_CACHE_PROPERTY, as winioctl.h has it. */
typedef struct {
    DWORD Version;
    DWORD Size;
    DWORD WriteCacheType;
    DWORD WriteCacheEnabled; /* 2: WriteCacheEnabled */
    DWORD WriteCacheChangeable;
    DWORD WriteThroughSupported;
    BOOLEAN FlushCacheSupported;
    BOOLEAN UserDefinedPowerProtection;
    BOOLEAN NVCacheEnabled;
} bd_write_cache;

#define BD_PROP_DEVICE 0
#define BD_PROP_WRITE_CACHE 4 /* StorageDeviceWriteCacheProperty */
#define BD_PROP_PROTOCOL_SPECIFIC 50
#define BD_PROP_TEMPERATURE 52 /* StorageDeviceTemperatureProperty (55 is StorageDeviceAttributesProperty) */
#define BD_PROTOCOL_NVME 3
#define BD_NVME_LOG_PAGE 2
#define BD_NVME_HEALTH_LOG 2
#define BD_BUS_USB 7
#define BD_BUS_VIRTUAL_FILE 15
#define BD_BUS_NVME 17

static const char *bus_name(int t)
{
    static const char *names[] = {"", "SCSI", "ATAPI", "ATA", "FireWire", "SSA", "Fibre Channel", "USB", "RAID",
                                  "iSCSI", "SAS", "SATA", "SD card", "MMC", "Virtual", "Virtual disk file",
                                  "Storage Spaces", "NVMe", "SCM", "UFS"};
    return t >= 0 && t < (int)(sizeof(names) / sizeof(names[0])) ? names[t] : "";
}

static void narrow_into(const wchar_t *w, char *out, size_t cap)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL)) out[0] = '\0';
}

static int query_property(HANDLE h, DWORD id, const void *extra, DWORD extra_len, void *out, DWORD out_len)
{
    unsigned char in[sizeof(STORAGE_PROPERTY_QUERY) + sizeof(bd_protocol_data)];
    memset(in, 0, sizeof(in));
    STORAGE_PROPERTY_QUERY *q = (STORAGE_PROPERTY_QUERY *)in;
    q->PropertyId = (STORAGE_PROPERTY_ID)id;
    q->QueryType = PropertyStandardQuery;
    DWORD in_len = sizeof(STORAGE_PROPERTY_QUERY);
    if (extra) {
        memcpy(q->AdditionalParameters, extra, extra_len);
        in_len = (DWORD)(offsetof(STORAGE_PROPERTY_QUERY, AdditionalParameters) + extra_len);
    }
    DWORD got = 0;
    return DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, in, in_len, out, out_len, &got, NULL) ? (int)got : -1;
}

static void read_identity(HANDLE h, bd_drive_hw *hw, int *bus_type)
{
    unsigned char buf[4096];
    memset(buf, 0, sizeof(buf));
    int got = query_property(h, BD_PROP_DEVICE, NULL, 0, buf, sizeof(buf));
    if (got < (int)sizeof(STORAGE_DEVICE_DESCRIPTOR)) return;
    STORAGE_DEVICE_DESCRIPTOR *d = (STORAGE_DEVICE_DESCRIPTOR *)buf;
    DWORD offs[4] = {d->VendorIdOffset, d->ProductIdOffset, d->ProductRevisionOffset, d->SerialNumberOffset};
    char *outs[4] = {hw->vendor, hw->model, hw->firmware, hw->serial};
    size_t caps[4] = {sizeof(hw->vendor), sizeof(hw->model), sizeof(hw->firmware), sizeof(hw->serial)};
    for (int i = 0; i < 4; i++)
        if (offs[i] && offs[i] < (DWORD)got) copy_trim(outs[i], caps[i], (const char *)buf + offs[i], strnlen((const char *)buf + offs[i], (size_t)got - offs[i]));
    *bus_type = (int)d->BusType;
    snprintf(hw->bus, sizeof(hw->bus), "%s", bus_name(*bus_type));
    /* Some drives put the whole name in the product field. */
    if (hw->vendor[0] && strncmp(hw->model, hw->vendor, strlen(hw->vendor)) == 0) {
        char tmp[128];
        copy_trim(tmp, sizeof(tmp), hw->model + strlen(hw->vendor), strlen(hw->model + strlen(hw->vendor)));
        snprintf(hw->model, sizeof(hw->model), "%s", tmp);
    }
}

/* The disk says its own write cache is on and that it cannot be told to
 * write it out: a flush then ends at the disk, not on what it stores to. */
static void read_write_cache(HANDLE h, bd_drive_hw *hw)
{
    bd_write_cache wc;
    memset(&wc, 0, sizeof(wc));
    int got = query_property(h, BD_PROP_WRITE_CACHE, NULL, 0, &wc, sizeof(wc));
    if (got >= (int)offsetof(bd_write_cache, UserDefinedPowerProtection) && wc.WriteCacheEnabled == 2)
        hw->cache_no_flush = !wc.FlushCacheSupported;
}

static void read_temperature(HANDLE h, bd_drive_hw *hw)
{
    unsigned char buf[512];
    memset(buf, 0, sizeof(buf));
    if (query_property(h, BD_PROP_TEMPERATURE, NULL, 0, buf, sizeof(buf)) < (int)sizeof(bd_temperature_descriptor)) return;
    bd_temperature_descriptor *t = (bd_temperature_descriptor *)buf;
    if (t->InfoCount > 0 && t->TemperatureInfo[0].Temperature > -100 && t->TemperatureInfo[0].Temperature < 150)
        hw->temperature_c = t->TemperatureInfo[0].Temperature;
}

static int read_nvme_health(HANDLE h, bd_drive_hw *hw)
{
    /* As in Microsoft's sample: one buffer holds the query on the way in
     * and STORAGE_PROTOCOL_DATA_DESCRIPTOR (Version, Size, protocol data)
     * followed by the log on the way out. */
    enum { HEADER = offsetof(STORAGE_PROPERTY_QUERY, AdditionalParameters), LOG = 512 };
    size_t len = HEADER + sizeof(bd_protocol_data) + LOG;
    unsigned char *buf = calloc(1, len);
    if (!buf) return 0;
    STORAGE_PROPERTY_QUERY *q = (STORAGE_PROPERTY_QUERY *)buf;
    q->PropertyId = (STORAGE_PROPERTY_ID)BD_PROP_PROTOCOL_SPECIFIC;
    q->QueryType = PropertyStandardQuery;
    bd_protocol_data *p = (bd_protocol_data *)(buf + HEADER);
    p->ProtocolType = BD_PROTOCOL_NVME;
    p->DataType = BD_NVME_LOG_PAGE;
    p->ProtocolDataRequestValue = BD_NVME_HEALTH_LOG;
    p->ProtocolDataOffset = sizeof(bd_protocol_data);
    p->ProtocolDataLength = LOG;
    DWORD got = 0;
    int ok = 0;
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, buf, (DWORD)len, buf, (DWORD)len, &got, NULL)) {
        bd_protocol_data *r = (bd_protocol_data *)(buf + 2 * sizeof(DWORD));
        size_t start = 2 * sizeof(DWORD) + r->ProtocolDataOffset;
        if (r->ProtocolDataOffset >= sizeof(bd_protocol_data) && r->ProtocolDataLength >= LOG && start + LOG <= len) {
            parse_nvme_health(hw, buf + start);
            ok = 1;
        }
    }
    free(buf);
    return ok;
}

/* SMART READ DATA through the legacy SMART ioctl. Needs a read/write
 * handle, which means administrator. */
static int read_ata_smart_admin(HANDLE h, bd_drive_hw *hw, BYTE drive_no)
{
    unsigned char out[sizeof(SENDCMDOUTPARAMS) + 512];
    SENDCMDINPARAMS in;
    memset(&in, 0, sizeof(in));
    memset(out, 0, sizeof(out));
    in.cBufferSize = 512;
    in.irDriveRegs.bFeaturesReg = READ_ATTRIBUTES;
    in.irDriveRegs.bSectorCountReg = 1;
    in.irDriveRegs.bSectorNumberReg = 1;
    in.irDriveRegs.bCylLowReg = SMART_CYL_LOW;
    in.irDriveRegs.bCylHighReg = SMART_CYL_HI;
    in.irDriveRegs.bDriveHeadReg = (BYTE)(0xA0 | ((drive_no & 1) << 4));
    in.irDriveRegs.bCommandReg = SMART_CMD;
    in.bDriveNumber = drive_no;
    DWORD got = 0;
    if (!DeviceIoControl(h, SMART_RCV_DRIVE_DATA, &in, sizeof(in) - 1, out, sizeof(out), &got, NULL)) return 0;
    SENDCMDOUTPARAMS *o = (SENDCMDOUTPARAMS *)out;
    if (!parse_ata_smart(hw, o->bBuffer)) return 0;
    hw->smart = 1;
    return 1;
}

/* The physical disk number of a volume, as bd_volume_here names it
 * ("\\?\Volume{...}\" or "E:\"). Of a volume spread over several disks, the
 * first. */
static int disk_number(const char *volume, DWORD *number)
{
    wchar_t dev[MAX_PATH + 8];
    int at = volume[0] && volume[1] == ':' ? swprintf(dev, 8, L"\\\\.\\") : 0;
    if (!MultiByteToWideChar(CP_UTF8, 0, volume, -1, dev + at, MAX_PATH)) return -1;
    size_t n = wcslen(dev);
    if (n && dev[n - 1] == L'\\') dev[n - 1] = 0; /* open the volume, not its root folder */
    HANDLE v = CreateFileW(dev, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (v == INVALID_HANDLE_VALUE) return -1;
    int rc = -1;
    STORAGE_DEVICE_NUMBER dn;
    DWORD got = 0;
    if (DeviceIoControl(v, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &dn, sizeof(dn), &got, NULL)) {
        *number = dn.DeviceNumber;
        rc = 0;
    } else {
        /* A volume spread over disks: take the first. */
        unsigned char buf[sizeof(VOLUME_DISK_EXTENTS) + 8 * sizeof(DISK_EXTENT)];
        if (DeviceIoControl(v, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, buf, sizeof(buf), &got, NULL) &&
            ((VOLUME_DISK_EXTENTS *)buf)->NumberOfDiskExtents > 0) {
            *number = ((VOLUME_DISK_EXTENTS *)buf)->Extents[0].DiskNumber;
            rc = 0;
        }
    }
    CloseHandle(v);
    return rc;
}

/* The volume path ("E:\" or a mount folder) that holds root, also for a
 * root longer than MAX_PATH, read through its \\?\ form (critique 0.23.0,
 * U186). volume holds MAX_PATH + 1. 0, or -1. */
static int volume_of(const char *root, wchar_t *volume)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, root, -1, NULL, 0);
    if (n <= 0) return -1;
    wchar_t *w = malloc(((size_t)n + 2) * sizeof(wchar_t));
    if (!w) return -1;
    MultiByteToWideChar(CP_UTF8, 0, root, -1, w, n);
    for (wchar_t *p = w; *p; p++) if (*p == L'/') *p = L'\\';
    size_t len = wcslen(w);
    if (len && w[len - 1] != L'\\') { w[len] = L'\\'; w[len + 1] = 0; }
    wchar_t *use = w, *longp = NULL;
    if (wcslen(w) >= MAX_PATH - 1 && wcsncmp(w, L"\\\\?\\", 4) != 0) {
        DWORD need = GetFullPathNameW(w, 0, NULL, NULL);
        wchar_t *full = need ? malloc(((size_t)need + 1) * sizeof(wchar_t)) : NULL;
        if (full && GetFullPathNameW(w, need + 1, full, NULL)) {
            size_t fl = wcslen(full);
            longp = malloc((fl + 16) * sizeof(wchar_t));
            if (longp) {
                if (full[0] == L'\\' && full[1] == L'\\') swprintf(longp, fl + 16, L"\\\\?\\UNC\\%ls", full + 2);
                else swprintf(longp, fl + 16, L"\\\\?\\%ls", full);
                use = longp;
            }
        }
        free(full);
    }
    BOOL ok = GetVolumePathNameW(use, volume, MAX_PATH);
    free(longp);
    free(w);
    if (!ok) return -1;
    /* Back to the short form the other calls take. */
    if (wcsncmp(volume, L"\\\\?\\UNC\\", 8) == 0) {
        memmove(volume + 2, volume + 8, (wcslen(volume + 8) + 1) * sizeof(wchar_t));
    } else if (wcsncmp(volume, L"\\\\?\\", 4) == 0 && volume[4] && volume[5] == L':') {
        memmove(volume, volume + 4, (wcslen(volume + 4) + 1) * sizeof(wchar_t));
    }
    return 0;
}

/* A disk that is a virtual disk file (VHD, VHDX) mounted as a drive: the
 * volume its file is stored on, as bd_volume_here names one, in out. 0; 1
 * when it is on another computer; -1 when it cannot be told. */
typedef DWORD(WINAPI *dependency_fn)(HANDLE, DWORD, ULONG, void *, PULONG);
static int host_of_virtual(HANDLE disk, char *out, size_t cap)
{
    HMODULE m = LoadLibraryW(L"virtdisk.dll");
    if (!m) return -1;
    dependency_fn get = (dependency_fn)(void (*)(void))GetProcAddress(m, "GetStorageDependencyInformation");
    int rc = -1;
    /* STORAGE_DEPENDENCY_INFO version 2: a version, a count, then entries
     * whose HostVolumeName names the volume the file is on: "\\?\Volume{...}"
     * or, for a file on a share, "\\server\share", without a backslash at
     * the end. */
    typedef struct {
        DWORD DependencyTypeFlags, ProviderSpecificFlags;
        struct { DWORD DeviceId; GUID VendorId; } VirtualStorageType;
        DWORD AncestorLevel;
        PWSTR DependencyDeviceName, HostVolumeName, DependentVolumeName, DependentVolumeRelativePath;
    } dep_v2;
    typedef struct { DWORD Version, NumberEntries; dep_v2 Entries[1]; } dep_info;
    union { dep_info info; unsigned char raw[16384]; } buf;
    memset(&buf, 0, sizeof(buf));
    buf.info.Version = 2;
    ULONG used = 0;
    /* GET_STORAGE_DEPENDENCY_FLAG_HOST_VOLUMES (1), which asks for the
     * names, and _DISK_HANDLE (2): the handle is a disk's. Without the first
     * it answers "invalid parameter". */
    if (get && get(disk, 1 | 2, (ULONG)sizeof(buf), &buf, &used) == ERROR_SUCCESS && buf.info.NumberEntries > 0 &&
        buf.info.Entries[0].HostVolumeName) {
        char host[3 * MAX_PATH + 2];
        narrow_into(buf.info.Entries[0].HostVolumeName, host, sizeof(host) - 1);
        size_t n = strlen(host);
        if (n && host[n - 1] != '\\') snprintf(host + n, sizeof(host) - n, "\\");
        if (n) rc = bd_volume_here(host, out, cap);
    }
    FreeLibrary(m);
    return rc;
}

/* The partition table's own ID with the disk's size (bd_drive_hw.disk_id):
 * the same for every volume of the disk, whenever it is plugged in, so two
 * partitions of a disk that says no serial number are told to be one disk
 * also when never plugged in together (critique 0.25.0, 4). Nothing for a
 * disk with no partition table, or an MBR one whose signature is 0. */
static void read_disk_id(HANDLE h, bd_drive_hw *hw)
{
    union { DRIVE_LAYOUT_INFORMATION_EX l; unsigned char raw[16384]; } buf;
    DWORD got = 0;
    memset(&buf, 0, sizeof(buf));
    if (hw->disk_bytes <= 0 || !DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, &buf, sizeof(buf), &got, NULL) ||
        got < offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry))
        return;
    /* {e3c9e316-0b5c-4db8-817d-f92df00215ae}, {c12a7328-f81f-11d2-ba4b-00a0c93ec93b}:
     * what Windows keeps for itself, and what a PC starts from. */
    static const GUID reserved = {0xe3c9e316, 0x0b5c, 0x4db8, {0x81, 0x7d, 0xf9, 0x2d, 0xf0, 0x02, 0x15, 0xae}};
    static const GUID efi = {0xc12a7328, 0xf81f, 0x11d2, {0xba, 0x4b, 0x00, 0xa0, 0xc9, 0x3e, 0xc9, 0x3b}};
    for (DWORD i = 0; i < buf.l.PartitionCount && offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry) + (i + 1) * sizeof(buf.l.PartitionEntry[0]) <= got; i++) {
        const PARTITION_INFORMATION_EX *p = &buf.l.PartitionEntry[i];
        if (p->PartitionLength.QuadPart <= 0) continue;
        if (buf.l.PartitionStyle == PARTITION_STYLE_GPT)
            hw->partitions += memcmp(&p->Gpt.PartitionType, &reserved, sizeof(GUID)) != 0 && memcmp(&p->Gpt.PartitionType, &efi, sizeof(GUID)) != 0;
        else if (buf.l.PartitionStyle == PARTITION_STYLE_MBR)
            hw->partitions += p->Mbr.PartitionType != 0 && p->Mbr.PartitionType != 5 && p->Mbr.PartitionType != 15; /* unused, extended */
    }
    if (buf.l.PartitionStyle == PARTITION_STYLE_MBR && buf.l.Mbr.Signature != 0) {
        snprintf(hw->disk_id, sizeof(hw->disk_id), "mbr:%08lx/%lld", (unsigned long)buf.l.Mbr.Signature, (long long)hw->disk_bytes);
    } else if (buf.l.PartitionStyle == PARTITION_STYLE_GPT) {
        const GUID *g = &buf.l.Gpt.DiskId;
        static const GUID none;
        if (memcmp(g, &none, sizeof(none)) == 0) return;
        snprintf(hw->disk_id, sizeof(hw->disk_id), "gpt:%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x/%lld", (unsigned long)g->Data1,
                 g->Data2, g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
                 g->Data4[7], (long long)hw->disk_bytes);
    }
}

/* "disk:<number>@<volume>": the physical disk, then the volume on it, as
 * media.c's same_disk_now reads it (the Linux reader's
 * "blk:<disk>@<volume>"), the same whether or not the disk itself opened. */
static void disk_now_of(bd_drive_hw *hw, DWORD disk, const char *volume)
{
    snprintf(hw->disk_now, sizeof(hw->disk_now), "disk:%lu@%s", (unsigned long)disk, volume);
}

static HANDLE open_disk(DWORD disk, DWORD access)
{
    wchar_t path[64];
    swprintf(path, 64, L"\\\\.\\PhysicalDrive%lu", (unsigned long)disk);
    return CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

/* root's volume and the disk under it, each looked for through what stands
 * for it (bd_volume_here), and a virtual disk file's through the volume the
 * file is stored on, however deep: what fails with the disk named is lost
 * with it. The volume's name, serial number and file system are the
 * drive's own. */
static int hw_read(const char *root, bd_drive_hw *hw, int health)
{
    hw_clear(hw);
    char vol[3 * MAX_PATH + 1];
    wchar_t volume[MAX_PATH + 1];
    int where = bd_volume_here(root, vol, sizeof(vol));
    if (where == 0) MultiByteToWideChar(CP_UTF8, 0, vol, -1, volume, MAX_PATH + 1);
    else if (volume_of(root, volume) != 0) return -1;

    int known = 0;
    wchar_t vname[MAX_PATH + 1], fs[MAX_PATH + 1];
    DWORD vserial = 0;
    if (GetVolumeInformationW(volume, vname, MAX_PATH, &vserial, NULL, NULL, fs, MAX_PATH)) {
        narrow_into(vname, hw->volume_name, sizeof(hw->volume_name));
        narrow_into(fs, hw->filesystem, sizeof(hw->filesystem));
        snprintf(hw->volume_serial, sizeof(hw->volume_serial), "%04lX-%04lX", (unsigned long)(vserial >> 16),
                 (unsigned long)(vserial & 0xFFFF));
        known = 1;
    }
    if (where == 1) {
        snprintf(hw->note, sizeof(hw->note), "a network share; the disk behind it cannot be read");
        snprintf(hw->bus, sizeof(hw->bus), "Network");
        return known ? 0 : -1;
    }
    DWORD disk;
    if (where != 0 || disk_number(vol, &disk) != 0) {
        snprintf(hw->note, sizeof(hw->note), "Windows did not say which disk this is");
        return known ? 0 : -1;
    }
    int bus = 0, virtual_file = 0;
    HANDLE h;
    for (int depth = 0;; depth++) {
        h = open_disk(disk, 0);
        if (h == INVALID_HANDLE_VALUE) {
            snprintf(hw->note, sizeof(hw->note), virtual_file ? "a virtual disk file stored on disk %lu, which cannot be opened" : "cannot open disk %lu",
                     (unsigned long)disk);
            /* Which disk it is, all the same: two volumes of disk N plugged in
             * together are on one disk (fix check 0.24.0, U104). */
            disk_now_of(hw, disk, vol);
            return known ? 0 : -1;
        }
        hw->vendor[0] = hw->model[0] = hw->serial[0] = hw->firmware[0] = '\0';
        read_identity(h, hw, &bus);
        /* A virtual disk file: the disk that holds the file is the one it
         * fails with. Read that one instead. */
        if (bus != BD_BUS_VIRTUAL_FILE || depth >= 8 || image_as_disk()) break;
        char host[3 * MAX_PATH + 1];
        DWORD host_disk;
        int on = host_of_virtual(h, host, sizeof(host));
        if (on != 0 || disk_number(host, &host_disk) != 0) {
            if (on == 1) snprintf(hw->note, sizeof(hw->note), "a virtual disk file on a network share; the disk behind it cannot be read");
            break;
        }
        CloseHandle(h);
        snprintf(vol, sizeof(vol), "%s", host);
        disk = host_disk;
        virtual_file = 1;
        snprintf(hw->note, sizeof(hw->note), "a virtual disk file; the disk named is the one that holds it");
    }
    hw->virtual_file = virtual_file;
    if (virtual_file) snprintf(hw->bus, sizeof(hw->bus), "%s", bus_name(BD_BUS_VIRTUAL_FILE));
    if (hw->model[0] || hw->serial[0]) known = 1;
    DISK_GEOMETRY_EX geo;
    DWORD got = 0;
    if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &geo, sizeof(geo), &got, NULL))
        hw->disk_bytes = geo.DiskSize.QuadPart;
    read_disk_id(h, hw);
    /* Kept also when the disk tells nothing else (known 0): the callers
     * then tell two volumes of one disk by it while both are plugged in
     * (fix check 0.24.0, U104). */
    disk_now_of(hw, disk, vol);
    if (!health) {
        CloseHandle(h);
        return known ? 0 : -1;
    }
    read_write_cache(h, hw);
    read_temperature(h, hw);

    int predicted = 0;
    STORAGE_PREDICT_FAILURE pf;
    memset(&pf, 0, sizeof(pf));
    if (DeviceIoControl(h, IOCTL_STORAGE_PREDICT_FAILURE, NULL, 0, &pf, sizeof(pf), &got, NULL)) {
        predicted = pf.PredictFailure != 0;
        hw->smart = 1;
        if (bd_drive_hw_bus_is_ata(bus)) parse_ata_smart(hw, pf.VendorSpecific);
    }
    if (bus == BD_BUS_NVME) read_nvme_health(h, hw);
    CloseHandle(h);

    if (hw->power_on_hours < 0 && bus != BD_BUS_NVME) {
        /* Try the administrator-only way. */
        HANDLE rw = open_disk(disk, GENERIC_READ | GENERIC_WRITE);
        if (rw != INVALID_HANDLE_VALUE) {
            read_ata_smart_admin(rw, hw, (BYTE)disk);
            CloseHandle(rw);
        } else if (bus != BD_BUS_USB && !hw->note[0]) {
            snprintf(hw->note, sizeof(hw->note), "run BRODALF as administrator once to read this drive's SMART details");
        }
    }
    if (!hw->smart && bus == BD_BUS_USB)
        snprintf(hw->note, sizeof(hw->note), "this USB enclosure does not pass SMART health data through");
    set_health(hw, predicted);
    return known ? 0 : -1;
}

/* The number of the disk whose device (CM instance ID) is id. 0, or -1. */
static int device_disk_number(wchar_t *id, DWORD *number)
{
    /* GUID_DEVINTERFACE_DISK, as ntddstor.h has it. */
    GUID disks = {0x53f56307, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};
    wchar_t path[1024];
    path[0] = 0;
    if (CM_Get_Device_Interface_ListW(&disks, id, path, 1024, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || !path[0]) return -1;
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    STORAGE_DEVICE_NUMBER dn;
    DWORD got = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &dn, sizeof(dn), &got, NULL);
    CloseHandle(h);
    if (!ok) return -1;
    *number = dn.DeviceNumber;
    return 0;
}

/* When Windows last saw disk number arrive in the system
 * (DEVPKEY_Device_LastArrivalDate). 0, or -1. Needs no administrator. */
static int disk_arrival(DWORD number, FILETIME *at)
{
    /* The device class of disks (GUID_DEVCLASS_DISKDRIVE), and the property,
     * as devpkey.h has it. */
    static const wchar_t *const cls = L"{4d36e967-e325-11ce-bfc1-08002be10318}";
    static const DEVPROPKEY arrival = {{0x83da6326, 0x97a6, 0x4088, {0x94, 0x53, 0xa1, 0x92, 0x3f, 0x57, 0x3b, 0x29}}, 102};
    const ULONG present = CM_GETIDLIST_FILTER_CLASS | CM_GETIDLIST_FILTER_PRESENT;
    ULONG len = 0;
    if (CM_Get_Device_ID_List_SizeW(&len, cls, present) != CR_SUCCESS || len < 2) return -1;
    len += 1024; /* one plugged in meanwhile */
    wchar_t *list = calloc(len, sizeof(wchar_t));
    int rc = -1;
    if (list && CM_Get_Device_ID_ListW(cls, list, len, present) == CR_SUCCESS) {
        for (wchar_t *id = list; *id; id += wcslen(id) + 1) {
            DWORD n = 0;
            if (device_disk_number(id, &n) != 0 || n != number) continue;
            DEVPROPTYPE type = 0;
            ULONG size = sizeof(*at);
            DEVINST dev;
            if (CM_Locate_DevNodeW(&dev, id, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS &&
                CM_Get_DevNode_PropertyW(dev, &arrival, &type, (PBYTE)at, &size, 0) == CR_SUCCESS && size == sizeof(*at) &&
                (at->dwHighDateTime || at->dwLowDateTime))
                rc = 0;
            break;
        }
    }
    free(list);
    return rc;
}

int bd_drive_hw_read(const char *root, bd_drive_hw *hw)
{
    return hw_read(root, hw, 1);
}

int bd_drive_hw_identity(const char *root, bd_drive_hw *hw)
{
    return hw_read(root, hw, 0);
}

int bd_drive_volume_key(const char *root, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    wchar_t volume[MAX_PATH + 1], guid[MAX_PATH + 1];
    char here[3 * MAX_PATH + 1];
    if (bd_volume_here(root, here, sizeof(here)) == 0) MultiByteToWideChar(CP_UTF8, 0, here, -1, volume, MAX_PATH + 1);
    else if (volume_of(root, volume) != 0) return -1;
    DWORD vserial = 0;
    if (!GetVolumeInformationW(volume, NULL, 0, &vserial, NULL, NULL, NULL, 0)) return -1;
    if (!GetVolumeNameForVolumeMountPointW(volume, guid, MAX_PATH)) guid[0] = 0;
    char v[3 * MAX_PATH + 1], g[3 * MAX_PATH + 1];
    narrow_into(volume, v, sizeof(v));
    narrow_into(guid, g, sizeof(g));
    int w = snprintf(out, cap, "%s|%s|%08lX", v, g, (unsigned long)vserial);
    return w > 0 && (size_t)w < cap ? 0 : -1;
}

#elif defined(__linux__)
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static int read_sys(const char *dir, const char *name, char *out, size_t cap)
{
    char path[PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char buf[256];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    copy_trim(out, cap, buf, n);
    return out[0] ? 0 : -1;
}

/* The UUID of the file system on block device dev, as udev lists it in
 * /dev/disk/by-uuid: the volume's serial number, as Windows gives one, so
 * that two folders on one volume of a disk that does not tell its own
 * serial number are told to be on one disk (critique 0.21.0, 16). Nothing
 * where there is no such list (no udev, as in a container) or the file
 * system is not on a block device of its own (tmpfs, overlay, a btrfs
 * subvolume): two such folders on a block device are then told to be on
 * one disk by the device (disk_now, critique 0.25.0, 28). by_name (a
 * made-up list, for tests): a link names the device by its kernel name,
 * kname, as udev's links do, and is not opened. */
static void read_fs_uuid(dev_t dev, const char *list, const char *kname, int by_name, char *out, size_t cap)
{
    out[0] = '\0';
    DIR *d = opendir(list);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[PATH_MAX];
        struct stat bs;
        snprintf(path, sizeof(path), "%s/%s", list, e->d_name);
        int match = 0;
        if (by_name) {
            char to[PATH_MAX];
            ssize_t n = readlink(path, to, sizeof(to) - 1);
            if (n > 0) {
                to[n] = '\0';
                const char *base = strrchr(to, '/');
                match = kname && strcmp(base ? base + 1 : to, kname) == 0;
            }
        } else {
            match = stat(path, &bs) == 0 && S_ISBLK(bs.st_mode) && bs.st_rdev == dev;
        }
        if (match && strlen(e->d_name) < cap) {
            snprintf(out, cap, "%s", e->d_name);
            for (char *c = out; *c; c++)
                if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 'a' + 'A');
            break;
        }
    }
    closedir(d);
}

/* A device-mapper or md device (LVM, LUKS, software RAID) stands on others,
 * listed in its slaves folder: the first of them, in place of dev (a sysfs
 * device folder, PATH_MAX). 1 if one was found. */
static int first_slave(char *dev)
{
    char dir[PATH_MAX + 16];
    snprintf(dir, sizeof(dir), "%s/slaves", dev);
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    char best[256] = "";
    while ((e = readdir(d)) != NULL)
        if (e->d_name[0] != '.' && (!best[0] || strcmp(e->d_name, best) < 0) && strlen(e->d_name) < sizeof(best))
            snprintf(best, sizeof(best), "%s", e->d_name);
    closedir(d);
    if (!best[0]) return 0;
    char link[PATH_MAX + 300], to[PATH_MAX];
    snprintf(link, sizeof(link), "%s/%s", dir, best);
    if (!realpath(link, to)) return 0;
    snprintf(dev, PATH_MAX, "%s", to);
    return 1;
}

/* What a path's mount point stands on when its device number names no block
 * device (btrfs gives each subvolume a made-up one): the device named in
 * /proc/self/mountinfo. 0, or -1. */
static int mount_source(const char *path, unsigned *maj, unsigned *min)
{
    char real[PATH_MAX], line[PATH_MAX * 2 + 1024], src[PATH_MAX] = "";
    size_t best = 0;
    if (!realpath(path, real)) return -1;
    FILE *f = fopen("/proc/self/mountinfo", "r");
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        char at[PATH_MAX], from[PATH_MAX];
        const char *dash = strstr(line, " - ");
        if (!dash || sscanf(line, "%*s %*s %*s %*s %4095s", at) != 1 || sscanf(dash, " - %*s %4095s", from) != 1) continue;
        /* Written with \040 for a space and the like. */
        char *o = at;
        for (const char *c = at; *c; c++) {
            if (c[0] == '\\' && c[1] >= '0' && c[1] <= '3' && c[2] >= '0' && c[2] <= '7' && c[3] >= '0' && c[3] <= '7') {
                *o++ = (char)((c[1] - '0') * 64 + (c[2] - '0') * 8 + (c[3] - '0'));
                c += 3;
            } else {
                *o++ = *c;
            }
        }
        *o = '\0';
        size_t n = strlen(at);
        while (n > 1 && at[n - 1] == '/') n--;
        if (n >= best && (n == 1 || (strncmp(real, at, n) == 0 && (!real[n] || real[n] == '/')))) {
            best = n;
            snprintf(src, sizeof(src), "%s", from);
        }
    }
    fclose(f);
    struct stat st;
    if (strncmp(src, "/dev/", 5) != 0 || stat(src, &st) != 0 || !S_ISBLK(st.st_mode)) return -1;
    *maj = major(st.st_rdev);
    *min = minor(st.st_rdev);
    return 0;
}

/* The block device path is on. 0, or -1 when it cannot be looked at. */
static int device_of(const char *path, unsigned *maj, unsigned *min)
{
    struct stat st;
    char link[64];
    if (stat(path, &st) != 0) return -1;
    *maj = major(st.st_dev);
    *min = minor(st.st_dev);
    snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", *maj, *min);
    if (access(link, F_OK) != 0) mount_source(path, maj, min);
    return 0;
}

/* dev (a sysfs device folder, PATH_MAX) is a loop device: the device the
 * file mounted through it is on, in its place. 1 if so. */
static int loop_host(char *dev)
{
    char dir[PATH_MAX + 16], file[PATH_MAX], link[64], to[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s/loop", dev);
    unsigned maj, min;
    if (read_sys(dir, "backing_file", file, sizeof(file)) != 0 || device_of(file, &maj, &min) != 0) return 0;
    snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", maj, min);
    if (!realpath(link, to)) return 0;
    snprintf(dev, PATH_MAX, "%s", to);
    return 1;
}

/* From a partition to its disk. */
static void whole_disk(char *dev)
{
    char probe[PATH_MAX + 16];
    struct stat st;
    snprintf(probe, sizeof(probe), "%s/partition", dev);
    char *slash = stat(probe, &st) == 0 ? strrchr(dev, '/') : NULL;
    if (slash) *slash = '\0';
}

/* The disk a device stands on in the end, through LVM, LUKS, RAID and files
 * mounted through a loop device, each through the first one under it, in
 * place of dev (a sysfs device folder, PATH_MAX). 1 when there was a file
 * on the way. */
static int bottom_disk(char *dev, int files)
{
    int file = 0;
    for (int depth = 0; depth < 16; depth++) {
        if (first_slave(dev)) continue;
        whole_disk(dev);
        if (first_slave(dev)) continue; /* a partition of a RAID */
        if (!files || !loop_host(dev)) break;
        file = 1;
    }
    return file;
}

/* The partition table's ID of the whole disk devno ("major:minor"), as
 * udev keeps it in its database (udev: "/run/udev/data"), with the disk's
 * size: bd_drive_hw.disk_id (critique 0.25.0, 4). Nothing when udev has no
 * record of it or the disk has no partition table. */
static void read_udev_disk_id(const char *udev, const char *devno, bd_drive_hw *hw)
{
    char path[PATH_MAX], line[512], type[32] = "", uuid[80] = "";
    snprintf(path, sizeof(path), "%s/b%s", udev, devno);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "E:ID_PART_TABLE_TYPE=", 21) == 0) snprintf(type, sizeof(type), "%.31s", line + 21);
        else if (strncmp(line, "E:ID_PART_TABLE_UUID=", 21) == 0) snprintf(uuid, sizeof(uuid), "%.79s", line + 21);
    }
    fclose(f);
    if (!uuid[0] || hw->disk_bytes <= 0 || strspn(uuid, "0-") == strlen(uuid)) return;
    for (char *c = uuid; *c; c++)
        if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
    snprintf(hw->disk_id, sizeof(hw->disk_id), "%s:%s/%lld", strcmp(type, "dos") == 0 ? "mbr" : strcmp(type, "gpt") == 0 ? "gpt" : "pt",
             uuid, (long long)hw->disk_bytes);
}

/* How many partitions the disk dev (a sysfs device folder) has: 0 when it is
 * not known, 1 when all of it is one volume. */
static int partitions_of(const char *dev)
{
    DIR *d = opendir(dev);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char p[PATH_MAX + 300];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof(p), "%s/%s/partition", dev, e->d_name);
        n += stat(p, &st) == 0;
    }
    closedir(d);
    return n ? n : 1;
}

/* bd_drive_hw_read for a folder on block device major:minor, read from the
 * sysfs at sys ("/sys"), the list of file system UUIDs at uuids
 * ("/dev/disk/by-uuid") and udev's database at udev ("/run/udev/data").
 * by_name: see read_fs_uuid. Tests give a made-up sysfs, list and database
 * (tests/hw_hook.c). */
int bd_drive_hw_read_dev(unsigned maj, unsigned min, const char *sys, const char *uuids, const char *udev, int by_name, bd_drive_hw *hw)
{
    hw_clear(hw);
    char link[PATH_MAX], dev[PATH_MAX];
    snprintf(link, sizeof(link), "%s/dev/block/%u:%u", sys, maj, min);
    int in_sys = realpath(link, dev) != NULL;
    const char *kname = in_sys ? strrchr(dev, '/') : NULL;
    read_fs_uuid(makedev(maj, min), uuids, kname ? kname + 1 : NULL, by_name, hw->volume_serial, sizeof(hw->volume_serial));
    if (!in_sys) return hw->volume_serial[0] ? 0 : -1;
    /* All of it is of the disk the volume stands on in the end: two volumes
     * on it are lost together, whatever lies between (fix check 0.24.0,
     * U104). */
    hw->virtual_file = bottom_disk(dev, !by_name && !image_as_disk());
    char device[PATH_MAX + 16], size[32], devno[32] = "";
    /* The whole disk as plugged in now: its block device number, then
     * the volume's, so that two partitions of one disk are told to be on
     * one disk even when it says no model, no serial and no volume serial
     * (fix check 0.24.0, U104), and two folders on one volume too
     * (critique 0.25.0, 28). */
    hw->partitions = partitions_of(dev);
    if (read_sys(dev, "dev", devno, sizeof(devno)) == 0)
        snprintf(hw->disk_now, sizeof(hw->disk_now), "blk:%s@%u:%u", devno, maj, min);
    snprintf(device, sizeof(device), "%s/device", dev);
    read_sys(device, "vendor", hw->vendor, sizeof(hw->vendor));
    read_sys(device, "model", hw->model, sizeof(hw->model));
    read_sys(device, "rev", hw->firmware, sizeof(hw->firmware));
    if (read_sys(device, "serial", hw->serial, sizeof(hw->serial)) != 0) read_sys(dev, "serial", hw->serial, sizeof(hw->serial));
    if (read_sys(dev, "size", size, sizeof(size)) == 0) hw->disk_bytes = strtoll(size, NULL, 10) * 512;
    if (udev && devno[0]) read_udev_disk_id(udev, devno, hw);
    snprintf(hw->bus, sizeof(hw->bus), "%s", strstr(dev, "/usb") ? "USB" : strstr(dev, "/nvme") ? "NVMe" : strstr(dev, "/ata") ? "SATA" : "");
    snprintf(hw->note, sizeof(hw->note), "%s", hw->virtual_file ? "a disk image file; the disk named is the one that holds it"
                                                                                : "SMART health is read on Windows");
    /* -1 still when nothing tells the disk for good: disk_now is then all
     * there is, and the callers use it while the disk is plugged in. */
    return hw->model[0] || hw->serial[0] || hw->volume_serial[0] || hw->disk_id[0] ? 0 : -1;
}

int bd_drive_hw_read(const char *root, bd_drive_hw *hw)
{
    hw_clear(hw);
    unsigned maj, min;
    if (device_of(root, &maj, &min) != 0) return -1;
    return bd_drive_hw_read_dev(maj, min, "/sys", "/dev/disk/by-uuid", "/run/udev/data", 0, hw);
}

int bd_drive_hw_identity(const char *root, bd_drive_hw *hw)
{
    return bd_drive_hw_read(root, hw);
}

#else
int bd_drive_hw_read(const char *root, bd_drive_hw *hw)
{
    (void)root;
    hw_clear(hw);
    return -1;
}

int bd_drive_hw_identity(const char *root, bd_drive_hw *hw)
{
    return bd_drive_hw_read(root, hw);
}
#endif

int (*bd_test_plugged_key)(const char *root, char *out, size_t cap) = NULL;

int bd_drive_plugged_key(const char *root, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    if (bd_test_plugged_key) return bd_test_plugged_key(root, out, cap);
#ifdef __linux__
    /* The start of the system, and the disk's number in the order disks
     * turned up since: a disk plugged in again gets a new one. */
    char link[64], dev[PATH_MAX], boot[64], seq[32];
    unsigned maj, min;
    if (device_of(root, &maj, &min) != 0) return -1;
    snprintf(link, sizeof(link), "/sys/dev/block/%u:%u", maj, min);
    if (!realpath(link, dev)) return -1;
    bottom_disk(dev, 1);
    if (read_sys(dev, "diskseq", seq, sizeof(seq)) != 0 ||
        read_sys("/proc/sys/kernel/random", "boot_id", boot, sizeof(boot)) != 0)
        return -1;
    int w = snprintf(out, cap, "%s/%s", boot, seq);
    return w > 0 && (size_t)w < cap ? 0 : -1;
#elif defined(_WIN32)
    /* When Windows last saw the disk arrive (plugged in, or there at its
     * start), and how often what is in it was changed, for a card in a
     * reader that stays plugged in. */
    char vol[3 * MAX_PATH + 1];
    DWORD disk;
    if (bd_volume_here(root, vol, sizeof(vol)) != 0 || disk_number(vol, &disk) != 0) return -1;
    FILETIME at;
    if (disk_arrival(disk, &at) != 0) return -1;
    DWORD changes = 0, got = 0;
    HANDLE h = open_disk(disk, 0);
    if (h != INVALID_HANDLE_VALUE) {
        if (!DeviceIoControl(h, IOCTL_STORAGE_CHECK_VERIFY2, NULL, 0, &changes, sizeof(changes), &got, NULL) || got < sizeof(changes))
            changes = 0;
        CloseHandle(h);
    }
    int w = snprintf(out, cap, "arrived:%08lx%08lx/%lu", (unsigned long)at.dwHighDateTime, (unsigned long)at.dwLowDateTime,
                     (unsigned long)changes);
    return w > 0 && (size_t)w < cap ? 0 : -1;
#else
    (void)root;
    return -1;
#endif
}

#ifndef _WIN32
#include <sys/stat.h>

/* The device the root is on and the root folder itself: another disk
 * mounted at the same place has another (or the same folder made again,
 * which is only read once more). */
int bd_drive_volume_key(const char *root, char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    struct stat st;
    if (stat(root, &st) != 0) return -1;
    int w = snprintf(out, cap, "%llu:%llu", (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
    return w > 0 && (size_t)w < cap ? 0 : -1;
}
#endif

/* Exposed for tests: parse a raw SMART block into hw. */
int bd_drive_hw_parse_ata(bd_drive_hw *hw, const unsigned char data[512], int predicted_failure)
{
    hw_clear(hw);
    hw->smart = parse_ata_smart(hw, data);
    set_health(hw, predicted_failure);
    return hw->smart ? 0 : -1;
}

int bd_drive_hw_parse_nvme(bd_drive_hw *hw, const unsigned char log[512])
{
    hw_clear(hw);
    parse_nvme_health(hw, log);
    set_health(hw, 0);
    return 0;
}
