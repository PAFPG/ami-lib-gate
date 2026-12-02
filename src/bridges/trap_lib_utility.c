#include "bridge_utils.h"
#include "m68k.h"
#include "shim_api.h"
#include "trap_dispatch_shared.h"

#include <stdio.h>
#include <string.h>
#include "host_platform.h"

#define TAG_DONE 0u
#define TAG_IGNORE 1u
#define TAG_MORE 2u
#define TAG_SKIP 3u

typedef struct
{
    uint32_t tag;
    uint32_t data;
} tag_item_t;

static uint32_t g_xad_progress_last_mode = 0xFFFFFFFFu;
static uint32_t g_xad_progress_last_cur = 0xFFFFFFFFu;
static uint32_t g_xad_progress_last_low = 0xFFFFFFFFu;
static uint32_t g_xad_progress_last_high = 0xFFFFFFFFu;
static uint32_t g_xad_progress_last_percent = 0xFFFFFFFFu;
static uint32_t g_xad_progress_last_fileinfo = 0xFFFFFFFFu;
static int      g_xad_progress_line_active = 0;
uint32_t        g_xad_progress_heartbeat = 0;
int             g_xad_progress_silent = 0;
static uint32_t g_xpk_progress_last_type = 0xFFFFFFFFu;
static uint32_t g_xpk_progress_last_done = 0xFFFFFFFFu;
static uint32_t g_xpk_progress_last_ccur = 0xFFFFFFFFu;
static uint32_t g_xpk_progress_last_ucur = 0xFFFFFFFFu;
static uint32_t g_xpk_progress_last_ulen = 0xFFFFFFFFu;
static int      g_xpk_progress_line_active = 0;
static uint32_t g_xpk_progress_start_ms = 0u;
static uint32_t g_xpk_progress_smoothed_bps = 0u;
static int      g_xpk_progress_speed_ready = 0;
static char     g_xpk_progress_file_hint[260];

enum
{
    XADFI_OFF_FILENAME = 20,
    XADFI_OFF_SIZE = 48,
    XADPIF_ISDIRECTORY = (1u << 3)
};

static const char* xad_progress_mode_name(uint32_t mode) {
    switch (mode) {
        case 1:
            return "ASK";
        case 2:
            return "PROGRESS";
        case 3:
            return "END";
        case 4:
            return "ERROR";
        case 5:
            return "NEWENTRY";
        case 6:
            return "GETINFOEND";
        default:
            return "UNKNOWN";
    }
}

static const char* xpk_progress_type_name(uint32_t type) {
    switch (type) {
        case XPKPROG_START:
            return "START";
        case XPKPROG_MID:
            return "MID";
        case XPKPROG_END:
            return "END";
        default:
            return "UNKNOWN";
    }
}

void xpk_progress_set_file_hint(const char* file_path) {
    const char* name = file_path;
    size_t      i = 0;
    g_xpk_progress_file_hint[0] = 0;
    if (!file_path || !file_path[0])
        return;

    while (*name) {
        if (*name == '\\' || *name == '/')
            file_path = name + 1;
        name++;
    }

    while (file_path[i] && i + 1 < sizeof(g_xpk_progress_file_hint)) {
        g_xpk_progress_file_hint[i] = file_path[i];
        i++;
    }
    g_xpk_progress_file_hint[i] = 0;
}

