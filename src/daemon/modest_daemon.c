/*
 * ModestDresser — PS5 background daemon payload (ModestDresser.elf).
 *
 * Watches for GTA VI (PPSA38500 v01.002.001), waits for story load, allocates
 * RWX memory via ps5debug-NG, injects the base-independent PIC hook into
 * PLAYER_ID (chaining cleanly if another hook is present), and relays HUD/toast
 * notifications to PS5 OS notifications without ever blocking on a crashed PID.
 */
#include <sys/types.h>
#include <sys/proc.h>
#include <sys/user.h>
#include <sys/sysctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <ps5/mdbg.h>

#include "gtavi_offsets.h"
#include "modest_abi.h"
#include "modest_hook_blob.h"

/* ---- PS5 libkernel_web imports ---- */
typedef struct notify_request {
    char reserved[45];
    char message[3075];
} notify_request_t;

typedef struct __attribute__((packed)) app_info {
    uint32_t app_id;       /* +0x00 */
    uint64_t unknown1;     /* +0x04 */
    uint32_t app_type;     /* +0x0c */
    char     title_id[10]; /* +0x10 */
    char     unknown2[0x3c];
} app_info_t;

_Static_assert(offsetof(app_info_t, title_id) == 0x10,
               "app_info_t.title_id must be at offset 0x10");

int sceKernelSendNotificationRequest(int device, const notify_request_t *req, size_t size, int blocking);
int sceKernelSetProcessName(const char *name);
int sceKernelGetAppInfo(pid_t pid, app_info_t *info);

/* ---- ps5debug-NG v1.3.x loopback wire protocol ---- */
#define PACKET_MAGIC      UINT32_C(0xFFAABBCC)
#define CMD_PROC_LIST     UINT32_C(0xBDAA0001)
#define CMD_PROC_READ     UINT32_C(0xBDAA0002)
#define CMD_PROC_WRITE    UINT32_C(0xBDAA0003)
#define CMD_PROC_PROTECT  UINT32_C(0xBDAA0008)
#define CMD_PROC_ALLOC    UINT32_C(0xBDAA000B)
#define WIRE_SUCCESS      UINT32_C(0x80000000)

#define SINGLETON_PORT    7449u

static uint8_t g_hook_img[HOOK_IMAGE_SIZE];

static void notify(const char *msg) {
    notify_request_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.message, sizeof(req.message), "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

static bool send_all(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < n) {
        ssize_t r = write(fd, p + sent, n - sent);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        sent += (size_t)r;
    }
    return true;
}

static bool recv_all(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        got += (size_t)r;
    }
    return true;
}

static int dbg_connect(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct timeval tv;
    tv.tv_sec = 3;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(744);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool dbg_send_hdr(int fd, uint32_t cmd, uint32_t body_len) {
    uint32_t hdr[3] = { PACKET_MAGIC, cmd, body_len };
    return send_all(fd, hdr, sizeof(hdr));
}

static bool dbg_status_ok(int fd) {
    uint32_t st = 0;
    return recv_all(fd, &st, 4) && st == WIRE_SUCCESS;
}

static bool is_gtavi_eboot(uint32_t pid);

static int32_t dbg_find_gtavi_pid(void) {
    int fd = dbg_connect();
    if (fd < 0) return -1;
    int32_t cands[32];
    int n_cands = 0;
    if (dbg_send_hdr(fd, CMD_PROC_LIST, 0) && dbg_status_ok(fd)) {
        uint32_t num = 0;
        if (recv_all(fd, &num, 4) && num <= 2048u) {
            for (uint32_t i = 0; i < num; ++i) {
                uint8_t ent[36];
                if (!recv_all(fd, ent, 36)) break;
                ent[31] = 0;
                int32_t pid = 0;
                memcpy(&pid, ent + 32, 4);
                if (pid > 0 && strcmp((const char *)ent, "eboot.bin") == 0 && n_cands < 32) {
                    cands[n_cands++] = pid;
                }
            }
        }
    }
    close(fd);
    for (int i = n_cands - 1; i >= 0; --i) {
        if (is_gtavi_eboot((uint32_t)cands[i])) {
            return cands[i];
        }
    }
    return -1;
}

static int32_t find_gtavi_pid(void) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t buf_size = 0;
    if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) == 0 && buf_size > 0 && buf_size < (4u << 20)) {
        uint8_t *buf = (uint8_t *)malloc(buf_size);
        if (buf) {
            int32_t matched_ppsa = -1;
            int32_t fallback_eboot = -1;
            if (sysctl(mib, 4, buf, &buf_size, NULL, 0) == 0) {
                for (uint8_t *p = buf; p + sizeof(int) <= buf + buf_size; ) {
                    const struct kinfo_proc *ki = (const struct kinfo_proc *)p;
                    if (ki->ki_structsize <= 0) break;
                    if (ki->ki_pid > 0 && strcmp(ki->ki_comm, "eboot.bin") == 0) {
                        uint32_t cpid = (uint32_t)ki->ki_pid;
                        app_info_t info;
                        memset(&info, 0, sizeof(info));
                        if (sceKernelGetAppInfo(ki->ki_pid, &info) == 0 &&
                            strncmp(info.title_id, GTAVI_TITLE_ID, 9) == 0) {
                            if (is_gtavi_eboot(cpid)) {
                                matched_ppsa = (int32_t)cpid;
                                break;
                            }
                        }
                        if (fallback_eboot < 0 && is_gtavi_eboot(cpid)) {
                            fallback_eboot = (int32_t)cpid;
                        }
                    }
                    p += ki->ki_structsize;
                }
            }
            free(buf);
            if (matched_ppsa > 0) return matched_ppsa;
            if (fallback_eboot > 0) return fallback_eboot;
        }
    }
    return dbg_find_gtavi_pid();
}

