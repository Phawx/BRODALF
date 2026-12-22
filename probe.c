#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <initguid.h>
#include <devpkey.h>
#include <stdio.h>
DEFINE_GUID(IF_DISK, 0x53f56307, 0xb6bf, 0x11d0, 0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b);
typedef DWORD(WINAPI *dep_fn)(HANDLE, DWORD, ULONG, void *, PULONG);
typedef struct { DWORD f, p; struct { DWORD id; GUID v; } t; DWORD level; PWSTR dev, host, vol, rel; } dep_v2;
typedef struct { DWORD Version, N; dep_v2 e[1]; } dep_info;
static void dep(const wchar_t *what, HANDLE h)
{
    HMODULE m = LoadLibraryW(L"virtdisk.dll");
    dep_fn get = (dep_fn)(void (*)(void))GetProcAddress(m, "GetStorageDependencyInformation");
    for (DWORD fl = 0; fl < 8; fl++) {
        static union { dep_info i; unsigned char raw[32768]; } b;
        memset(&b, 0, sizeof b); b.i.Version = 2; ULONG used = 0;
        DWORD r = get(h, fl, sizeof b, &b, &used);
        printf("  dep %ls flags %lu -> %lu entries %lu used %lu\n", what, fl, r, r ? 0 : b.i.N, used);
        if (!r) for (DWORD i = 0; i < b.i.N; i++)
            printf("     level %lu type %lx dev '%ls' host '%ls' vol '%ls' rel '%ls'\n", b.i.e[i].level, b.i.e[i].f,
                   b.i.e[i].dev ? b.i.e[i].dev : L"-", b.i.e[i].host ? b.i.e[i].host : L"-", b.i.e[i].vol ? b.i.e[i].vol : L"-", b.i.e[i].rel ? b.i.e[i].rel : L"-");
    }
}
static void arrival(DWORD num)
{
    HDEVINFO s = SetupDiGetClassDevsW(&IF_DISK, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    SP_DEVICE_INTERFACE_DATA d = {sizeof d};
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(s, NULL, &IF_DISK, i, &d); i++) {
        union { SP_DEVICE_INTERFACE_DETAIL_DATA_W d; char raw[2048]; } b; b.d.cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA di = {sizeof di};
        if (!SetupDiGetDeviceInterfaceDetailW(s, &d, &b.d, sizeof b, NULL, &di)) { printf("detail %lu\n", GetLastError()); continue; }
        HANDLE h = CreateFileW(b.d.DevicePath, 0, 3, NULL, OPEN_EXISTING, 0, NULL);
        STORAGE_DEVICE_NUMBER n; DWORD got; memset(&n, 0xff, sizeof n);
        BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &n, sizeof n, &got, NULL);
        CloseHandle(h);
        DEVPROPTYPE t; FILETIME f = {0}, l = {0}; SYSTEMTIME y;
        BOOL a = SetupDiGetDevicePropertyW(s, &di, &DEVPKEY_Device_LastArrivalDate, &t, (BYTE *)&f, sizeof f, NULL, 0);
        FileTimeToSystemTime(&f, &y);
        printf("  disk if %ls num %ld ok %d arrival ok %d %08lx%08lx %02d:%02d:%02d.%03d%s\n", b.d.DevicePath, ok ? (long)n.DeviceNumber : -1, ok, a, f.dwHighDateTime, f.dwLowDateTime, y.wHour, y.wMinute, y.wSecond, y.wMilliseconds, ok && n.DeviceNumber == num ? "   <--" : "");
        (void)l;
    }
    SetupDiDestroyDeviceInfoList(s);
}
int wmain(int c, wchar_t **v)
{
    SYSTEMTIME now; GetSystemTime(&now); printf("now %02d:%02d:%02d\n", now.wHour, now.wMinute, now.wSecond);
    for (int i = 1; i < c; i++) {
        printf("=== %ls\n", v[i]);
        wchar_t vol[300] = L"", guid[300] = L"", dos[400] = L"", fs[50] = L""; DWORD ser = 0;
        BOOL ok = GetVolumePathNameW(v[i], vol, 300); printf(" volpath %d %ls err %lu\n", ok, vol, ok ? 0 : GetLastError());
        ok = GetVolumeNameForVolumeMountPointW(vol, guid, 300); printf(" guid %d %ls err %lu\n", ok, guid, ok ? 0 : GetLastError());
        ok = GetVolumeInformationW(vol, NULL, 0, &ser, NULL, NULL, fs, 50); printf(" volinfo %d %08lX %ls err %lu type %u\n", ok, ser, fs, ok ? 0 : GetLastError(), GetDriveTypeW(vol));
        if (v[i][1] == L':') { wchar_t d[3] = {v[i][0], L':', 0}; QueryDosDeviceW(d, dos, 400); printf(" dos %ls\n", dos); }
        HANDLE f = CreateFileW(v[i], 0, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        BY_HANDLE_FILE_INFORMATION bi; memset(&bi, 0, sizeof bi);
        ok = GetFileInformationByHandle(f, &bi); printf(" folder info %d serial %08lX id %08lx%08lx created %08lx%08lx\n", ok, bi.dwVolumeSerialNumber, bi.nFileIndexHigh, bi.nFileIndexLow, bi.ftCreationTime.dwHighDateTime, bi.ftCreationTime.dwLowDateTime);
        ser = 0; ok = GetVolumeInformationByHandleW(f, NULL, 0, &ser, NULL, NULL, fs, 50); printf(" volinfo by handle %d %08lX %ls\n", ok, ser, fs);
        CloseHandle(f);
        if (wcsncmp(v[i], L"\\\\", 2) == 0) {
            DWORD all = GetLogicalDrives();
            for (int k = 2; k < 26; k++) if (all >> k & 1) {
                wchar_t r[4] = {(wchar_t)(L'A' + k), L':', L'\\', 0}; DWORD s2 = 0;
                GetVolumeInformationW(r, NULL, 0, &s2, NULL, NULL, NULL, 0);
                HANDLE hint = CreateFileW(r, 0, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
                FILE_ID_DESCRIPTOR id; memset(&id, 0, sizeof id); id.dwSize = sizeof id; id.Type = FileIdType; id.FileId.LowPart = bi.nFileIndexLow; id.FileId.HighPart = bi.nFileIndexHigh;
                HANDLE o = OpenFileById(hint, &id, 0, 7, NULL, FILE_FLAG_BACKUP_SEMANTICS); DWORD e = GetLastError(); BY_HANDLE_FILE_INFORMATION b2; memset(&b2, 0, sizeof b2);
                BOOL g = o != INVALID_HANDLE_VALUE && GetFileInformationByHandle(o, &b2); wchar_t name[600] = L""; if (g) GetFinalPathNameByHandleW(o, name, 600, 0);
                printf("   on %ls serial %08lX openbyid %d err %lu same %d %ls\n", r, s2, o != INVALID_HANDLE_VALUE, o != INVALID_HANDLE_VALUE ? 0 : e, g && !memcmp(&b2.ftCreationTime, &bi.ftCreationTime, 8) && b2.nFileIndexLow == bi.nFileIndexLow, name);
                CloseHandle(o); CloseHandle(hint);
            }
        }
        if (!guid[0]) continue;
        guid[wcslen(guid) - 1] = 0;
        const DWORD acc[] = {0, FILE_READ_ATTRIBUTES, READ_CONTROL, FILE_TRAVERSE, FILE_READ_DATA, SYNCHRONIZE, GENERIC_READ};
        for (int a = 0; a < 7; a++) {
            for (int how = 0; how < 2; how++) {
            HANDLE h = CreateFileW(guid, acc[a], 7, NULL, OPEN_EXISTING, how ? FILE_FLAG_BACKUP_SEMANTICS : 0, NULL); ULONG fl = 0; DWORD got = 0;
            if (h == INVALID_HANDLE_VALUE) { printf(" dirty access %lx: open err %lu\n", acc[a], GetLastError()); continue; }
            ok = DeviceIoControl(h, FSCTL_IS_VOLUME_DIRTY, NULL, 0, &fl, sizeof fl, &got, NULL);
            printf(" dirty access %lx how %d: %d flags %lx err %lu\n", acc[a], how, ok, fl, ok ? 0 : GetLastError()); CloseHandle(h);
            }
        }
        for (int a = 0; a < 3; a++) { /* the root folder and the ID file instead of the volume */
            HANDLE h = CreateFileW(vol, acc[a], 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL); ULONG fl = 0; DWORD got = 0;
            ok = DeviceIoControl(h, FSCTL_IS_VOLUME_DIRTY, NULL, 0, &fl, sizeof fl, &got, NULL);
            printf(" dirty on root folder access %lx: %d flags %lx err %lu\n", acc[a], ok, fl, ok ? 0 : GetLastError()); CloseHandle(h);
        }
        HANDLE vh = CreateFileW(guid, 0, 3, NULL, OPEN_EXISTING, 0, NULL); STORAGE_DEVICE_NUMBER dn; DWORD got;
        dn.DeviceNumber = 9999; ok = DeviceIoControl(vh, IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &dn, sizeof dn, &got, NULL);
        printf(" device number %d %lu err %lu\n", ok, dn.DeviceNumber, ok ? 0 : GetLastError());
        unsigned char eb[1024]; ok = DeviceIoControl(vh, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, eb, sizeof eb, &got, NULL);
        VOLUME_DISK_EXTENTS *ve = (void *)eb; printf(" extents %d n %lu err %lu\n", ok, ok ? ve->NumberOfDiskExtents : 0, ok ? 0 : GetLastError());
        for (DWORD k = 0; ok && k < ve->NumberOfDiskExtents; k++) printf("   disk %lu\n", ve->Extents[k].DiskNumber);
        dep(L"volume", vh); CloseHandle(vh);
        wchar_t pd[60]; swprintf(pd, 60, L"\\\\.\\PhysicalDrive%lu", dn.DeviceNumber);
        HANDLE dh = CreateFileW(pd, 0, 3, NULL, OPEN_EXISTING, 0, NULL); printf(" physical open %d err %lu\n", dh != INVALID_HANDLE_VALUE, GetLastError());
        if (dh != INVALID_HANDLE_VALUE) {
            STORAGE_PROPERTY_QUERY q; memset(&q, 0, sizeof q); unsigned char o[2048]; memset(o, 0, sizeof o);
            if (DeviceIoControl(dh, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, o, sizeof o, &got, NULL)) { STORAGE_DEVICE_DESCRIPTOR *d = (void *)o;
                printf(" bus %d serial '%s' model '%s'\n", d->BusType, d->SerialNumberOffset ? (char *)o + d->SerialNumberOffset : "", d->ProductIdOffset ? (char *)o + d->ProductIdOffset : ""); }
            dep(L"disk", dh); CloseHandle(dh); }
        arrival(dn.DeviceNumber);
    }
    return 0;
}
