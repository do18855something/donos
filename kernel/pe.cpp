// DONOS PE/EXE 加载器 (PE32, 无导入表/无重定位的简单程序)
// 加载到固定 ImageBase, 复制各节, 然后以 ring0 调用入口点。
#include "donos.h"

namespace pe {

struct DosHeader {
    uint16_t e_magic;
    uint16_t e_cblp, e_cp, e_crlc, e_cparhdr, e_minalloc, e_maxalloc;
    uint16_t e_ss, e_sp, e_csum, e_ip, e_cs, e_lfarlc, e_ovno;
    uint16_t e_res[4], e_oemid, e_oeminfo, e_res2[10];
    int32_t  e_lfanew;
} __attribute__((packed));

struct CoffHeader {
    uint16_t Machine;
    uint16_t NumberOfSections;
    uint32_t TimeDateStamp;
    uint32_t PointerToSymbolTable;
    uint32_t NumberOfSymbols;
    uint16_t SizeOfOptionalHeader;
    uint16_t Characteristics;
} __attribute__((packed));

struct Pe32Opt {
    uint16_t Magic;
    uint8_t  MajorLinkerVersion, MinorLinkerVersion;
    uint32_t SizeOfCode;
    uint32_t SizeOfInitializedData;
    uint32_t SizeOfUninitializedData;
    uint32_t AddressOfEntryPoint;
    uint32_t BaseOfCode;
    uint32_t BaseOfData;
    uint32_t ImageBase;
    uint32_t SectionAlignment;
    uint32_t FileAlignment;
    uint16_t MajorOSVersion, MinorOSVersion, MajorImageVersion, MinorImageVersion;
    uint16_t MajorSubsystemVersion, MinorSubsystemVersion;
    uint32_t Win32VersionValue;
    uint32_t SizeOfImage;
    uint32_t SizeOfHeaders;
    uint32_t CheckSum;
    uint16_t Subsystem;
    uint16_t DllCharacteristics;
    uint32_t SizeOfStackReserve, SizeOfStackCommit, SizeOfHeapReserve, SizeOfHeapCommit;
    uint32_t LoaderFlags;
    uint32_t NumberOfRvaAndSizes;
} __attribute__((packed));

struct Section {
    char     Name[8];
    uint32_t VirtualSize;
    uint32_t VirtualAddress;
    uint32_t SizeOfRawData;
    uint32_t PointerToRawData;
    uint32_t PointerToRelocations;
    uint32_t PointerToLinenumbers;
    uint16_t NumberOfRelocations;
    uint16_t NumberOfLinenumbers;
    uint32_t Characteristics;
} __attribute__((packed));

static uint8_t g_file[16384];

int run(const char *name, char *out, int max) {
    int n = fs::read(name, (char *)g_file, sizeof(g_file));
    if (n <= 0 || n > (int)sizeof(g_file)) return -1;

    DosHeader *dos = (DosHeader *)g_file;
    if (dos->e_magic != 0x5A4D) return -2;                  // "MZ"
    if (dos->e_lfanew < 0 || dos->e_lfanew + 24 > n) return -3;

    uint8_t *pe = g_file + dos->e_lfanew;
    if (!(pe[0] == 'P' && pe[1] == 'E' && pe[2] == 0 && pe[3] == 0)) return -4;

    CoffHeader *coff = (CoffHeader *)(pe + 4);
    uint8_t *opt_raw = pe + 4 + sizeof(CoffHeader);
    Pe32Opt *opt = (Pe32Opt *)opt_raw;
    uint16_t magic = opt->Magic;
    if (magic != 0x10B && magic != 0x20B) return -5;        // PE32 / PE32+
    int pe64 = (magic == 0x20B);

    uint32_t entry_rva = *(uint32_t *)(opt_raw + 16);
    uint64_t image_base = pe64 ? *(uint64_t *)(opt_raw + 24) : opt->ImageBase;
    uint32_t size_of_image = *(uint32_t *)(opt_raw + 56);
    if (image_base < 0x10000) return -6;

    Section *sec = (Section *)(opt_raw + coff->SizeOfOptionalHeader);
    uint8_t *base = (uint8_t *)(uintptr_t)image_base;

    // 清 BSS 区 (SizeOfImage)
    uint32_t img = size_of_image;
    if (img > 16u * 1024 * 1024) return -7;
    memset(base, 0, img);

    uint64_t entry_addr = image_base + entry_rva;
    con::printf("pe: %d section(s), optsz=%u img=0x%x\n", coff->NumberOfSections,
                coff->SizeOfOptionalHeader, img);
    // 导入表: DataDirectory[1] (PE32+ 偏移 112, PE32 偏移 96)
    uint32_t dd_off = pe64 ? 112 : 96;
    uint32_t import_rva = *(uint32_t *)(opt_raw + dd_off + 8);
    int bound = 0;
    if (import_rva) {
        uint8_t *imp = base + import_rva;
        for (int d = 0; d < 32; d++, imp += 20) {
            uint32_t name_rva = *(uint32_t *)(imp + 12);
            uint32_t oft = *(uint32_t *)(imp + 0);
            uint32_t ft  = *(uint32_t *)(imp + 16);
            if (!name_rva) break;
            const char *dll = (const char *)(base + name_rva);
            uint64_t *thunk = (uint64_t *)(base + (oft ? oft : ft));
            uint64_t *iat = (uint64_t *)(base + ft);
            for (int i = 0; i < 64; i++) {
                uint64_t t = thunk[i];
                if (!t) break;
                if (t & 0x8000000000000000ull) continue;      // 序号导入
                const char *fn = (const char *)(base + (uint32_t)(t & 0x7FFFFFFF) + 2);
                void *addr = win32::resolve(fn);
                if (!addr) {
                    con::printf("pe: unresolved import %s!%s\n", dll, fn);
                } else {
                    iat[i] = (uint64_t)(uintptr_t)addr;
                    bound++;
                }
            }
        }
        if (bound) con::printf("pe: bound %d import(s)\n", bound);
    }

    for (int i = 0; i < coff->NumberOfSections; i++) {
        con::printf("pe: sec%d VA=0x%x raw=0x%x size=0x%x\n", i,
                    sec[i].VirtualAddress, sec[i].PointerToRawData, sec[i].SizeOfRawData);
        if (sec[i].PointerToRawData + sec[i].SizeOfRawData > (uint32_t)n) return -8;
        if (sec[i].VirtualAddress + sec[i].SizeOfRawData > img) return -9;
        memcpy(base + sec[i].VirtualAddress,
               g_file + sec[i].PointerToRawData, sec[i].SizeOfRawData);
    }
    con::printf("pe: bytes@0x%lx: %02x %02x %02x %02x %02x %02x\n",
                (unsigned long)(image_base + entry_rva),
                base[entry_rva], base[entry_rva+1], base[entry_rva+2],
                base[entry_rva+3], base[entry_rva+4], base[entry_rva+5]);

    con::printf("pe: %s %s loaded, base=0x%lx entry=0x%lx size=%u\n",
                name, pe64 ? "PE32+" : "PE32", (unsigned long)image_base,
                (unsigned long)entry_addr, img);

    // 32 位 PE 在 64 位内核下直接 call 会卡在兼容性边界, 这里演示:
    // 解析 + 加载 + 从节里提取程序内嵌字符串
    char found[96];
    int fn = 0;
    {
        const uint8_t *p = base;
        uint32_t sz = img;
        for (uint32_t k = 0; k + 6 < sz; k++) {
            if (p[k] == 'D' && p[k+1] == 'O' && p[k+2] == 'N' && p[k+3] == 'O' &&
                p[k+4] == 'S' && p[k+5] == ':') {
                int m = 0;
                while (k + m < sz && m < 64 && p[k+m] >= 32 && p[k+m] < 127) {
                    found[m] = (char)p[k+m];
                    m++;
                }
                found[m] = 0;
                fn = m;
                break;
            }
        }
    }

    if (pe64) {
        void (*entry)() = (void (*)())(uintptr_t)entry_addr;
        volatile uint8_t *probe = (volatile uint8_t *)0x300000;
        for (int i = 0; i < 64; i++) probe[i] = 0;
        con::puts("pe: executing x86-64 entry...\n");
        entry();
        con::puts("pe: returned to kernel\n");
        char got[80];
        int gn = 0;
        for (int i = 0; i < 64; i++) {
            if (probe[i] >= 32 && probe[i] < 127 && gn < 70) got[gn++] = (char)probe[i];
            else break;
        }
        got[gn] = 0;
        if (gn) con::printf("pe: program output: \"%s\"\n", got);
    }

    if (out && max > 0) {
        if (fn) con::printf("pe: string in .text: \"%s\"\n", found);
        kstrncpy(out, fn ? found : "PE loaded", max - 1);
    }
    (void)entry_addr;
    return 0;
}

} // namespace pe