static bool dbg_read(uint32_t pid, uint64_t addr, void *out, uint32_t len) {
    int fd = dbg_connect();
    if (fd < 0) return false;
    uint8_t body[16];
    memcpy(body + 0, &pid, 4);
    memcpy(body + 4, &addr, 8);
    memcpy(body + 12, &len, 4);
    bool ok = dbg_send_hdr(fd, CMD_PROC_READ, 16) &&
              send_all(fd, body, 16) &&
              dbg_status_ok(fd) &&
              recv_all(fd, out, len);
    close(fd);
    return ok;
}

static bool dbg_write(uint32_t pid, uint64_t addr, const void *data, uint32_t len) {
    int fd = dbg_connect();
    if (fd < 0) return false;
    uint8_t body[16];
    memcpy(body + 0, &pid, 4);
    memcpy(body + 4, &addr, 8);
    memcpy(body + 12, &len, 4);
    bool ok = dbg_send_hdr(fd, CMD_PROC_WRITE, 16) &&
              send_all(fd, body, 16) &&
              dbg_status_ok(fd) &&
              send_all(fd, data, len) &&
              dbg_status_ok(fd);
    close(fd);
    return ok;
}

static bool dbg_alloc(uint32_t pid, uint64_t len, uint64_t *out_addr) {
    int fd = dbg_connect();
    if (fd < 0) return false;
    uint8_t body[12];
    memcpy(body + 0, &pid, 4);
    memcpy(body + 4, &len, 8);
    uint64_t addr = 0;
    bool ok = dbg_send_hdr(fd, CMD_PROC_ALLOC, 12) &&
              send_all(fd, body, 12) &&
              dbg_status_ok(fd) &&
              recv_all(fd, &addr, 8);
    close(fd);
    if (ok) *out_addr = addr;
    return ok;
}

static bool dbg_protect(uint32_t pid, uint64_t addr, uint64_t len, uint32_t prot) {
    int fd = dbg_connect();
    if (fd < 0) return false;
    uint8_t body[20];
    memcpy(body + 0, &pid, 4);
    memcpy(body + 4, &addr, 8);
    uint32_t len32 = (uint32_t)len;
    memcpy(body + 12, &len32, 4);
    memcpy(body + 16, &prot, 4);
    bool ok = dbg_send_hdr(fd, CMD_PROC_PROTECT, 20) &&
              send_all(fd, body, 20) &&
              dbg_status_ok(fd);
    close(fd);
    return ok;
}

/* Kernel sysctl liveness guard: never issue mdbg_copyout against a dying/stopped PID */
static bool kinfo_is_healthy(const struct kinfo_proc *ki, uint32_t pid) {
    if ((uint32_t)ki->ki_pid != pid) return false;
    if (ki->ki_stat == SZOMB || ki->ki_stat == SSTOP || ki->ki_stat == SIDL) return false;
    if ((ki->ki_flag & P_WEXIT) != 0) return false;
    return true;
}

