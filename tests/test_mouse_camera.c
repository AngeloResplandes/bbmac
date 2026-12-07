// SPDX-License-Identifier: GPL-2.0-or-later
/* The direct mouse camera (src/runtime_mouse_camera.c): its hook installed on a stand-in image with
 * the 1.09 camera code at the same offsets, then run: the main site calls the apply function with
 * the camera in r13 and still loads the pitch; the store sites skip the game's stores only while
 * the direct camera is active. Also the turn math (pitch limits, yaw wrap, drawn position) and
 * the refusals (another game version, mouse_camera=stick). */
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../src/runtime_mouse_camera.c"

static int overlay;
int bbgpu_overlay_captures_input(void) { return overlay; }

static BbGpuShared shared;
static void *get_shared(void) { return &shared; }

/* Calls `site` with r13 = camera and xmm0 = xmm1 = xmm5 = value; returns xmm0 + 1000 * xmm1 so
 * both loads can be checked. */
float call_site(const void *site, void *camera, float value);
__asm__(".text\n"
#ifdef __APPLE__
        "_call_site:\n"
#else
        "call_site:\n"
#endif
        "  pushq %r13\n"
        "  movq %rsi, %r13\n"
        "  movaps %xmm0, %xmm1\n"
        "  movaps %xmm0, %xmm5\n"
        "  callq *%rdi\n"
        "  movl $0x447a0000, %eax\n" /* 1000.0f */
        "  movd %eax, %xmm2\n"
        "  mulss %xmm2, %xmm1\n"
        "  addss %xmm1, %xmm0\n"
        "  popq %r13\n"
        "  retq\n");

static void load_ini(const char *text) {
    char path[]="/tmp/bbport-camera-test-XXXXXX";
    int fd=mkstemp(path);
    assert(fd>=0);
    assert(write(fd,text,strlen(text))==(ssize_t)strlen(text));
    close(fd);
    runtime_bindings_load(path);
    unlink(path);
}

#define F(camera, off) (((float *)(camera))[(off) / 4])

static void test_turn(void) {
    float *camera=calloc(1,0x400);
    F(camera,0x140)=0.0f; F(camera,0x144)=3.1f;
    F(camera,0x1ec)=1.0f; F(camera,0x1f0)=-1.0f;     /* the camera's own pitch limits */
    F(camera,0xd0)=0; F(camera,0xd4)=1; F(camera,0xd8)=0;      /* pivot */
    F(camera,0x100)=0; F(camera,0x104)=1; F(camera,0x108)=-4;  /* drawn 4 behind it */
    runtime_mouse_camera_turn((uintptr_t)camera,90.0f,450.0f);  /* 0.1 rad yaw, 0.5 rad pitch */
    assert(fabsf(F(camera,0x140)-0.5f)<1e-5f && F(camera,0x150)==F(camera,0x140) && F(camera,0x26c)==F(camera,0x140));
    assert(fabsf(F(camera,0x144)-(3.2f-6.28318531f))<1e-5f && F(camera,0x270)==F(camera,0x144)); /* wrapped */
    const float dx=F(camera,0x100), dy=F(camera,0x104)-1, dz=F(camera,0x108);
    assert(fabsf(sqrtf(dx*dx+dy*dy+dz*dz)-4.0f)<1e-4f);     /* still 4 from the pivot, turned */
    assert(dy>0.1f && dx<-0.1f);
    runtime_mouse_camera_turn((uintptr_t)camera,0.0f,9000.0f); /* 10 rad: clamped to the limit */
    assert(F(camera,0x140)==1.0f);
    F(camera,0x1ec)=0; F(camera,0x1f0)=0;                    /* nonsense limits: the defaults */
    runtime_mouse_camera_turn((uintptr_t)camera,0.0f,-9000.0f);
    assert(fabsf(F(camera,0x140)+1.94f)<1e-5f);
    free(camera);
}

