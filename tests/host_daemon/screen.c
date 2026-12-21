/* SPDX-License-Identifier: MPL-2.0 */
/* Copyright (c) 2026 NBTFoundry */
/* The host has no QNX Screen: every call NBT-AAD makes fails (ENOSYS), as on a
 * unit without a display; its windows stay off. One line per function the
 * daemon links (the link fails when a newer NBT-AAD calls another). */
#include <errno.h>

#define NF_AA_NO_SCREEN(name) \
  int name() {                \
    errno = ENOSYS;           \
    return -1;                \
  }

NF_AA_NO_SCREEN(screen_create_context)
NF_AA_NO_SCREEN(screen_create_event)
NF_AA_NO_SCREEN(screen_create_pixmap)
NF_AA_NO_SCREEN(screen_create_pixmap_buffer)
NF_AA_NO_SCREEN(screen_create_window_buffers)
NF_AA_NO_SCREEN(screen_create_window_group)
NF_AA_NO_SCREEN(screen_create_window_type)
NF_AA_NO_SCREEN(screen_destroy_context)
NF_AA_NO_SCREEN(screen_destroy_pixmap)
NF_AA_NO_SCREEN(screen_destroy_window)
NF_AA_NO_SCREEN(screen_fill)
NF_AA_NO_SCREEN(screen_get_buffer_property_iv)
NF_AA_NO_SCREEN(screen_get_buffer_property_pv)
NF_AA_NO_SCREEN(screen_get_context_property_iv)
NF_AA_NO_SCREEN(screen_get_context_property_pv)
NF_AA_NO_SCREEN(screen_get_display_property_iv)
NF_AA_NO_SCREEN(screen_get_event)
NF_AA_NO_SCREEN(screen_get_event_property_iv)
NF_AA_NO_SCREEN(screen_get_event_property_pv)
NF_AA_NO_SCREEN(screen_get_pixmap_property_pv)
NF_AA_NO_SCREEN(screen_get_window_property_cv)
NF_AA_NO_SCREEN(screen_get_window_property_iv)
NF_AA_NO_SCREEN(screen_get_window_property_pv)
NF_AA_NO_SCREEN(screen_post_window)
NF_AA_NO_SCREEN(screen_read_display)
NF_AA_NO_SCREEN(screen_set_pixmap_property_iv)
NF_AA_NO_SCREEN(screen_set_window_property_cv)
NF_AA_NO_SCREEN(screen_set_window_property_iv)
NF_AA_NO_SCREEN(screen_set_window_property_pv)