static bool is_pid_alive_healthy(uint32_t pid) {
    if (pid == 0) return false;
    const size_t min_sz = offsetof(struct kinfo_proc, ki_comm);

    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)pid };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) == 0 && sz >= min_sz && sz < (4u << 20)) {
        uint8_t *buf = (uint8_t *)malloc(sz);
        if (buf) {
            bool ok = false;
            if (sysctl(mib, 4, buf, &sz, NULL, 0) == 0 && sz >= min_sz) {
                ok = kinfo_is_healthy((const struct kinfo_proc *)buf, pid);
            }
            free(buf);
            return ok;
        }
    }

    int mib_all[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    sz = 0;
    if (sysctl(mib_all, 4, NULL, &sz, NULL, 0) == 0 && sz > 0 && sz < (4u << 20)) {
        uint8_t *buf = (uint8_t *)malloc(sz);
        if (buf) {
            bool ok = false;
            if (sysctl(mib_all, 4, buf, &sz, NULL, 0) == 0) {
                for (uint8_t *p = buf; p + sizeof(int) <= buf + sz; ) {
                    const struct kinfo_proc *ki = (const struct kinfo_proc *)p;
                    if (ki->ki_structsize <= 0) break;
                    if ((uint32_t)ki->ki_pid == pid) {
                        ok = kinfo_is_healthy(ki, pid);
                        break;
                    }
                    p += ki->ki_structsize;
                }
            }
            free(buf);
            return ok;
        }
    }
    return false;
}

static bool proc_read(uint32_t pid, uint64_t addr, void *out, uint32_t len) {
    if (!is_pid_alive_healthy(pid)) return false;
    if (dbg_read(pid, addr, out, len)) return true;
    if (!is_pid_alive_healthy(pid)) return false;
    return mdbg_copyout((pid_t)pid, (intptr_t)addr, out, (size_t)len) == 0;
}

static bool proc_write(uint32_t pid, uint64_t addr, const void *data, uint32_t len) {
    if (!is_pid_alive_healthy(pid)) return false;
    if (mdbg_copyin((pid_t)pid, data, (intptr_t)addr, (size_t)len) == 0) return true;
    return dbg_write(pid, addr, data, len);
}

static bool is_gtavi_eboot(uint32_t pid) {
    static const uint8_t kSig[11] = {
        0x55, 0x48, 0x89, 0xe5, 0x41, 0x56, 0x53, 0x83, 0x7f, 0x10, 0x00
    };
    uint8_t got[11];
    if (!proc_read(pid, GTAVI_PROLOGUE_ADDR, got, sizeof(got))) return false;
    return memcmp(got, kSig, sizeof(kSig)) == 0;
}

static bool is_valid_heap_ptr(uint64_t p) {
    return p >= 0x400000ULL && p < 0x1000000000000ULL && (p & 7ULL) == 0ULL;
}

static bool is_story_loaded(uint32_t pid) {
    /*
     * Never inject during initial boot/loading (when local_ped points to the
     * early-boot dummy at (0,0,1) and IS_LOADING is non-zero). Calling ps5debug-NG
     * alloc/ptrace during initial boot can wedge GTA VI's world load.
     */
    uint32_t is_loading = 1u;
    if (!proc_read(pid, GAME_IS_LOADING_FLAG, &is_loading, 4) || is_loading != 0u) {
        return false;
    }
    uint64_t local = 0, pool = 0;
    if (!proc_read(pid, GAME_LOCAL_PED_POINTER, &local, 8) || !is_valid_heap_ptr(local)) return false;
    if (!proc_read(pid, GAME_PED_POOL, &pool, 8) || !is_valid_heap_ptr(pool)) return false;

    uint64_t model = 0;
    if (!proc_read(pid, local + 0x20u, &model, 8) || !is_valid_heap_ptr(model)) return false;
    uint64_t mhash = 0;
    if (!proc_read(pid, model + 0x60u, &mhash, 8)) return false;
    return (mhash == HASH_JASON || mhash == HASH_LUCIA);
}

