// SPDX-License-Identifier: GPL-2.0-or-later
/* Direct 1:1 mouse camera (bbport.ini mouse_camera=direct): the game's camera update turns the
 * camera's yaw and pitch by the mouse's own motion, with no stick dead zone, acceleration or
 * smoothing, like a native PC game. Bloodborne mouse camera by imedved (Nexus Mods), ported to
 * bbport by mcrib884 (#3); ported to the Mac from Supermedo/bloodborne_pc edd20a5, d3a7584,
 * ee2bec4 (gpu/shim/bloodborne_cam.cpp), where it runs in the one Windows process.
 *
 * Here it runs in the game process (bb-probe), on the game's thread: the GPU host only adds the
 * mouse's motion to two counters in the shared control block (gpu/shim/bbport_mouse.cpp), with
 * the sensitivity, vertical speed and inversion applied, while its window holds the cursor.
 *
 * The camera update (image offset 0x143ceaa, the camera in r13) is hooked just before it loads
 * the camera's pitch: the stub calls runtime_mouse_camera_apply(camera), which turns the camera
 * by the motion since the previous update, then runs the two loads it replaced. Four of the
 * update's own stores (yaw at 0x143c6e8 and 0x143c870, 0x130 at 0x143c984, 0x294 at 0x143dde6)
 * are skipped while the direct camera is active, as on the PC (where they become NOPs while the
 * hook is on); with the cursor free (a controller, the menu) they run as before. Every site is
 * checked byte for byte; the stubs live in a page right after the image (rel32 jumps reach it),
 * written before the game starts, so Rosetta never sees code change under it.
 *
 * While the player is locked on, the game drives the camera: the motion goes to the pad instead,
 * where a sweep of the mouse flicks the right stick and switches targets (runtime_pad.c,
 * Supermedo/bloodborne_pc dbf61f8). */
#define _GNU_SOURCE
#include "runtime.h"
#include "runtime_bindings.h"
#include "runtime_mouse_camera.h"
#include "gpu/bbgpu.h"

#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "host/bbgpu_shared.h"
#endif

#define CAM_MAIN 0x143ceaaull
#define MONOCULAR_BASE 0x553e8d0ull /* a pointer to the monocular (spyglass) state */
#define COUNTS_PER_RADIAN 900.0f
#define TWO_PI 6.28318531f
#define PI_F 3.14159265f

/* vmovss xmm0,[r13+0x140]; vmovss xmm1,[r13+0x150] */
static const unsigned char cam_main_bytes[18] = {0xc4, 0xc1, 0x7a, 0x10, 0x85, 0x40, 0x01, 0x00, 0x00,
                                                 0xc4, 0xc1, 0x7a, 0x10, 0x8d, 0x50, 0x01, 0x00, 0x00};
/* The update's own stores, skipped while the direct camera is active. */
static const struct { uint64_t offset; unsigned char bytes[9]; } cam_stores[4] = {
    {0x143c6e8, {0xc4, 0xc1, 0x7a, 0x11, 0x85, 0x44, 0x01, 0x00, 0x00}}, /* vmovss [r13+0x144],xmm0 */
    {0x143c984, {0xc4, 0xc1, 0x7a, 0x11, 0x8d, 0x30, 0x01, 0x00, 0x00}}, /* vmovss [r13+0x130],xmm1 */
    {0x143dde6, {0xc4, 0xc1, 0x7a, 0x11, 0x85, 0x94, 0x02, 0x00, 0x00}}, /* vmovss [r13+0x294],xmm0 */
    {0x143c870, {0xc4, 0xc1, 0x7a, 0x11, 0xad, 0x44, 0x01, 0x00, 0x00}}, /* vmovss [r13+0x144],xmm5 */
};

static unsigned char *game_image;
static int installed;
/* Read by the store stubs (RIP-relative): 1 while the direct camera turns the camera. */
static volatile uint8_t *active_flag;
static _Atomic int locked_on;
static _Atomic uint64_t last_apply_ns;
static int64_t seen_x, seen_y;
static int seen_valid;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static void *(*camera_shared)(void);
void runtime_mouse_camera_set_shared(void *(*shared)(void)) { camera_shared = shared; }

