/*
 * Copyright (c) 2026, libgui-wayland contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LibWM.h"
#include "unchecked/WaylandClient.h"
#include "unchecked/WaylandSeat.h"
#include <AK/StringBuilder.h>
#include <LibCore/MimeData.h>
#include <LibCore/Timer.h>
#include <LibGUI/Application.h>
#include <LibGUI/DragOperation.h>
#include <LibGUI/Event.h>
#include <LibGUI/Painter.h>
#include <LibGUI/Widget.h>
#include <LibGUI/Window.h>
#include <LibGUI/ConnectionToWindowServer.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/SystemTheme.h>
#include <LibGfx/Color.h>
#include <LibGfx/StandardCursor.h>
#include <LibMain/Main.h>

class ColorWidget final : public GUI::Widget {
    C_OBJECT(ColorWidget)

public:
    ColorWidget()
    {
        set_focus_policy(GUI::FocusPolicy::StrongFocus);
    }
    virtual ~ColorWidget() override = default;

private:
    virtual void paint_event(GUI::PaintEvent& event) override
    {
        GUI::Painter painter(*this);
        painter.fill_rect(event.rect(), Gfx::Color::from_rgb(0x3050a0));
        painter.draw_rect(rect(), Gfx::Color::from_rgb(0xf0f0f0));
    }

    virtual void mousedown_event(GUI::MouseEvent& event) override
    {
        dbgln("TestWindow: mouse down at {},{} button {}", event.position().x(), event.position().y(), (int)event.button());
        if (event.button() == GUI::MouseButton::Secondary) {
            auto drag = GUI::DragOperation::construct();
            drag->set_text("libwm-outgoing-drag"sv);
            if (auto icon = Gfx::Bitmap::create(Gfx::BitmapFormat::BGRA8888, { 4, 4 }); !icon.is_error())
                drag->set_bitmap(icon.value().ptr());
            auto outcome = drag->exec();
            dbgln("TestWindow: outgoing drag finished outcome={}", (int)outcome);
        }
    }

    virtual void mouseup_event(GUI::MouseEvent& event) override
    {
        dbgln("TestWindow: mouse up at {},{} button {}", event.position().x(), event.position().y(), (int)event.button());
        if (window())
            window()->set_cursor(Gfx::StandardCursor::Hand);
    }

    virtual void doubleclick_event(GUI::MouseEvent& event) override
    {
        dbgln("TestWindow: mouse double click at {},{} button {}", event.position().x(), event.position().y(), (int)event.button());
    }

    virtual void mousewheel_event(GUI::MouseEvent& event) override
    {
        dbgln("TestWindow: mouse wheel delta={},{} at {},{}", event.wheel_delta_x(), event.wheel_delta_y(), event.position().x(), event.position().y());
    }

    virtual void keydown_event(GUI::KeyEvent& event) override
    {
        dbgln("TestWindow: key down code_point={} key={} modifiers={}", event.code_point(), (int)event.key(), event.modifiers());
    }

    virtual void keyup_event(GUI::KeyEvent& event) override
    {
        dbgln("TestWindow: key up code_point={} key={} modifiers={}", event.code_point(), (int)event.key(), event.modifiers());
    }

    virtual void drag_enter_event(GUI::DragEvent& event) override
    {
        dbgln("TestWindow: drag enter at {},{}", event.position().x(), event.position().y());
        event.accept();
    }

    virtual void drag_move_event(GUI::DragEvent& event) override
    {
        dbgln("TestWindow: drag move at {},{}", event.position().x(), event.position().y());
        event.accept();
    }

    virtual void drop_event(GUI::DropEvent& event) override
    {
        ByteString payload = event.text();
        if (payload.is_empty() && event.mime_data().has_format("text/plain"sv)) {
            auto bytes = event.mime_data().data("text/plain"sv);
            payload = ByteString { ReadonlyBytes { bytes.data(), bytes.size() } };
        }
        dbgln("TestWindow: drop at {},{} text='{}'", event.position().x(), event.position().y(), payload);
        event.accept();
    }
};

ErrorOr<int> serenity_main(Main::Arguments arguments)
{
    LibWM::initialize();

    auto app = TRY(GUI::Application::create(arguments));

    auto window = GUI::Window::construct();
    window->set_title("LibWM Test Window");
    window->set_rect(100, 100, 320, 240);
    window->set_obey_widget_min_size(false);
    window->set_minimum_size(120, 90);
    window->set_cursor(Gfx::StandardCursor::Hand);

    // Exercise the icon path (there is no xdg-toplevel-icon manager under the
    // test compositor, so this covers the serenity-window fallback).
    if (auto icon = Gfx::Bitmap::create(Gfx::BitmapFormat::BGRA8888, { 16, 16 }); !icon.is_error()) {
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                icon.value()->set_pixel(x, y, Gfx::Color::from_rgb(0x00a0ff));
        window->set_icon(icon.value());
    }

    auto widget = window->set_main_widget<ColorWidget>();
    widget->set_fill_with_background_color(true);
    window->show();
    window->set_modified(true);
    dbgln("TestWindow: modified={} min_size={}x{}", window->is_modified(), window->minimum_size().width(), window->minimum_size().height());

    // Exercise Wayland connection-lost reporting and graceful shutdown when the
    // headless compositor finishes and closes the Wayland socket.
    LibWM::WaylandClient::the().set_connection_lost_callback([&](ByteString const& reason) {
        dbgln("TestWindow: connection lost reason='{}'", reason);
        app->quit(0);
    });

    // Exercise zwp_text_input_v3 IME preedit and commit forwarding.
    LibWM::WaylandClient::the().seat().set_text_input_callbacks(
        [](String const& committed) {
            dbgln("TestWindow: IME commit='{}'", committed);
        },
        [](String const& preedit, i32 cursor_begin, i32 cursor_end) {
            dbgln("TestWindow: IME preedit='{}' cursor={}..{}", preedit, cursor_begin, cursor_end);
        },
        [](i32 before, i32 after) {
            dbgln("TestWindow: IME delete_surrounding={}..{}", before, after);
        });

    auto ime_and_title_timer = Core::Timer::create_single_shot(300, [&] {
        // Exercise UTF-8 clamping on an oversized (>4 KiB) Wayland window title so
        // xdg_toplevel.set_title never overflows libwayland's 4 KiB wire buffer.
        StringBuilder oversized;
        for (int i = 0; i < 600; ++i)
            oversized.append("🌊Wayland"sv);
        window->set_title(oversized.to_byte_string());
        dbgln("TestWindow: oversized UTF-8 title clamped and sent");

        LibWM::WaylandClient::the().seat().set_text_input_cursor_rect({ 10, 10, 2, 16 });
        LibWM::WaylandClient::the().seat().set_text_input_enabled(true);

        if (auto custom_cursor = Gfx::Bitmap::create(Gfx::BitmapFormat::BGRA8888, { 12, 12 }); !custom_cursor.is_error())
            window->set_cursor(*custom_cursor.value());

        window->set_has_alpha_channel(true);
        window->set_alpha_hit_threshold(0.5f);
        widget->update();
    });
    ime_and_title_timer->start();

    // The shim owns the presented window state; the WindowServer connection
    // answers the client's queries from it. The full title survives (only the
    // copy sent to the compositor is clamped), and the alpha flag follows the
    // backing store.
    auto state_timer = Core::Timer::create_single_shot(1500, [&] {
        auto& wayland = LibWM::WaylandClient::the();
        auto const id = window->window_id();
        auto const min_size = wayland.window_minimum_size(id);
        dbgln("TestWindow: shim state title_bytes={} min_size={}x{} alpha={}",
            wayland.window_title(id).length(), min_size.width(), min_size.height(), wayland.window_has_alpha(id));
        window->set_title("LibWM Test Window");
    });
    state_timer->start();

    // Synchronous WindowServer requests that once had no handler: LibIPC sent no
    // reply and the application blocked forever. Each must answer.
    auto sync_timer = Core::Timer::create_single_shot(2000, [&] {
        auto& server = GUI::ConnectionToWindowServer::the();
        auto const id = window->window_id();
        bool const minimized_before = server.is_minimized(id);
        auto screen = server.get_screen_bitmap({}, {});
        auto region = server.get_screen_bitmap(Gfx::IntRect { 100, 100, 200, 200 }, {});
        auto around = server.get_screen_bitmap_around_cursor({ 64, 64 });
        auto around_location = server.get_screen_bitmap_around_location({ 64, 64 }, { 200, 200 });
        auto color = server.get_color_under_cursor();
        bool const override_applied = server.set_system_theme_override(Gfx::current_system_theme_buffer());
        bool const overridden = server.is_system_theme_overridden();
        server.async_clear_system_theme_override();
        bool const cleared = !server.is_system_theme_overridden();
        window->set_minimized(true);
        bool const minimized_after = server.is_minimized(id);
        dbgln("TestWindow: sync requests answered minimized={}->{} screen_bitmap={} around_cursor={} around_location={} color_under_cursor={} theme_override={} overridden={} cleared={}",
            minimized_before, minimized_after, screen.is_valid(), around.is_valid(), around_location.is_valid(),
            color.has_value() ? "ok" : "none", override_applied, overridden, cleared);
        if (screen.is_valid() && screen.bitmap())
            dbgln("TestWindow: screenshot whole {}x{}", screen.bitmap()->width(), screen.bitmap()->height());
        if (region.is_valid() && region.bitmap())
            dbgln("TestWindow: screenshot region {}x{}", region.bitmap()->width(), region.bitmap()->height());
        if (around.is_valid() && around.bitmap())
            dbgln("TestWindow: screenshot around {}x{}", around.bitmap()->width(), around.bitmap()->height());
        if (around_location.is_valid() && around_location.bitmap())
            dbgln("TestWindow: screenshot around location {}x{}", around_location.bitmap()->width(), around_location.bitmap()->height());
        if (color.has_value())
            dbgln("TestWindow: color under cursor #{:02x}{:02x}{:02x}",
                color->red(), color->green(), color->blue());
    });
    sync_timer->start();

    auto quit_timer = Core::Timer::create_single_shot(6000, [&] { app->quit(0); });
    quit_timer->start();
    return app->exec();
}
