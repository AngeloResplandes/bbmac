// SPDX-License-Identifier: GPL-2.0-or-later
/* Direct 1:1 mouse camera (bbport.ini mouse_camera=direct): runtime_mouse_camera.c. */
#pragma once
#include <stddef.h>
#include <stdint.h>

/* Pages after the game image that probe.c keeps for the camera hook (flag page, code page). */
#define MOUSE_CAMERA_PAGES 2

/* Before the game starts: hooks the camera update when mouse_camera=direct and the code matches
 * 1.09 (else it logs why and the stick mode stays). `hook_page`: MOUSE_CAMERA_PAGES pages right
 * after the image, read-write. */
void runtime_install_mouse_camera(unsigned char *image, uint64_t image_size, unsigned char *hook_page,
                                  size_t hook_page_size);
/* The shared control block's accessor (gpu_process.c): the mouse's motion comes from there. */
void runtime_mouse_camera_set_shared(void *(*shared)(void));
/* Whether a patch over [offset, offset+size) would change a hooked camera site. */
int runtime_mouse_camera_sites_conflict(uint64_t offset, size_t size);
/* The game's thread, from the hook: turns the camera by the motion since the last update. */
void runtime_mouse_camera_apply(uintptr_t camera);
/* Turns `camera` by mouse counts (900 counts per radian; tests). */
void runtime_mouse_camera_turn(uintptr_t camera, float xrel, float yrel);
/* The direct camera turns the camera now (hooked, cursor held): the pad leaves the mouse out. */
int runtime_mouse_camera_active(void);
/* Active and the game reports a lock-on target (or the hooked update stopped for 100 ms): the
 * mouse switches targets through the pad instead. */
int runtime_mouse_camera_locked_on(void);
