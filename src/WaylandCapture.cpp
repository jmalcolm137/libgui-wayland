/*
 * Copyright (c) 2026, libgui-wayland contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "WaylandCapture.h"
#include "Environment.h"
#include "WaylandClient.h"
#include "WaylandOutputs.h"
#include <string.h>
#include <wayland-client.h>

#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"

namespace LibWM {

using MutexLocker = WaylandClient::MutexLocker;

// --- ext_image_copy_capture_session_v1 ----------------------------------------

static void session_buffer_size(void* data, ext_image_copy_capture_session_v1*, uint32_t width, uint32_t height)
{
    static_cast<WaylandCapture*>(data)->on_session_buffer_size(width, height);
}

static void session_shm_format(void* data, ext_image_copy_capture_session_v1*, uint32_t format)
{
    static_cast<WaylandCapture*>(data)->on_session_shm_format(format);
}

static void session_dmabuf_device(void*, ext_image_copy_capture_session_v1*, wl_array*) { }
static void session_dmabuf_format(void*, ext_image_copy_capture_session_v1*, uint32_t, wl_array*) { }

static void session_done(void* data, ext_image_copy_capture_session_v1*)
{
    static_cast<WaylandCapture*>(data)->on_session_done();
}

static void session_stopped(void* data, ext_image_copy_capture_session_v1*)
{
    static_cast<WaylandCapture*>(data)->on_session_stopped();
}

static ext_image_copy_capture_session_v1_listener const s_session_listener = {
    .buffer_size = session_buffer_size,
    .shm_format = session_shm_format,
    .dmabuf_device = session_dmabuf_device,
    .dmabuf_format = session_dmabuf_format,
    .done = session_done,
    .stopped = session_stopped,
};

// --- ext_image_copy_capture_frame_v1 ------------------------------------------

static void frame_transform(void*, ext_image_copy_capture_frame_v1*, uint32_t) { }
static void frame_damage(void*, ext_image_copy_capture_frame_v1*, int32_t, int32_t, int32_t, int32_t) { }
static void frame_presentation_time(void*, ext_image_copy_capture_frame_v1*, uint32_t, uint32_t, uint32_t) { }

static void frame_ready(void* data, ext_image_copy_capture_frame_v1*)
{
    static_cast<WaylandCapture*>(data)->on_frame_ready();
}

static void frame_failed(void* data, ext_image_copy_capture_frame_v1*, uint32_t reason)
{
    static_cast<WaylandCapture*>(data)->on_frame_failed(reason);
}

static ext_image_copy_capture_frame_v1_listener const s_frame_listener = {
    .transform = frame_transform,
    .damage = frame_damage,
    .presentation_time = frame_presentation_time,
    .ready = frame_ready,
    .failed = frame_failed,
};

WaylandCapture::WaylandCapture(WaylandClient& client)
    : m_client(client)
{
}

bool WaylandCapture::is_available_locked() const
{
    return m_source_manager != nullptr
        && m_capture_manager != nullptr
        && m_client.m_shm != nullptr
        && m_client.outputs().primary_output() != nullptr;
}

bool WaylandCapture::is_available() const
{
    MutexLocker locker(m_client.m_mutex);
    return is_available_locked();
}

void WaylandCapture::set_source_manager(ext_output_image_capture_source_manager_v1* manager)
{
    MutexLocker locker(m_client.m_mutex);
    m_source_manager = manager;
}

void WaylandCapture::set_capture_manager(ext_image_copy_capture_manager_v1* manager)
{
    MutexLocker locker(m_client.m_mutex);
    m_capture_manager = manager;
}

RefPtr<Gfx::Bitmap> WaylandCapture::captured_bitmap() const
{
    MutexLocker locker(m_client.m_mutex);
    return copy_for_other_thread(m_captured.ptr());
}

void WaylandCapture::start_capture_locked(Gfx::IntRect const& region)
{
    m_pending_region = region;
    if (m_in_flight)
        return;

    auto* output = m_client.outputs().primary_output();
    if (!output)
        return;

    m_buf_width = 0;
    m_buf_height = 0;
    m_chosen_shm_format.clear();

    m_source = ext_output_image_capture_source_manager_v1_create_source(m_source_manager, output);
    if (!m_source)
        return;
    m_session = ext_image_copy_capture_manager_v1_create_session(m_capture_manager, m_source, 0);
    if (!m_session) {
        ext_image_capture_source_v1_destroy(m_source);
        m_source = nullptr;
        return;
    }
    ext_image_copy_capture_session_v1_add_listener(m_session, &s_session_listener, this);
    m_in_flight = true;
    ++m_request_serial;
    wl_display_flush(m_client.m_display);
}

void WaylandCapture::request_capture(Gfx::IntRect const& region)
{
    MutexLocker locker(m_client.m_mutex);
    if (!is_available_locked() || region.is_empty())
        return;
    start_capture_locked(region);
}

RefPtr<Gfx::Bitmap> WaylandCapture::capture_now(Gfx::IntRect const& region, int timeout_ms)
{
    u32 serial = 0;
    {
        MutexLocker locker(m_client.m_mutex);
        if (!is_available_locked() || region.is_empty())
            return nullptr;
        start_capture_locked(region);
        if (!m_in_flight)
            return nullptr;
        serial = m_request_serial;
    }
    bool const arrived = m_client.dispatch_until([&] {
        MutexLocker locker(m_client.m_mutex);
        return m_completed_serial >= serial;
    }, timeout_ms);
    MutexLocker locker(m_client.m_mutex);
    return arrived ? copy_for_other_thread(m_captured.ptr()) : nullptr;
}

void WaylandCapture::on_session_buffer_size(u32 width, u32 height)
{
    MutexLocker locker(m_client.m_mutex);
    m_buf_width = width;
    m_buf_height = height;
}

void WaylandCapture::on_session_shm_format(u32 format)
{
    MutexLocker locker(m_client.m_mutex);
    if (format == WL_SHM_FORMAT_ARGB8888)
        m_chosen_shm_format = format;
    else if (format == WL_SHM_FORMAT_XRGB8888 && !m_chosen_shm_format.has_value())
        m_chosen_shm_format = format;
}

bool WaylandCapture::ensure_shm_buffer_locked(u32 width, u32 height, u32 format)
{
    if (m_shm_buffer && m_shm_width == width && m_shm_height == height && m_shm_format == format)
        return true;

    if (m_shm_buffer) {
        wl_buffer_destroy(m_shm_buffer);
        m_shm_buffer = nullptr;
    }
    m_shm_anon = {};
    m_shm_width = 0;
    m_shm_height = 0;
    m_shm_format = 0;

    size_t const stride = static_cast<size_t>(width) * sizeof(u32);
    size_t const size = stride * static_cast<size_t>(height);
    auto anon = Core::AnonymousBuffer::create_with_size(size);
    if (anon.is_error())
        return false;

    auto* pool = wl_shm_create_pool(m_client.m_shm, anon.value().fd(), static_cast<int>(size));
    if (!pool)
        return false;
    auto* buffer = wl_shm_pool_create_buffer(pool, 0, static_cast<int>(width), static_cast<int>(height), static_cast<int>(stride), format);
    wl_shm_pool_destroy(pool);
    if (!buffer)
        return false;

    m_shm_anon = anon.release_value();
    m_shm_buffer = buffer;
    m_shm_width = width;
    m_shm_height = height;
    m_shm_format = format;
    return true;
}

void WaylandCapture::on_session_done()
{
    MutexLocker locker(m_client.m_mutex);
    if (!m_in_flight || !m_session || m_frame)
        return;
    if (m_buf_width == 0 || m_buf_height == 0 || !m_chosen_shm_format.has_value()) {
        finish_capture_locked(nullptr);
        return;
    }
    if (!ensure_shm_buffer_locked(m_buf_width, m_buf_height, *m_chosen_shm_format)) {
        finish_capture_locked(nullptr);
        return;
    }
    m_frame = ext_image_copy_capture_session_v1_create_frame(m_session);
    if (!m_frame) {
        finish_capture_locked(nullptr);
        return;
    }
    ext_image_copy_capture_frame_v1_add_listener(m_frame, &s_frame_listener, this);
    ext_image_copy_capture_frame_v1_attach_buffer(m_frame, m_shm_buffer);
    ext_image_copy_capture_frame_v1_damage_buffer(m_frame, 0, 0, static_cast<int>(m_buf_width), static_cast<int>(m_buf_height));
    ext_image_copy_capture_frame_v1_capture(m_frame);
    wl_display_flush(m_client.m_display);
}

void WaylandCapture::on_session_stopped()
{
    MutexLocker locker(m_client.m_mutex);
    if (m_in_flight)
        finish_capture_locked(nullptr);
}

void WaylandCapture::on_frame_ready()
{
    MutexLocker locker(m_client.m_mutex);
    if (!m_in_flight || !m_shm_anon.is_valid() || m_shm_width == 0 || m_shm_height == 0) {
        finish_capture_locked(nullptr);
        return;
    }

    auto const screen_size = m_client.outputs().screen_size();
    double const sx = screen_size.width() > 0 ? static_cast<double>(m_shm_width) / screen_size.width() : 1.0;
    double const sy = screen_size.height() > 0 ? static_cast<double>(m_shm_height) / screen_size.height() : 1.0;

    Gfx::IntRect const scaled {
        { static_cast<int>(m_pending_region.x() * sx), static_cast<int>(m_pending_region.y() * sy) },
        { max(1, static_cast<int>(m_pending_region.width() * sx)), max(1, static_cast<int>(m_pending_region.height() * sy)) },
    };
    Gfx::IntRect const full_rect { 0, 0, static_cast<int>(m_shm_width), static_cast<int>(m_shm_height) };
    Gfx::IntRect const crop = scaled.intersected(full_rect);

    RefPtr<Gfx::Bitmap> result;
    if (!crop.is_empty()) {
        auto const bitmap_format = m_shm_format == WL_SHM_FORMAT_ARGB8888 ? Gfx::BitmapFormat::BGRA8888 : Gfx::BitmapFormat::BGRx8888;
        if (auto created = Gfx::Bitmap::create(bitmap_format, crop.size()); !created.is_error()) {
            auto& bitmap = *created.value();
            auto const* src_base = m_shm_anon.data<u8 const>();
            size_t const src_stride = static_cast<size_t>(m_shm_width) * sizeof(u32);
            size_t const copy_bytes = static_cast<size_t>(crop.width()) * sizeof(u32);
            for (int y = 0; y < crop.height(); ++y) {
                auto const* src_row = src_base + static_cast<size_t>(crop.y() + y) * src_stride + static_cast<size_t>(crop.x()) * sizeof(u32);
                memcpy(bitmap.scanline(y), src_row, copy_bytes);
            }
            result = created.release_value();
        }
    }

    if (result)
        trace("LibWM/Wayland: ext-image-copy-capture served {}x{}", result->width(), result->height());
    finish_capture_locked(move(result));
}

void WaylandCapture::on_frame_failed(u32 reason)
{
    MutexLocker locker(m_client.m_mutex);
    trace("LibWM/Wayland: ext-image-copy-capture failed (reason={})", reason);
    if (m_in_flight)
        finish_capture_locked(nullptr);
}

void WaylandCapture::finish_capture_locked(RefPtr<Gfx::Bitmap> bitmap)
{
    if (m_frame) {
        ext_image_copy_capture_frame_v1_destroy(m_frame);
        m_frame = nullptr;
    }
    if (m_session) {
        ext_image_copy_capture_session_v1_destroy(m_session);
        m_session = nullptr;
    }
    if (m_source) {
        ext_image_capture_source_v1_destroy(m_source);
        m_source = nullptr;
    }
    m_in_flight = false;
    m_chosen_shm_format.clear();
    if (bitmap)
        m_captured = move(bitmap);
    m_completed_serial = m_request_serial;
    wl_display_flush(m_client.m_display);
}

}