static void xpk_progress_console_log(uint32_t type, uint32_t packer_name_ptr,
                                     uint32_t activity_ptr,
                                     uint32_t file_name_ptr, uint32_t ccur,
                                     uint32_t ucur, uint32_t ulen,
                                     uint32_t done, uint32_t speed) {
    enum
    {
        BAR_WIDTH = 20
    };
    char        packer[32];
    char        activity[96];
    char        file_name[256];
    char        bar[BAR_WIDTH + 1];
    const char* packer_display = "XPK";
    const char* activity_display = "Processing";
    const char* file_display = "<buffer>";
    uint32_t    percent = done;
    uint32_t    speed_bps = speed;
    uint32_t    speed_kbs = 0u;
    uint32_t    total_bytes = 0u;
    long        cf = 0;
    uint32_t    bar_fill;
    unsigned    i;
    int         changed = 0;

    packer[0] = 0;
    activity[0] = 0;
    file_name[0] = 0;

    if (ptr_in_ram_range(packer_name_ptr, 1)) {
        read_68k_cstr_safe(packer_name_ptr, packer, sizeof(packer));
        if (packer[0])
            packer_display = packer;
    }
    if (ptr_in_ram_range(activity_ptr, 1)) {
        read_68k_cstr_safe(activity_ptr, activity, sizeof(activity));
        if (activity[0])
            activity_display = activity;
    }
    if (ptr_in_ram_range(file_name_ptr, 1)) {
        read_68k_cstr_safe(file_name_ptr, file_name, sizeof(file_name));
        if (file_name[0]) {
            file_display = file_name;
        } else if (g_xpk_progress_file_hint[0]) {
            file_display = g_xpk_progress_file_hint;
        }
    } else if (g_xpk_progress_file_hint[0]) {
        file_display = g_xpk_progress_file_hint;
    }

    if (percent > 100u) {
        if (ulen > 0u) {
            uint64_t p = ((uint64_t)ucur * 100u) / (uint64_t)ulen;
            if (p > 100u)
                p = 100u;
            percent = (uint32_t)p;
        } else {
            percent = 100u;
        }
    }

    total_bytes = ulen > 0u ? ulen : ucur;
    if (ucur > 0u && ccur <= ucur) {
        cf = (long)(((uint64_t)(ucur - ccur) * 100u) / (uint64_t)ucur);
    }

    if (type != g_xpk_progress_last_type)
        changed = 1;
    if (done != g_xpk_progress_last_done)
        changed = 1;
    if (ccur != g_xpk_progress_last_ccur)
        changed = 1;
    if (ucur != g_xpk_progress_last_ucur)
        changed = 1;
    if (ulen != g_xpk_progress_last_ulen)
        changed = 1;
    if (!changed)
        return;

    g_xpk_progress_last_type = type;
    g_xpk_progress_last_done = done;
    g_xpk_progress_last_ccur = ccur;
    g_xpk_progress_last_ucur = ucur;
    g_xpk_progress_last_ulen = ulen;

    bar_fill = (percent * BAR_WIDTH) / 100u;
    if (bar_fill > BAR_WIDTH)
        bar_fill = BAR_WIDTH;
    for (i = 0; i < BAR_WIDTH; i++)
        bar[i] = (i < bar_fill) ? 'o' : '.';
    bar[BAR_WIDTH] = 0;

    if (type == XPKPROG_MID) {
        uint32_t now_ms = GetTickCount();
        uint32_t display_bps = speed_bps;
        if (g_xpk_progress_start_ms > 0u && now_ms > g_xpk_progress_start_ms &&
            ucur > 0u) {
            uint32_t elapsed_ms = now_ms - g_xpk_progress_start_ms;
            uint64_t host_bps = ((uint64_t)ucur * 1000u) / elapsed_ms;
            if (host_bps > 0xFFFFFFFFu)
                host_bps = 0xFFFFFFFFu;
            speed_bps = (uint32_t)host_bps;
            if (!g_xpk_progress_speed_ready) {
                g_xpk_progress_smoothed_bps = speed_bps;
                g_xpk_progress_speed_ready = 1;
            } else {
                uint64_t smoothed =
                    ((uint64_t)g_xpk_progress_smoothed_bps * 3u + (uint64_t)speed_bps) /
                    4u;
                if (smoothed > 0xFFFFFFFFu)
                    smoothed = 0xFFFFFFFFu;
                g_xpk_progress_smoothed_bps = (uint32_t)smoothed;
            }
            display_bps = g_xpk_progress_smoothed_bps;
        } else if (g_xpk_progress_speed_ready) {
            display_bps = g_xpk_progress_smoothed_bps;
        }
        speed_kbs = (display_bps + 512u) / 1024u;
        fprintf(
            stderr,
            "%s: [%s] %3u%% | %s %s (%u bytes, %u%% done, %ld%% CF, %u kB/s)...\n",
            packer_display, bar, (unsigned)percent, activity_display, file_display,
            (unsigned)total_bytes, (unsigned)percent, cf, (unsigned)speed_kbs);
        g_xpk_progress_line_active = 1;
    } else if (type == XPKPROG_END) {
        int      is_unpack = 0;
        uint32_t from_size;
        uint32_t to_size;
        g_xpk_progress_line_active = 0;
        if ((activity_display[0] == 'U' || activity_display[0] == 'u') &&
            (activity_display[1] == 'N' || activity_display[1] == 'n')) {
            is_unpack = 1;
        }
        if (is_unpack) {
            from_size = ccur;
            to_size = ucur;
        } else {
            from_size = ucur;
            to_size = ccur;
        }
        fprintf(stderr, "%s: %s %s (%u -> %u)\n", packer_display, activity_display,
                file_display, (unsigned)from_size, (unsigned)to_size);
        fprintf(stderr, "\n");
    } else if (type == XPKPROG_START) {
        g_xpk_progress_start_ms = GetTickCount();
        g_xpk_progress_smoothed_bps = 0u;
        g_xpk_progress_speed_ready = 0;
        g_xpk_progress_line_active = 0;
        fprintf(stderr, "%s: %s started | file=%s\n", packer_display,
                activity_display, file_display);
    } else {
        g_xpk_progress_line_active = 0;
        fprintf(stderr, "[XPK][PROGRESS] type=%s done=%u u:%u/%u c:%u speed:%u\n",
                xpk_progress_type_name(type), (unsigned)done, (unsigned)ucur,
                (unsigned)ulen, (unsigned)ccur, (unsigned)speed);
    }
    fflush(stderr);

    if (type == XPKPROG_END) {
        g_xpk_progress_last_type = 0xFFFFFFFFu;
        g_xpk_progress_last_done = 0xFFFFFFFFu;
        g_xpk_progress_last_ccur = 0xFFFFFFFFu;
        g_xpk_progress_last_ucur = 0xFFFFFFFFu;
        g_xpk_progress_last_ulen = 0xFFFFFFFFu;
        g_xpk_progress_start_ms = 0u;
        g_xpk_progress_smoothed_bps = 0u;
        g_xpk_progress_speed_ready = 0;
    }
}