int runtime_mouse_camera_sites_conflict(uint64_t offset, size_t size) {
    if (!runtime_bindings_mouse_direct()) return 0;
    if (offset < CAM_MAIN + sizeof(cam_main_bytes) && CAM_MAIN < offset + size) return 1;
    for (size_t i = 0; i < 4; ++i)
        if (offset < cam_stores[i].offset + 9 && cam_stores[i].offset < offset + size) return 1;
    return 0;
}

/* A guest read that cannot fault (the monocular's pointer chain is game state). */
static int read_guest(uint64_t address, void *out, size_t size) {
    if (address < 0x400000 || address > 0x10000000000ull) return 0;
#ifdef __APPLE__
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), address, size, (mach_vm_address_t)(uintptr_t)out, &got) ==
               KERN_SUCCESS && got == size;
#else
    memcpy(out, (const void *)(uintptr_t)address, size);
    return 1;
#endif
}

static float wrap_yaw(float yaw) {
    while (yaw > PI_F) yaw -= TWO_PI;
    while (yaw < -PI_F) yaw += TWO_PI;
    return yaw;
}

/* The camera is drawn from a position (+0x100) that follows its ideal one around the pivot (+0xd0)
 * with a spring, so a turn of the angles alone arrives over ~100 ms. Turning the drawn position by
 * the same angles leaves the spring nothing to catch up with (from Ryan Sousa's keyboard and mouse
 * fork, via bloodborne_pc): position = pivot - direction * r, direction = (sin y cos p, -sin p,
 * cos y cos p). */
static void turn_drawn_position(uintptr_t camera, float turn_pitch, float turn_yaw) {
    volatile float *c = (volatile float *)camera;
    const float px = c[0xd0 / 4], py = c[0xd4 / 4], pz = c[0xd8 / 4];
    const double ox = c[0x100 / 4] - px, oy = c[0x104 / 4] - py, oz = c[0x108 / 4] - pz;
    const double r = sqrt(ox * ox + oy * oy + oz * oz);
    if (!(r > 1e-3 && r < 100.0)) return; /* not a camera around its pivot (a cutscene, a transition) */
    const double s = fmin(1.0, fmax(-1.0, oy / r));
    const double p = asin(s) + turn_pitch, y = atan2(-ox, -oz) + turn_yaw;
    c[0x100 / 4] = (float)(px - sin(y) * cos(p) * r);
    c[0x104 / 4] = (float)(py + sin(p) * r);
    c[0x108 / 4] = (float)(pz - cos(y) * cos(p) * r);
}

void runtime_mouse_camera_turn(uintptr_t camera, float xrel, float yrel) {
    const float delta_pitch = yrel / COUNTS_PER_RADIAN;
    const float delta_yaw = xrel / COUNTS_PER_RADIAN;
    volatile float *c = (volatile float *)camera;

    /* The monocular has its own angles: half speed, as on the PC. */
    uint64_t p1 = 0, p2 = 0, p3 = 0;
    int32_t monocular = 0;
    if (game_image && read_guest((uint64_t)(uintptr_t)(game_image + MONOCULAR_BASE), &p1, 8) && p1 &&
        read_guest(p1 + 0x68, &p2, 8) && p2 && read_guest(p2 + 0x84, &monocular, 4) && monocular &&
        read_guest(p2 + 0x68, &p3, 8) && p3) {
        float angles[2];
        if (read_guest(p3 + 0x148, angles, sizeof angles)) {
            float pitch = angles[0] + delta_pitch * 0.5f, yaw = wrap_yaw(angles[1] + delta_yaw * 0.5f);
            pitch = pitch > 1.71f ? 1.71f : pitch < -1.94f ? -1.94f : pitch;
            volatile float *m = (volatile float *)(uintptr_t)p3;
            m[0x148 / 4] = pitch;
            m[0x14c / 4] = yaw;
            return;
        }
    }

    float pitch = c[0x140 / 4];
    const float old_pitch = pitch;
    float min_pitch = c[0x1f0 / 4], max_pitch = c[0x1ec / 4];
    if (!(min_pitch < max_pitch) || min_pitch < -3.0f || max_pitch > 3.0f) {
        min_pitch = -1.94f;
        max_pitch = 1.71f;
    }
    pitch += delta_pitch;
    pitch = pitch > max_pitch ? max_pitch : pitch < min_pitch ? min_pitch : pitch;
    const float yaw = wrap_yaw(c[0x144 / 4] + delta_yaw);
    /* Target, smoothed and converging pitch; target and converging yaw. */
    c[0x140 / 4] = pitch;
    c[0x150 / 4] = pitch;
    c[0x26c / 4] = pitch;
    c[0x144 / 4] = yaw;
    c[0x270 / 4] = yaw;
    turn_drawn_position(camera, pitch - old_pitch, delta_yaw);
}