static void test_hook(void) {
    const size_t page=4096, size=(0x143dde6+64+page-1)&~(page-1); /* past the last site */
    unsigned char *image=mmap(NULL,size+MOUSE_CAMERA_PAGES*page,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(image!=MAP_FAILED);
    memset(image,0xcc,size);
    memcpy(image+CAM_MAIN,cam_main_bytes,sizeof cam_main_bytes);
    image[CAM_MAIN+sizeof cam_main_bytes]=0xc3;
    for (int i=0;i<4;++i) {
        memcpy(image+cam_stores[i].offset,cam_stores[i].bytes,9);
        image[cam_stores[i].offset+9]=0xc3;
    }
    /* Off unless mouse_camera=direct; a different game is left alone. */
    load_ini("mouse_camera=stick\n");
    runtime_install_mouse_camera(image,size,image+size,MOUSE_CAMERA_PAGES*page);
    assert(!installed && !memcmp(image+CAM_MAIN,cam_main_bytes,sizeof cam_main_bytes));
    load_ini("mouse_camera=direct\n");
    image[cam_stores[2].offset]^=1;
    runtime_install_mouse_camera(image,size,image+size,MOUSE_CAMERA_PAGES*page);
    assert(!installed && image[CAM_MAIN]==0xc4);
    image[cam_stores[2].offset]^=1;
    assert(runtime_mouse_camera_sites_conflict(CAM_MAIN+17,4) && runtime_mouse_camera_sites_conflict(0x143c870,1));
    assert(!runtime_mouse_camera_sites_conflict(CAM_MAIN+18,4));
    runtime_install_mouse_camera(image,size,image+size,MOUSE_CAMERA_PAGES*page);
    assert(installed && image[CAM_MAIN]==0xe9);
    assert(mprotect(image,size,PROT_READ|PROT_EXEC)==0);

    runtime_mouse_camera_set_shared(get_shared);
    float *camera=calloc(1,0x400);
    F(camera,0x140)=0.25f; F(camera,0x150)=0.125f; F(camera,0x1ec)=1.5f; F(camera,0x1f0)=-1.5f;
    /* Cursor free: the camera is not turned, the loads still happen, the stores run. */
    float r=call_site(image+CAM_MAIN,camera,9.0f);
    assert(r==0.25f+1000.0f*0.125f && !runtime_mouse_camera_active() && F(camera,0x130)==0.0f);
    assert(call_site(image+cam_stores[0].offset,camera,2.0f)>0 && F(camera,0x144)==2.0f);
    /* Cursor held: 900 counts (q8) turn the yaw by one radian at the next update. */
    shared.mouse_captured=1;
    call_site(image+CAM_MAIN,camera,9.0f);                 /* first update: the baseline */
    assert(runtime_mouse_camera_active() && F(camera,0x130)==0.7f);
    F(camera,0x144)=0.0f;
    shared.mouse_x_q8+=900*256;
    r=call_site(image+CAM_MAIN,camera,9.0f);
    assert(fabsf(F(camera,0x144)-1.0f)<1e-5f && r==F(camera,0x140)+1000.0f*F(camera,0x150));
    /* Active: the game's own stores are skipped (the register keeps its value), all four. */
    for (int i=0;i<4;++i) {
        const float before[4]={F(camera,0x144),F(camera,0x130),F(camera,0x294),F(camera,0x144)};
        call_site(image+cam_stores[i].offset,camera,-5.0f);
        const unsigned off[4]={0x144,0x130,0x294,0x144};
        assert(F(camera,off[i])==before[i]);
    }
    /* Locked on (+0x154 == 1): not turned, reported to the pad. */
    F(camera,0x154)=1.0f;
    shared.mouse_x_q8+=900*256;
    call_site(image+CAM_MAIN,camera,9.0f);
    assert(fabsf(F(camera,0x144)-1.0f)<1e-5f && runtime_mouse_camera_locked_on());
    F(camera,0x154)=0.0f;
    /* The menu takes the cursor: inactive again, stores run. */
    overlay=1;
    call_site(image+CAM_MAIN,camera,9.0f);
    assert(!runtime_mouse_camera_active() && !runtime_mouse_camera_locked_on());
    call_site(image+cam_stores[3].offset,camera,-5.0f);
    assert(F(camera,0x144)==-5.0f);
    overlay=0;
    free(camera);
}

int main(void) {
    test_turn();
    test_hook();
    printf("PASS: direct mouse camera (turn, limits, drawn position, hook sites, stores, lock-on)\n");
    return 0;
}