static void xad_progress_console_log(uint32_t mode, uint32_t cur, uint32_t low,
                                     uint32_t high, uint32_t status,
                                     uint32_t err, uint32_t client_ptr,
                                     uint32_t disk_info_ptr,
                                     uint32_t file_info_ptr,
                                     uint32_t file_name_ptr) {
    enum
    {
        BAR_WIDTH = 20
    };
    uint32_t    display_cur = cur;
    char        archiver[64];
    char        bar[BAR_WIDTH + 1];
    const char* archiver_name = "XAD";
    uint32_t    total_cyl = 0;
    uint32_t    current_cyl = low;
    uint32_t    percent = 0;
    int         is_file_progress = 0;
    uint32_t    sector_size = 0;
    uint32_t    cyl_sectors = 0;
    uint64_t    cyl_bytes = 0;
    uint64_t    total_bytes = 0;
    uint32_t    file_size = 0;
    uint32_t    file_done = cur;
    uint32_t    bar_fill = 0;
    char        file_name[256];
    const char* file_display_name = "<entry>";
    unsigned    i;

    if (g_xad_progress_silent)
        return;

    archiver[0] = 0;
    if (ptr_in_ram_range(client_ptr, 28)) {
        uint32_t name_ptr = m68k_mem_rd32be_at(client_ptr + 24);
        if (ptr_in_ram_range(name_ptr, 1)) {
            read_68k_cstr_safe(name_ptr, archiver, sizeof(archiver));
            if (archiver[0])
                archiver_name = archiver;
        }
    }

    file_name[0] = 0;
    if (ptr_in_ram_range(file_info_ptr, 56)) {
        uint32_t xfi_name = m68k_mem_rd32be_at(file_info_ptr + XADFI_OFF_FILENAME);
        file_size = m68k_mem_rd32be_at(file_info_ptr + XADFI_OFF_SIZE);
        if (ptr_in_ram_range(xfi_name, 1))
            read_68k_cstr_safe(xfi_name, file_name, sizeof(file_name));
        if (file_name[0])
            file_display_name = file_name;
        is_file_progress = 1;
    } else if (ptr_in_ram_range(file_name_ptr, 1)) {
        read_68k_cstr_safe(file_name_ptr, file_name, sizeof(file_name));
        if (file_name[0])
            file_display_name = file_name;
        is_file_progress = 1;
    }

    if (is_file_progress) {
        uint64_t p;
        if (file_size > 0) {
            p = ((uint64_t)file_done * 100u) / (uint64_t)file_size;
            if (p > 100u)
                p = 100u;
            percent = (uint32_t)p;
        } else {
            percent = 0;
        }
    }

    if (!is_file_progress) {
        if (high >= low) {
            total_cyl = (high - low) + 1u;
        }

        if (ptr_in_ram_range(disk_info_ptr, 52)) {
            sector_size = m68k_mem_rd32be_at(disk_info_ptr + 20);
            cyl_sectors = m68k_mem_rd32be_at(disk_info_ptr + 32);
        }

        if (sector_size > 0 && cyl_sectors > 0) {
            cyl_bytes = (uint64_t)sector_size * (uint64_t)cyl_sectors;
        }
        if (cyl_bytes > 0 && total_cyl > 0) {
            total_bytes = cyl_bytes * (uint64_t)total_cyl;
        }

        if (cyl_bytes > 0 && total_cyl > 0) {
            if (cur > 0) {
                uint64_t rel = ((uint64_t)cur - 1u) / cyl_bytes;
                if (rel >= (uint64_t)total_cyl)
                    rel = (uint64_t)total_cyl - 1u;
                current_cyl = low + (uint32_t)rel;
            } else {
                current_cyl = low;
            }
            if (total_bytes > 0) {
                uint64_t p = ((uint64_t)cur * 100u) / total_bytes;
                if (p > 100u)
                    p = 100u;
                percent = (uint32_t)p;
            }
            display_cur = current_cyl;
        } else if (total_cyl > 0) {
            current_cyl = low;
            percent = 0;
            display_cur = current_cyl;
        }
    }

    bar_fill = (percent * BAR_WIDTH) / 100u;
    if (bar_fill > BAR_WIDTH)
        bar_fill = BAR_WIDTH;
    for (i = 0; i < BAR_WIDTH; i++)
        bar[i] = (i < bar_fill) ? 'o' : '.';
    bar[BAR_WIDTH] = 0;

    int changed = 0;
    if (mode != g_xad_progress_last_mode)
        changed = 1;
    if (display_cur != g_xad_progress_last_cur)
        changed = 1;
    if (percent != g_xad_progress_last_percent)
        changed = 1;
    if (low != g_xad_progress_last_low)
        changed = 1;
    if (high != g_xad_progress_last_high)
        changed = 1;
    if (file_info_ptr != g_xad_progress_last_fileinfo)
        changed = 1;
    if (!changed)
        return;

    g_xad_progress_last_mode = mode;
    g_xad_progress_last_cur = display_cur;
    g_xad_progress_last_percent = percent;
    g_xad_progress_last_low = low;
    g_xad_progress_last_high = high;
    g_xad_progress_last_fileinfo = file_info_ptr;

    if (is_file_progress && mode == 2u) {
        const char* kind = (status & XADPIF_ISDIRECTORY) ? "directory" : "file";
        if (file_size > 0) {
            fprintf(stderr, "\r%s: [%s] %3u%% | Extracting %s %s (%u/%u bytes)...",
                    archiver_name, bar, (unsigned)percent, kind, file_display_name,
                    (unsigned)file_done, (unsigned)file_size);
        } else {
            fprintf(stderr, "\r%s: [%s] %3u%% | Extracting %s %s (%u bytes)...",
                    archiver_name, bar, (unsigned)percent, kind, file_display_name,
                    (unsigned)file_done);
        }
        g_xad_progress_line_active = 1;
    } else if (mode == 2u && total_cyl > 0) {
        fprintf(stderr, "\r%s: [%s] %3u%% | Unpacking cylinder %u of %u...",
                archiver_name, bar, (unsigned)percent, (unsigned)current_cyl,
                (unsigned)high);
        g_xad_progress_line_active = 1;
    } else if (is_file_progress && mode == 3u) {
        if (g_xad_progress_line_active) {
            fprintf(stderr, "\n");
            g_xad_progress_line_active = 0;
        }
        if (file_size > 0) {
            fprintf(stderr, "%s: Extracted %s (%u bytes) | status: OK\n",
                    archiver_name, file_display_name, (unsigned)file_size);
        } else {
            fprintf(stderr, "%s: Extracted %s (%u bytes) | status: OK\n",
                    archiver_name, file_display_name, (unsigned)file_done);
        }
    } else if (mode == 3u && total_cyl > 0) {
        if (total_bytes > 0 && cur >= (uint32_t)total_bytes)
            percent = 100u;
        bar_fill = (percent * BAR_WIDTH) / 100u;
        if (bar_fill > BAR_WIDTH)
            bar_fill = BAR_WIDTH;
        for (i = 0; i < BAR_WIDTH; i++)
            bar[i] = (i < bar_fill) ? 'o' : '.';
        bar[BAR_WIDTH] = 0;
        fprintf(stderr, "\r%s: [%s] %3u%% | Unpacking cylinder %u of %u...\n",
                archiver_name, bar, (unsigned)percent, (unsigned)high,
                (unsigned)high);
        fprintf(stderr, "%s: Final size: %u bytes | status: OK\n", archiver_name,
                (unsigned)cur);
        g_xad_progress_line_active = 0;
    } else if (mode == 4u) {
        char err_txt[128];
        if (g_xad_progress_line_active) {
            fprintf(stderr, "\n");
            g_xad_progress_line_active = 0;
        }
        err_txt[0] = 0;
        if (xad_get_error_text(err, err_txt, sizeof(err_txt)) && err_txt[0]) {
            fprintf(stderr,
                    "%s: Final size: %u bytes | status: FAILED (%s, err=0x%08X)\n",
                    archiver_name, (unsigned)cur, err_txt, (unsigned)err);
        } else {
            fprintf(stderr,
                    "%s: Final size: %u bytes | status: FAILED (err=0x%08X)\n",
                    archiver_name, (unsigned)cur, (unsigned)err);
        }
    } else {
        if (g_xad_progress_line_active) {
            fprintf(stderr, "\n");
            g_xad_progress_line_active = 0;
        }
        fprintf(stderr,
                "[XAD][PROGRESS] mode=%s cur=%u low=%u high=%u status=0x%08X "
                "err=0x%08X\n",
                xad_progress_mode_name(mode), (unsigned)cur, (unsigned)low,
                (unsigned)high, (unsigned)status, (unsigned)err);
    }
    fflush(stderr);

    if (mode == 3u || mode == 4u) {
        g_xad_progress_last_mode = 0xFFFFFFFFu;
        g_xad_progress_last_cur = 0xFFFFFFFFu;
        g_xad_progress_last_percent = 0xFFFFFFFFu;
        g_xad_progress_last_low = 0xFFFFFFFFu;
        g_xad_progress_last_high = 0xFFFFFFFFu;
        g_xad_progress_last_fileinfo = 0xFFFFFFFFu;
    }
}