/* The game's thread, from the camera hook, once per camera update. */
void runtime_mouse_camera_apply(uintptr_t camera) {
    if (!camera) return;
    atomic_store_explicit(&last_apply_ns, now_ns(), memory_order_relaxed);
#ifdef __APPLE__
    const BbGpuShared *s = camera_shared ? (const BbGpuShared *)camera_shared() : NULL;
    const int captured = s && __atomic_load_n(&s->mouse_captured, __ATOMIC_ACQUIRE) &&
                         !bbgpu_overlay_captures_input();
    if (!captured) {
        *active_flag = 0;
        seen_valid = 0;
        atomic_store_explicit(&locked_on, 0, memory_order_relaxed);
        return;
    }
    const int64_t x = __atomic_load_n(&s->mouse_x_q8, __ATOMIC_RELAXED);
    const int64_t y = __atomic_load_n(&s->mouse_y_q8, __ATOMIC_RELAXED);
    const float dx = seen_valid ? (float)(x - seen_x) / 256.0f : 0.0f;
    const float dy = seen_valid ? (float)(y - seen_y) / 256.0f : 0.0f;
    seen_x = x;
    seen_y = y;
    seen_valid = 1;
    *active_flag = 1;
    volatile float *c = (volatile float *)camera;
    c[0x130 / 4] = 0.7f; /* the store the hook skips: the camera's liveness stamp, as on the PC */
    /* Locked on: the game drives the camera; the pad turns the motion into target switches. */
    const int locked = c[0x154 / 4] == 1.0f;
    atomic_store_explicit(&locked_on, locked, memory_order_relaxed);
    if (locked || (dx == 0.0f && dy == 0.0f)) return;
    runtime_mouse_camera_turn(camera, dx, dy);
#endif
}

int runtime_mouse_camera_active(void) { return installed && active_flag && *active_flag; }

int runtime_mouse_camera_locked_on(void) {
    if (!runtime_mouse_camera_active()) return 0;
    if (atomic_load_explicit(&locked_on, memory_order_relaxed)) return 1;
    /* The game may drive a locked-on camera without the hooked update: no update for 100 ms counts. */
    const uint64_t last = atomic_load_explicit(&last_apply_ns, memory_order_relaxed);
    return last && now_ns() - last > 100000000u;
}

#if defined(__x86_64__)
/* The camera hook's stub (copied into the page after the image): skips the red zone, saves the
 * flags, every caller-saved general register and ymm0-15, calls runtime_mouse_camera_apply(r13)
 * with an aligned stack, restores them, then runs the two loads it replaced and jumps back. The
 * two 8-byte slots at its end are the C function's address and the jump back; its size is
 * bb_cam_stub_size. Assembler-local labels only inside it: Mach-O splits a section at every
 * symbol (.subsections_via_symbols), and the stub is copied as one block. */
