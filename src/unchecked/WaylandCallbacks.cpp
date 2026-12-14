/*
 * Copyright (c) 2026, libgui-wayland contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The unchecked Wayland/C callback layer.
//
// wl_listener entry points are C ABI functions that receive raw wl_* pointers
// and a void* owner. They cannot be Safe C++: the pointer is untyped, the
// lifetime is owned by the protocol, and the callback is registered in a C
// struct. Keep the implementations here (the declarations stay in
// WaylandEvents.h) and let the checked code own the state.

#include "unchecked/WaylandApi.h"

#include "Environment.h"
#include "unchecked/WaylandClient.h"
#include "unchecked/WaylandEvents.h"

namespace LibWM {

void WaylandEvents::popup_configure(void*, xdg_popup*, int32_t x, int32_t y, int32_t width, int32_t height)
{
    trace("LibWM/Wayland: popup configure at {},{} size {}x{}", x, y, width, height);
}

void WaylandEvents::popup_done(void* data, xdg_popup* popup)
{
    static_cast<WaylandClient*>(data)->on_popup_done(popup);
}

void WaylandEvents::popup_repositioned(void*, xdg_popup*, uint32_t) { }

}