static uint32_t utility_call_hook_pkt(uint32_t entry, uint32_t hook,
                                      uint32_t object, uint32_t message) {
    return bridge_call_hook_pkt(0x00000540u, EXEC_CALL_SP_UTILITY_HOOK, entry,
                                hook, object, message, 200000u, 128u);
}

static int is_end_tag(uint32_t tag) { return tag == TAG_DONE; }

static uint32_t skip_to_valid_tag(uint32_t tag_ptr) {
    uint32_t guard = 0;
    while (ptr_in_ram_range(tag_ptr, 8) && guard++ < 16384u) {
        uint32_t tag = m68k_mem_rd32be_at(tag_ptr + 0);
        uint32_t data = m68k_mem_rd32be_at(tag_ptr + 4);

        if (tag == TAG_IGNORE) {
            tag_ptr += 8;
            continue;
        }
        if (tag == TAG_SKIP) {
            tag_ptr += 8u + (data * 8u);
            continue;
        }
        if (tag == TAG_MORE) {
            tag_ptr = data;
            continue;
        }
        return tag_ptr;
    }
    return 0;
}

static uint32_t find_tag_item(uint32_t find_tag, uint32_t tag_list) {
    uint32_t ptr = tag_list;
    uint32_t guard = 0;

    while (ptr_in_ram_range(ptr, 8) && guard++ < 16384u) {
        uint32_t tag = m68k_mem_rd32be_at(ptr + 0);
        uint32_t data = m68k_mem_rd32be_at(ptr + 4);

        if (tag == TAG_DONE)
            return 0;
        if (tag == TAG_IGNORE) {
            ptr += 8;
            continue;
        }
        if (tag == TAG_SKIP) {
            ptr += 8u + (data * 8u);
            continue;
        }
        if (tag == TAG_MORE) {
            ptr = data;
            continue;
        }

        if (tag == find_tag)
            return ptr;
        ptr += 8;
    }

    return 0;
}