static bool attach_or_inject(uint32_t pid, uint64_t *out_ctrl, bool *out_reattached) {
    static const uint8_t kOrigCall[5] = { 0xe8, 0xe1, 0x4a, 0x38, 0xf9 };
    uint8_t cur[5];
    *out_reattached = false;
    if (!proc_read(pid, GTAVI_HOOK_CALL_ADDR, cur, 5)) {
        klog_printf("[ModestDresser] failed to read hook site in pid=%u\n", pid);
        return false;
    }

    uint64_t chain_target = GTAVI_ORIG_CALL_TARGET;

    if (memcmp(cur, kOrigCall, 5) != 0) {
        if (cur[0] != 0xe8) {
            klog_printf("[ModestDresser] unexpected opcode 0x%02x at hook site\n", cur[0]);
            return false;
        }
        int32_t rel = 0;
        memcpy(&rel, cur + 1, 4);
        uint64_t target = (uint64_t)((int64_t)(GTAVI_HOOK_CALL_ADDR + 5) + (int64_t)rel);
        uint32_t magic = 0;
        if (target >= 0x4000ULL && target <= 0x80400000ULL &&
            proc_read(pid, target + HOOK_CTRL_OFF + offsetof(ModestCtrl, magic), &magic, 4) &&
            magic == MODEST_MAGIC) {
            uint64_t ctrl = target + HOOK_CTRL_OFF;
            uint32_t one = 1u;
            proc_write(pid, ctrl + offsetof(ModestCtrl, pad_toggle_en), &one, 4);
            uint32_t cur_mode = 0, cur_seq = 0;
            if (proc_read(pid, ctrl + offsetof(ModestCtrl, mode), &cur_mode, 4) &&
                proc_read(pid, ctrl + offsetof(ModestCtrl, toggle_seq), &cur_seq, 4) &&
                cur_mode == MODEST_MODE_OFF && cur_seq == 0u) {
                uint32_t mode = MODEST_MODE_AUTO;
                proc_write(pid, ctrl + offsetof(ModestCtrl, mode), &mode, 4);
            }
            *out_ctrl = ctrl;
            *out_reattached = true;
            klog_printf("[ModestDresser] re-attached to existing hook at 0x%lx (ctrl=0x%lx)\n",
                        (unsigned long)target, (unsigned long)*out_ctrl);
            return true;
        }
        klog_printf("[ModestDresser] chaining after existing hook at 0x%lx\n", (unsigned long)target);
        chain_target = target;
    }

    uint64_t base = 0;
    if (!dbg_alloc(pid, HOOK_IMAGE_SIZE, &base)) {
        klog_printf("[ModestDresser] ps5debug-NG alloc failed (waiting for ps5debug-NG on :744?)\n");
        return false;
    }
    if (base < 0x4000ULL || base > 0x80400000ULL) {
        klog_printf("[ModestDresser] invalid alloc base=0x%lx\n", (unsigned long)base);
        return false;
    }
    if (!dbg_protect(pid, base, HOOK_IMAGE_SIZE, 7) &&
        kernel_mprotect((pid_t)pid, (intptr_t)base, HOOK_IMAGE_SIZE, 7) != 0) {
        klog_printf("[ModestDresser] protect RWX failed at 0x%lx\n", (unsigned long)base);
        return false;
    }

    memset(g_hook_img, 0, HOOK_IMAGE_SIZE);
    memcpy(g_hook_img, kHookBlob, HOOK_BLOB_LEN);

    int64_t rel_orig64 = (int64_t)chain_target - (int64_t)(base + 0x0d);
    if (rel_orig64 < -0x80000000LL || rel_orig64 > 0x7FFFFFFFLL) return false;
    int32_t rel_orig = (int32_t)rel_orig64;
    uint64_t tick_addr = base + HOOK_TICK_OFF;

    static const uint8_t kTrampHead[9] = { 0x57, 0xff, 0x15, 0x09, 0x00, 0x00, 0x00, 0x5f, 0xe9 };
    memcpy(g_hook_img + 0x00, kTrampHead, 9);
    memcpy(g_hook_img + 0x09, &rel_orig, 4);
    g_hook_img[0x0d] = 0x90;
    g_hook_img[0x0e] = 0x90;
    g_hook_img[0x0f] = 0x90;
    memcpy(g_hook_img + 0x10, &tick_addr, 8);

    if (!proc_write(pid, base, g_hook_img, HOOK_IMAGE_SIZE)) {
        klog_printf("[ModestDresser] failed writing %u KiB hook image at 0x%lx\n",
                    (unsigned)(HOOK_IMAGE_SIZE >> 10), (unsigned long)base);
        return false;
    }

    int64_t rel_tramp64 = (int64_t)base - (int64_t)(GTAVI_HOOK_CALL_ADDR + 5);
    if (rel_tramp64 < -0x80000000LL || rel_tramp64 > 0x7FFFFFFFLL) return false;
    int32_t rel_tramp = (int32_t)rel_tramp64;

    if (!dbg_write(pid, GTAVI_HOOK_CALL_ADDR + 1, &rel_tramp, 4) &&
        !proc_write(pid, GTAVI_HOOK_CALL_ADDR + 1, &rel_tramp, 4)) {
        klog_printf("[ModestDresser] failed patching PLAYER_ID call rel32\n");
        return false;
    }

    uint64_t ctrl = base + HOOK_CTRL_OFF;
    uint32_t ticks = 0;
    for (int i = 0; i < 30; ++i) {
        usleep(100000);
        if (proc_read(pid, ctrl + offsetof(ModestCtrl, ticks), &ticks, 4) && ticks > 0) {
            break;
        }
    }

    uint32_t magic = 0;
    if (!proc_read(pid, ctrl + offsetof(ModestCtrl, magic), &magic, 4) || magic != MODEST_MAGIC) {
        klog_printf("[ModestDresser] hook magic verify failed at 0x%lx\n", (unsigned long)base);
        return false;
    }

    uint32_t mode = MODEST_MODE_AUTO;
    if (!proc_write(pid, ctrl + offsetof(ModestCtrl, mode), &mode, 4)) {
        klog_printf("[ModestDresser] failed enabling Modest Mode\n");
        return false;
    }

    klog_printf("[ModestDresser] injected at 0x%lx (ctrl=0x%lx, ticks=%u)\n",
                (unsigned long)base, (unsigned long)ctrl, ticks);
    *out_ctrl = ctrl;
    return true;
}

