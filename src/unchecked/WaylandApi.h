/*
 * Copyright (c) 2026, libgui-wayland contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

// The unchecked Wayland/C boundary.
//
// This is the only header through which checked LibWM code sees the raw
// Wayland C API. Keep the C headers here, not in the SDE sources; the
// boundary checker (scripts/check-unchecked-boundary.sh) enforces it.
//
// The C types are still raw pointers and C callbacks. Code that touches them
// is boundary code: it lives in src/unchecked/ (or is explicitly listed as a
// boundary translation unit) and is not checked by safecc's -fsafe-cxx. The
// SDE logic above it uses the Safe-SerenityOS subset and handles opaque
// handles/ids, not wl_* pointers.

#include <linux/input-event-codes.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "ext-input-observation-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "pointer-warp-v1-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "serenity-window-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "xdg-decoration-client-protocol.h"
#include "xdg-dialog-v1-client-protocol.h"
#include "xdg-output-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include "xdg-toplevel-icon-v1-client-protocol.h"