static int stricmp_ascii(const char* a, const char* b, int limit) {
    int i = 0;
    while (1) {
        unsigned char ca = (unsigned char)*a;
        unsigned char cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z')
            ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z')
            cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb)
            return (ca < cb) ? -1 : 1;
        if (ca == 0)
            return 0;
        a++;
        b++;
        i++;
        if (limit >= 0 && i >= limit)
            return 0;
    }
}

int trap_handle_utility_vector(int32_t lvo, uint32_t pc,
                               const trap_regs_t* regs) {
    switch (lvo) {
        case -30: /* FindTagItem */
        {
            uint32_t tag_value = regs->d0;
            uint32_t tag_list = regs->a0 ? regs->a0 : regs->a1;
            uint32_t res = find_tag_item(tag_value, tag_list);
            trap_emulate_vector_return(pc, res);
            return 1;
        }

        case -36: /* GetTagData */
        {
            uint32_t tag_value = regs->d0;
            uint32_t default_data = regs->d1;
            uint32_t tag_list = regs->a0 ? regs->a0 : regs->a1;
            uint32_t item = find_tag_item(tag_value, tag_list);
            if (item && ptr_in_ram_range(item, 8)) {
                trap_emulate_vector_return(pc, m68k_mem_rd32be_at(item + 4));
            } else {
                trap_emulate_vector_return(pc, default_data);
            }
            return 1;
        }

        case -48: /* NextTagItem */
        {
            uint32_t list_ptr_addr = regs->a0 ? regs->a0 : regs->a1;
            uint32_t cur;
            uint32_t next;
            if (!ptr_in_ram_range(list_ptr_addr, 4)) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            cur = m68k_mem_rd32be_at(list_ptr_addr);
            print_trace("[UTILITY] NextTagItem listPtr=0x%08X cur=0x%08X a1=0x%08X\n",
                        list_ptr_addr, cur, regs->a1);
            if (cur == 0) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            next = skip_to_valid_tag(cur);
            if (!next || !ptr_in_ram_range(next, 8) ||
                is_end_tag(m68k_mem_rd32be_at(next))) {
                print_trace("[UTILITY] NextTagItem end next=0x%08X\n", next);
                m68k_mem_wr32be_at(list_ptr_addr, 0);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            print_trace(
                "[UTILITY] NextTagItem item=0x%08X tag=0x%08X data=0x%08X "
                "nextPtr=0x%08X\n",
                next, m68k_mem_rd32be_at(next + 0),
                m68k_mem_rd32be_at(next + 4), next + 8);
            m68k_mem_wr32be_at(list_ptr_addr, next + 8);
            trap_emulate_vector_return(pc, next);
            return 1;
        }

        case -66: /* AllocateTagItems */
        {
            uint32_t count = regs->d0;
            uint32_t bytes = (count + 1u) * 8u;
            uint32_t ptr = (uint32_t)svc_allocmem(bytes, 0x10001u);
            trap_emulate_vector_return(pc, ptr);
            return 1;
        }

        case -72: /* CloneTagItems */
        {
            uint32_t src = regs->a0 ? regs->a0 : regs->a1;
            uint32_t count = 0;
            uint32_t ptr = src;
            uint32_t dst;
            while (ptr_in_ram_range(ptr, 8) && count < 8192u) {
                uint32_t tag = m68k_mem_rd32be_at(ptr + 0);
                count++;
                if (tag == TAG_DONE)
                    break;
                ptr += 8;
            }
            if (count == 0 || count >= 8192u) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            dst = (uint32_t)svc_allocmem(count * 8u, 0x10001u);
            if (!ptr_in_ram_range(dst, count * 8u)) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            memcpy(&g_ram[dst], &g_ram[src], count * 8u);
            trap_emulate_vector_return(pc, dst);
            return 1;
        }

        case -78: /* FreeTagItems */
            trap_emulate_vector_return(pc, regs->d0);
            return 1;

        case -90: /* TagInArray */
        {
            uint32_t tag_value = regs->d0;
            uint32_t arr = regs->a0 ? regs->a0 : regs->a1;
            uint32_t guard;
            if (!ptr_in_ram_range(arr, 4)) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            for (guard = 0; guard < 8192u && ptr_in_ram_range(arr + (guard * 4u), 4);
                 guard++) {
                uint32_t tag = m68k_mem_rd32be_at(arr + (guard * 4u));
                if (tag == TAG_DONE) {
                    trap_emulate_vector_return(pc, 0);
                    return 1;
                }
                if (tag == tag_value) {
                    trap_emulate_vector_return(pc, 1);
                    return 1;
                }
            }
            trap_emulate_vector_return(pc, 0);
            return 1;
        }

        case -102: /* CallHookPkt */
        {
            uint32_t hook = regs->a0;
            uint32_t object = regs->a2;
            uint32_t message = regs->a1;
            uint32_t entry;
            uint32_t msg0 = 0;
            uint32_t msg1 = 0;
            int      progress_kind = 0;
            uint32_t hook_ret;
            if (!ptr_in_ram_range(hook, 20)) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            entry = m68k_mem_rd32be_at(hook + 8);
            if (!ptr_in_ram_range(entry, 2)) {
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            if (ptr_in_ram_range(message, 8)) {
                msg0 = m68k_mem_rd32be_at(message + 0);
                msg1 = m68k_mem_rd32be_at(message + 4);
            }
            if (hook == 0x00016010u && ptr_in_ram_range(message, 44) && msg0 >= 1u &&
                msg0 <= 6u && ptr_in_ram_range(msg1, 4)) {
                progress_kind = 1;
            } else if (hook == XPK_PROGRESS_HOOK_ADDR &&
                       ptr_in_ram_range(message, 44u) && msg0 >= XPKPROG_START &&
                       msg0 <= XPKPROG_END) {
                progress_kind = 2;
            }
            if (ptr_in_ram_range(message, 24)) {
                if (progress_kind == 1) {
                    g_xad_progress_heartbeat++;
                    xad_progress_console_log(
                        m68k_mem_rd32be_at(message + 0), m68k_mem_rd32be_at(message + 16),
                        m68k_mem_rd32be_at(message + 20), m68k_mem_rd32be_at(message + 24),
                        m68k_mem_rd32be_at(message + 28), m68k_mem_rd32be_at(message + 32),
                        m68k_mem_rd32be_at(message + 4), m68k_mem_rd32be_at(message + 8),
                        m68k_mem_rd32be_at(message + 12), m68k_mem_rd32be_at(message + 36));
                    print_trace(
                        "[UTILITY] ProgressHook hook=0x%08X entry=0x%08X obj=0x%08X "
                        "mode=%u(%s) cur=%u low=%u high=%u status=0x%08X err=0x%08X\n",
                        hook, entry, object, m68k_mem_rd32be_at(message + 0),
                        xad_progress_mode_name(m68k_mem_rd32be_at(message + 0)),
                        m68k_mem_rd32be_at(message + 16), m68k_mem_rd32be_at(message + 20),
                        m68k_mem_rd32be_at(message + 24), m68k_mem_rd32be_at(message + 28),
                        m68k_mem_rd32be_at(message + 32));
                } else if (progress_kind == 2) {
                    xpk_progress_console_log(
                        m68k_mem_rd32be_at(message + 0), m68k_mem_rd32be_at(message + 4),
                        m68k_mem_rd32be_at(message + 12), m68k_mem_rd32be_at(message + 16),
                        m68k_mem_rd32be_at(message + 20), m68k_mem_rd32be_at(message + 24),
                        m68k_mem_rd32be_at(message + 28), m68k_mem_rd32be_at(message + 36),
                        m68k_mem_rd32be_at(message + 40));
                    print_trace(
                        "[UTILITY] XpkChunkHook hook=0x%08X entry=0x%08X obj=0x%08X "
                        "type=%u(%s) ccur=%u ucur=%u ulen=%u done=%u speed=%u\n",
                        hook, entry, object, m68k_mem_rd32be_at(message + 0),
                        xpk_progress_type_name(m68k_mem_rd32be_at(message + 0)),
                        m68k_mem_rd32be_at(message + 20), m68k_mem_rd32be_at(message + 24),
                        m68k_mem_rd32be_at(message + 28), m68k_mem_rd32be_at(message + 36),
                        m68k_mem_rd32be_at(message + 40));
                } else {
                    print_trace(
                        "[UTILITY] CallHookPkt hook=0x%08X entry=0x%08X obj=0x%08X "
                        "msg=0x%08X cmd=%u cmdData=0x%08X bufPtr=0x%08X "
                        "bufSize=0x%08X dataPos=0x%08X\n",
                        hook, entry, object, message, msg0, msg1,
                        m68k_mem_rd32be_at(message + 8),
                        m68k_mem_rd32be_at(message + 12),
                        m68k_mem_rd32be_at(message + 16));
                }
            } else {
                print_trace(
                    "[UTILITY] CallHookPkt hook=0x%08X entry=0x%08X obj=0x%08X "
                    "msg=0x%08X msg0=0x%08X msg1=0x%08X\n",
                    hook, entry, object, message, msg0, msg1);
            }

            if (progress_kind == 2 && entry == pc) {
                print_trace("[UTILITY] XpkChunkHook direct-entry handled -> D0=0\n");
                trap_emulate_vector_return(pc, 0);
                return 1;
            }

            hook_ret = utility_call_hook_pkt(entry, hook, object, message);
            if (ptr_in_ram_range(message, 24) && progress_kind == 0) {
                print_trace(
                    "[UTILITY] CallHookPkt ret=0x%08X post: cmdData=0x%08X "
                    "bufPtr=0x%08X dataPos=0x%08X\n",
                    hook_ret, m68k_mem_rd32be_at(message + 4),
                    m68k_mem_rd32be_at(message + 8),
                    m68k_mem_rd32be_at(message + 16));
            } else if (progress_kind == 1) {
                print_trace("[UTILITY] ProgressHook ret=0x%08X\n", hook_ret);
            } else if (progress_kind == 2) {
                print_trace("[UTILITY] XpkChunkHook ret=0x%08X\n", hook_ret);
            } else {
                print_trace("[UTILITY] CallHookPkt ret=0x%08X\n", hook_ret);
            }
            trap_emulate_vector_return(pc, hook_ret);
            return 1;
        }

        case -138: /* SMult32 */
        {
            int32_t a = (int32_t)regs->d0;
            int32_t b = (int32_t)regs->d1;
            int32_t result = a * b;
            trap_emulate_vector_return(pc, (uint32_t)result);
            return 1;
        }

        case -144: /* UMult32 */
        {
            uint32_t a = regs->d0;
            uint32_t b = regs->d1;
            uint32_t result = a * b;
            trap_emulate_vector_return(pc, result);
            return 1;
        }

        case -150: /* SDivMod32 */
        {
            int32_t dividend = (int32_t)regs->d0;
            int32_t divisor = (int32_t)regs->d1;
            int32_t quotient = 0;
            int32_t remainder = 0;
            if (divisor == 0) {
                m68k_set_reg(M68K_REG_D1, 0);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            quotient = dividend / divisor;
            remainder = dividend % divisor;
            m68k_set_reg(M68K_REG_D1, (uint32_t)remainder);
            trap_emulate_vector_return(pc, (uint32_t)quotient);
            return 1;
        }

        case -156: /* UDivMod32 */
        {
            uint32_t dividend = regs->d0;
            uint32_t divisor = regs->d1;
            uint32_t quotient = 0;
            uint32_t remainder = 0;
            if (divisor == 0u) {
                m68k_set_reg(M68K_REG_D1, 0);
                trap_emulate_vector_return(pc, 0);
                return 1;
            }
            quotient = dividend / divisor;
            remainder = dividend % divisor;
            m68k_set_reg(M68K_REG_D1, remainder);
            trap_emulate_vector_return(pc, quotient);
            return 1;
        }

        case -162: /* Stricmp */
        {
            char a[256];
            char b[256];
            read_68k_cstr_safe(regs->a0, a, sizeof(a));
            read_68k_cstr_safe(regs->a1, b, sizeof(b));
            trap_emulate_vector_return(pc, (uint32_t)stricmp_ascii(a, b, -1));
            return 1;
        }

        case -168: /* Strnicmp */
        {
            char a[256];
            char b[256];
            int  limit = (int)regs->d0;
            read_68k_cstr_safe(regs->a0, a, sizeof(a));
            read_68k_cstr_safe(regs->a1, b, sizeof(b));
            trap_emulate_vector_return(pc, (uint32_t)stricmp_ascii(a, b, limit));
            return 1;
        }

        case -174: /* ToUpper */
        {
            uint32_t c = regs->d0 & 0xFFu;
            if (c >= 'a' && c <= 'z')
                c -= ('a' - 'A');
            trap_emulate_vector_return(pc, c);
            return 1;
        }

        case -180: /* ToLower */
        {
            uint32_t c = regs->d0 & 0xFFu;
            if (c >= 'A' && c <= 'Z')
                c += ('a' - 'A');
            trap_emulate_vector_return(pc, c);
            return 1;
        }

        default:
            print_trace("[EXECVEC:utility] stub LVO %d -> 0\n", lvo);
            trap_emulate_vector_return(pc, 0);
            return 1;
    }
}