static int acquire_singleton_lock(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)SINGLETON_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, 1) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void dispatch_toast(uint32_t toast_id, uint32_t mode) {
    switch (toast_id) {
        case TOAST_MODEST_ON:
            notify("Modest Mode: ON");
            break;
        case TOAST_MODEST_OFF:
            notify("Modest Mode: OFF");
            break;
        case TOAST_SCENE_SKIP_PROMPT:
            notify("Modest Mode: Mature scene detected\nPress R3 + D-pad Left to skip");
            break;
        case TOAST_SCENE_HIDE_PROMPT:
            notify("Modest Mode: Mature scene detected\nPress R3 + D-pad Left to hide & mute");
            break;
        case TOAST_ANIM_NEARBY_PROMPT:
            notify("Modest Mode: Mature animation nearby\nPress R3 + D-pad Left to clear");
            break;
        case TOAST_SCENE_SKIPPING:
            notify("Modest Mode: Skipping scene...");
            break;
        case TOAST_SCENE_HIDDEN:
            notify("Modest Mode: Scene hidden (dialogue only)\nPress R3 + D-pad Left to reveal");
            break;
        case TOAST_VIEW_RESTORED:
            notify("Modest Mode: View & audio restored");
            break;
        case TOAST_SCENE_ENDED_RESTORED:
            notify("Modest Mode: Scene ended - view restored");
            break;
        case TOAST_ANIMS_CLEARED:
            notify("Modest Mode: Cleared mature animations");
            break;
        case TOAST_MANUAL_HIDDEN:
            notify("Modest Mode: Hidden (dialogue only)\nPress R3 + D-pad Left to reveal");
            break;
        case TOAST_ROMANCE_PROMPT:
            notify("Modest Mode: Romance animation detected\nPress R3 + D-pad Left to skip");
            break;
        case TOAST_ROMANCE_SKIPPED:
            notify("Modest Mode: Skipped romance animation");
            break;
        case TOAST_ROMANCE_MODE_PROMPT:
            notify("Romance Skip: Prompt\n(Press R3 + D-pad Left to skip)");
            break;
        case TOAST_ROMANCE_MODE_AUTO:
            notify("Romance Skip: Auto-Skip ON\n(R3 + D-pad Down to change)");
            break;
        case TOAST_ROMANCE_MODE_OFF:
            notify("Romance Skip: OFF");
            break;
        default:
            notify(mode == MODEST_MODE_AUTO ? "Modest Mode: ON" : "Modest Mode: OFF");
            break;
    }
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    sceKernelSetProcessName("ModestDresser.elf");

    klog_printf("[ModestDresser] v%s starting (pid=%d, fw=0x%x, target=%s %s)\n",
                MODEST_VERSION_STR, (int)getpid(), (unsigned)kernel_get_fw_version(),
                GTAVI_TITLE_ID, GTAVI_GAME_VERSION);

    int lock_fd = acquire_singleton_lock();
    if (lock_fd < 0) {
        klog_printf("[ModestDresser] already running (port %u busy)\n", SINGLETON_PORT);
        notify("ModestDresser: already running");
        return 0;
    }

    notify("ModestDresser v" MODEST_VERSION_STR " ready\nL3+Down=Modest | R3+Left=Skip/Hide | R3+Down=Romance");

    uint32_t attached_pid = 0;
    uint32_t seen_pid = 0;
    uint32_t ready_polls = 0;
    uint64_t ctrl_addr = 0;
    uint32_t last_toggle_seq = 0;
    ModestCtrl ctrl_snap;

    for (;;) {
        if (attached_pid == 0) {
            int32_t pid = find_gtavi_pid();
            if (pid > 0) {
                if ((uint32_t)pid != seen_pid) {
                    seen_pid = (uint32_t)pid;
                    ready_polls = 0;
                    klog_printf("[ModestDresser] detected GTA VI eboot.bin pid=%u, waiting for story load\n",
                                seen_pid);
                }
                if (is_story_loaded((uint32_t)pid)) {
                    if (++ready_polls < 2u) {
                        usleep(2000000);
                        continue;
                    }
                    uint64_t ctrl = 0;
                    bool reattached = false;
                    if (attach_or_inject((uint32_t)pid, &ctrl, &reattached)) {
                        attached_pid = (uint32_t)pid;
                        ctrl_addr = ctrl;
                        uint32_t seq = 0, mode = MODEST_MODE_AUTO;
                        if (proc_read(attached_pid, ctrl_addr, &ctrl_snap, sizeof(ctrl_snap))) {
                            mode = ctrl_snap.mode;
                            seq = ctrl_snap.toggle_seq;
                            last_toggle_seq = seq;
                        }
                        klog_printf("[ModestDresser] active in GTA VI pid=%u ctrl=0x%lx mode=%u seq=%u (%s)\n",
                                    attached_pid, (unsigned long)ctrl_addr, mode, seq,
                                    reattached ? "re-attached" : "injected");
                        if (mode == MODEST_MODE_AUTO) {
                            notify("ModestDresser v" MODEST_VERSION_STR " active in GTA VI!\n"
                                   "L3+Down=Modest | R3+Left=Skip/Hide | R3+Down=Romance");
                        } else {
                            notify("ModestDresser v" MODEST_VERSION_STR " attached (Standby)\n"
                                   "L3 + D-pad Down = Resume");
                        }
                        usleep(300000);
                        continue;
                    }
                } else {
                    ready_polls = 0;
                }
            } else {
                seen_pid = 0;
                ready_polls = 0;
            }
            usleep(2000000);
        } else {
            if (!is_pid_alive_healthy(attached_pid) ||
                !dbg_read(attached_pid, ctrl_addr, &ctrl_snap, sizeof(ctrl_snap))) {
                klog_printf("[ModestDresser] detached from pid=%u (game exited or stopped)\n", attached_pid);
                attached_pid = 0;
                ctrl_addr = 0;
                usleep(2000000);
                continue;
            }
            if (ctrl_snap.magic != MODEST_MAGIC) {
                klog_printf("[ModestDresser] magic lost (0x%08x) in pid=%u, detaching\n",
                            ctrl_snap.magic, attached_pid);
                attached_pid = 0;
                ctrl_addr = 0;
                usleep(2000000);
                continue;
            }
            uint32_t seq = ctrl_snap.toggle_seq;
            if (seq != last_toggle_seq) {
                uint32_t mode = ctrl_snap.mode;
                uint32_t toast_id = ctrl_snap.last_toast_id;
                last_toggle_seq = seq;
                klog_printf("[ModestDresser] DualSense event -> mode=%u toast=%u (seq=%u)\n",
                            mode, toast_id, seq);
                dispatch_toast(toast_id, mode);
            }
            usleep(250000);
        }
    }

    close(lock_fd);
    return 0;
}