#ifdef __APPLE__
#define CAM_SYM(name) "_" #name
#define CAM_LOCAL(name) "L" #name
#else
#define CAM_SYM(name) #name
#define CAM_LOCAL(name) ".L" #name
#endif
__asm__(".text\n"
        ".p2align 4\n"
        CAM_SYM(bb_cam_stub) ":\n"
        "  leaq -128(%rsp), %rsp\n"
        "  pushfq\n"
        "  pushq %rax\n  pushq %rcx\n  pushq %rdx\n  pushq %rsi\n  pushq %rdi\n"
        "  pushq %r8\n  pushq %r9\n  pushq %r10\n  pushq %r11\n  pushq %rbx\n"
        "  movq %rsp, %rbx\n"
        "  andq $-32, %rsp\n"
        "  subq $512, %rsp\n"
        "  vmovdqu %ymm0, 0(%rsp)\n  vmovdqu %ymm1, 32(%rsp)\n  vmovdqu %ymm2, 64(%rsp)\n"
        "  vmovdqu %ymm3, 96(%rsp)\n  vmovdqu %ymm4, 128(%rsp)\n  vmovdqu %ymm5, 160(%rsp)\n"
        "  vmovdqu %ymm6, 192(%rsp)\n  vmovdqu %ymm7, 224(%rsp)\n  vmovdqu %ymm8, 256(%rsp)\n"
        "  vmovdqu %ymm9, 288(%rsp)\n  vmovdqu %ymm10, 320(%rsp)\n  vmovdqu %ymm11, 352(%rsp)\n"
        "  vmovdqu %ymm12, 384(%rsp)\n  vmovdqu %ymm13, 416(%rsp)\n  vmovdqu %ymm14, 448(%rsp)\n"
        "  vmovdqu %ymm15, 480(%rsp)\n"
        "  movq %r13, %rdi\n"
        "  callq *" CAM_LOCAL(bb_cam_apply) "(%rip)\n"
        "  vmovdqu 0(%rsp), %ymm0\n  vmovdqu 32(%rsp), %ymm1\n  vmovdqu 64(%rsp), %ymm2\n"
        "  vmovdqu 96(%rsp), %ymm3\n  vmovdqu 128(%rsp), %ymm4\n  vmovdqu 160(%rsp), %ymm5\n"
        "  vmovdqu 192(%rsp), %ymm6\n  vmovdqu 224(%rsp), %ymm7\n  vmovdqu 256(%rsp), %ymm8\n"
        "  vmovdqu 288(%rsp), %ymm9\n  vmovdqu 320(%rsp), %ymm10\n  vmovdqu 352(%rsp), %ymm11\n"
        "  vmovdqu 384(%rsp), %ymm12\n  vmovdqu 416(%rsp), %ymm13\n  vmovdqu 448(%rsp), %ymm14\n"
        "  vmovdqu 480(%rsp), %ymm15\n"
        "  movq %rbx, %rsp\n"
        "  popq %rbx\n  popq %r11\n  popq %r10\n  popq %r9\n  popq %r8\n"
        "  popq %rdi\n  popq %rsi\n  popq %rdx\n  popq %rcx\n  popq %rax\n"
        "  popfq\n"
        "  leaq 128(%rsp), %rsp\n"
        "  vmovss 0x140(%r13), %xmm0\n"
        "  vmovss 0x150(%r13), %xmm1\n"
        "  jmpq *" CAM_LOCAL(bb_cam_back) "(%rip)\n"
        "  .p2align 3\n"
        CAM_LOCAL(bb_cam_apply) ": .quad 0\n"
        CAM_LOCAL(bb_cam_back) ": .quad 0\n"
        CAM_LOCAL(bb_cam_end) ":\n"
        ".p2align 3\n"
        CAM_SYM(bb_cam_stub_size) ": .quad " CAM_LOCAL(bb_cam_end) " - " CAM_SYM(bb_cam_stub) "\n");
extern const unsigned char bb_cam_stub[];
extern const uint64_t bb_cam_stub_size;

static void put_rel32(unsigned char *at, unsigned char opcode, const unsigned char *target) {
    at[0] = opcode;
    const int32_t rel = (int32_t)(target - (at + 5));
    memcpy(at + 1, &rel, 4);
}

/* A store site's stub: run the original store unless the active flag is set, then jump back.
 * Flags are kept (pushfq under the red zone). */
static unsigned char *put_store_stub(unsigned char *p, const unsigned char *store, const unsigned char *back,
                                     const volatile uint8_t *flag) {
    static const unsigned char head[] = {0x48, 0x8d, 0x64, 0x24, 0x80, /* lea rsp,[rsp-128] */
                                         0x9c};                        /* pushfq */
    memcpy(p, head, sizeof head);
    p += sizeof head;
    p[0] = 0x80; p[1] = 0x3d; /* cmp byte [rip+rel32], 0 */
    const int32_t rel = (int32_t)((const unsigned char *)flag - (p + 7));
    memcpy(p + 2, &rel, 4);
    p[6] = 0;
    p += 7;
    unsigned char *skip = p;
    p[0] = 0x75; p[1] = 0; /* jne skip (patched below) */
    p += 2;
    static const unsigned char tail[] = {0x9d,                          /* popfq */
                                         0x48, 0x8d, 0xa4, 0x24, 0x80, 0x00, 0x00, 0x00}; /* lea rsp,[rsp+128] */
    memcpy(p, tail, sizeof tail);
    p += sizeof tail;
    memcpy(p, store, 9);
    p += 9;
    put_rel32(p, 0xe9, back);
    p += 5;
    skip[1] = (unsigned char)(p - (skip + 2));
    memcpy(p, tail, sizeof tail);
    p += sizeof tail;
    put_rel32(p, 0xe9, back);
    return p + 5;
}

