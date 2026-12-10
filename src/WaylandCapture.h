/*
 * Copyright (c) 2026, libgui-wayland contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/Rect.h>

struct ext_image_capture_source_v1;
struct ext_image_copy_capture_frame_v1;
struct ext_image_copy_capture_manager_v1;
struct ext_image_copy_capture_session_v1;
struct ext_output_image_capture_source_manager_v1;
struct wl_buffer;

namespace LibWM {

class WaylandClient;

// Standard screen capture via ext-image-copy-capture-v1 and
// ext-image-capture-source-v1. Used by the Magnifier (asynchronous
// request_capture + captured_bitmap), `shot`, and ColourPicker (synchronous
// capture_now). Falls back to ScreenshotPortal when a compositor does not
// advertise these globals.
//
// Shares WaylandClient's mutex.
class WaylandCapture {
public:
    explicit WaylandCapture(WaylandClient&);

    bool is_available() const;
    void set_source_manager(ext_output_image_capture_source_manager_v1*);
    void set_capture_manager(ext_image_copy_capture_manager_v1*);

    RefPtr<Gfx::Bitmap> captured_bitmap() const;
    void request_capture(Gfx::IntRect const& region);
    RefPtr<Gfx::Bitmap> capture_now(Gfx::IntRect const& region, int timeout_ms);

    // --- protocol events ---
    void on_session_buffer_size(u32 width, u32 height);
    void on_session_shm_format(u32 format);
    void on_session_done();
    void on_session_stopped();
    void on_frame_ready();
    void on_frame_failed(u32 reason);

private:
    bool is_available_locked() const;
    void start_capture_locked(Gfx::IntRect const& region);
    bool ensure_shm_buffer_locked(u32 width, u32 height, u32 format);
    void finish_capture_locked(RefPtr<Gfx::Bitmap>);

    WaylandClient& m_client;
    ext_output_image_capture_source_manager_v1* m_source_manager { nullptr };
    ext_image_copy_capture_manager_v1* m_capture_manager { nullptr };

    ext_image_capture_source_v1* m_source { nullptr };
    ext_image_copy_capture_session_v1* m_session { nullptr };
    ext_image_copy_capture_frame_v1* m_frame { nullptr };

    Core::AnonymousBuffer m_shm_anon;
    wl_buffer* m_shm_buffer { nullptr };
    u32 m_shm_width { 0 };
    u32 m_shm_height { 0 };
    u32 m_shm_format { 0 };

    u32 m_buf_width { 0 };
    u32 m_buf_height { 0 };
    Optional<u32> m_chosen_shm_format;

    Gfx::IntRect m_pending_region;
    bool m_in_flight { false };
    u32 m_request_serial { 0 };
    u32 m_completed_serial { 0 };
    RefPtr<Gfx::Bitmap> m_captured;
};

}