static int near(const unsigned char *a, const unsigned char *b) {
    const int64_t d = (int64_t)(a - b);
    return d > -(INT64_C(1) << 31) + 4096 && d < (INT64_C(1) << 31) - 4096;
}

void runtime_install_mouse_camera(unsigned char *image, uint64_t image_size, unsigned char *hook_page,
                                  size_t hook_page_size) {
    if (!runtime_bindings_mouse_direct()) return;
    const char *env = getenv("BB_MOUSE_CAMERA");
    if (env && !strcmp(env, "stick")) {
        printf("Mouse camera: direct mode off (BB_MOUSE_CAMERA=stick)\n");
        return;
    }
    if (CAM_MAIN + sizeof(cam_main_bytes) > image_size || memcmp(image + CAM_MAIN, cam_main_bytes, sizeof cam_main_bytes)) {
        printf("Mouse camera: camera code does not match Bloodborne 1.09; using the stick mode\n");
        return;
    }
    for (size_t i = 0; i < 4; ++i) {
        if (cam_stores[i].offset + 9 > image_size || memcmp(image + cam_stores[i].offset, cam_stores[i].bytes, 9)) {
            printf("Mouse camera: camera store at 0x%" PRIx64 " does not match Bloodborne 1.09; using the stick mode\n",
                   cam_stores[i].offset);
            return;
        }
    }
    /* Two pages after the image: the flag (read-write), then the stubs (read and execute). */
    const size_t stub_size = (size_t)bb_cam_stub_size;
    const size_t page = 4096;
    if (!hook_page || hook_page_size < 2 * page || stub_size + 16 + 4 * 64 > page ||
        !near(hook_page, image + CAM_MAIN) || !near(hook_page + hook_page_size, image)) {
        printf("Mouse camera: no code page next to the game; using the stick mode\n");
        return;
    }
    active_flag = (volatile uint8_t *)hook_page;
    *active_flag = 0;
    unsigned char *code = hook_page + page;
    unsigned char *p = code;
    /* The main stub: a copy of bb_cam_stub with its two slots filled. */
    unsigned char *main_stub = p;
    memcpy(main_stub, bb_cam_stub, stub_size);
    const uint64_t apply = (uint64_t)(uintptr_t)runtime_mouse_camera_apply;
    const uint64_t back = (uint64_t)(uintptr_t)(image + CAM_MAIN + sizeof cam_main_bytes);
    memcpy(main_stub + stub_size - 16, &apply, 8);
    memcpy(main_stub + stub_size - 8, &back, 8);
    p = (unsigned char *)(((uintptr_t)(p + stub_size) + 15) & ~(uintptr_t)15);
    unsigned char *store_stub[4];
    for (size_t i = 0; i < 4; ++i) {
        store_stub[i] = p;
        p = put_store_stub(p, cam_stores[i].bytes, image + cam_stores[i].offset + 9, active_flag);
        p = (unsigned char *)(((uintptr_t)p + 15) & ~(uintptr_t)15);
    }
    if (mprotect(code, page, PROT_READ | PROT_EXEC)) {
        printf("Mouse camera: code page not executable; using the stick mode\n");
        return;
    }
    /* The sites: a rel32 jump to the stub, the rest NOPs (never reached). */
    unsigned char *site = image + CAM_MAIN;
    put_rel32(site, 0xe9, main_stub);
    memset(site + 5, 0x90, sizeof cam_main_bytes - 5);
    for (size_t i = 0; i < 4; ++i) {
        site = image + cam_stores[i].offset;
        put_rel32(site, 0xe9, store_stub[i]);
        memset(site + 5, 0x90, 4);
    }
    game_image = image;
    installed = 1;
    printf("Mouse camera: direct mode (camera update at 0x%" PRIx64 " hooked)\n", CAM_MAIN);
}
#else
void runtime_install_mouse_camera(unsigned char *image, uint64_t image_size, unsigned char *hook_page,
                                  size_t hook_page_size) {
    (void)image; (void)image_size; (void)hook_page; (void)hook_page_size;
}
#endif
