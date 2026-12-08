/*
 * Copyright (c) 2026, libgui-wayland contributors
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "ConfigServerConnection.h"
#include "Environment.h"
#include <AK/LexicalPath.h>
#include <AK/StringBuilder.h>
#include <LibCore/ConfigFile.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/FileWatcher.h>
#include <LibCore/Timer.h>

namespace LibWM {

ConfigServerConnection::ConfigServerConnection(NonnullOwnPtr<Core::LocalSocket> socket)
    : IPC::Connection<ConfigServerEndpoint, ConfigClientEndpoint>(*this, move(socket))
    , ConfigClientEndpoint::Proxy<ConfigServerEndpoint>(*this, {})
{
}

ByteString ConfigServerConnection::config_directory()
{
    return Environment::config_directory();
}

ByteString ConfigServerConnection::domain_file_path(ByteString const& domain_name)
{
    LexicalPath const lexical { domain_name };
    auto safe_name = lexical.basename();
    if (safe_name.is_empty())
        safe_name = "default"sv;
    return ByteString::formatted("{}/{}.ini", config_directory(), safe_name);
}

ConfigServerConnection::GroupMap& ConfigServerConnection::domain(ByteString const& name)
{
    auto& groups = m_domains.ensure(name);
    if (!m_loaded_domains.contains(name)) {
        m_loaded_domains.set(name);
        load_domain_from_disk(name, groups);
    }
    ensure_watching_config_directory();
    return groups;
}

void ConfigServerConnection::ensure_watching_config_directory()
{
    if (m_watching_config_directory)
        return;
    m_watching_config_directory = true;

    auto directory_path = config_directory();
    if (Core::Directory::create(directory_path, Core::Directory::CreateDirectories::Yes).is_error())
        return;

    auto watcher_or_error = Core::FileWatcher::create(Core::FileWatcherFlags::Nonblock);
    if (watcher_or_error.is_error()) {
        dbgln("LibWM: cannot watch the config directory: {}", watcher_or_error.error());
        return;
    }
    m_file_watcher = watcher_or_error.release_value();
    m_file_watcher->on_change = [this](Core::FileWatcherEvent const& event) {
        if (event.type == Core::FileWatcherEvent::Type::Invalid)
            return;
        // LexicalPath::basename() returns a StringView into the LexicalPath;
        // keep the owner alive or the view dangles past this statement.
        LexicalPath const lexical_path { event.event_path };
        auto name = lexical_path.basename();
        if (!name.ends_with(".ini"sv))
            return;
        auto domain_name = name.substring_view(0, name.length() - 4).to_byte_string();
        if (!m_loaded_domains.contains(domain_name) && !m_monitored_domains.contains(domain_name))
            return;

        // An INI write can produce several inotify events (truncate, write,
        // close). Coalesce them so the domain is not reloaded from a half-written
        // file and listeners do not see a transient removal of every key.
        m_pending_reloads.set(domain_name);
        if (!m_reload_timer) {
            m_reload_timer = Core::Timer::create_single_shot(50, [this] {
                auto pending = move(m_pending_reloads);
                m_pending_reloads.clear();
                for (auto const& pending_domain : pending)
                    reload_domain_from_disk(pending_domain);
            });
        }
        if (m_reload_timer->is_active())
            m_reload_timer->restart();
        else
            m_reload_timer->start();
    };

    auto const mask = Core::FileWatcherEvent::Type::ContentModified
        | Core::FileWatcherEvent::Type::ChildCreated
        | Core::FileWatcherEvent::Type::ChildDeleted
        | Core::FileWatcherEvent::Type::MetadataModified;
    if (auto result = m_file_watcher->add_watch(directory_path, mask); result.is_error())
        dbgln("LibWM: cannot watch '{}': {}", directory_path, result.error());
}

void ConfigServerConnection::reload_domain_from_disk(ByteString const& domain_name)
{
    auto domain_it = m_domains.find(domain_name);
    if (domain_it == m_domains.end())
        return;

    auto config_or_error = Core::ConfigFile::open(domain_file_path(domain_name), Core::ConfigFile::AllowWriting::No);
    if (config_or_error.is_error())
        return;
    auto& config = *config_or_error.value();
    auto& groups = domain_it->value;
    bool const notify = m_monitored_domains.contains(domain_name);

    for (auto const& group_name : config.groups()) {
        auto group_it = groups.find(group_name);
        if (group_it == groups.end()) {
            auto& new_group = groups.ensure(group_name);
            for (auto const& key : config.keys(group_name)) {
                auto new_value = config.read_entry(group_name, key);
                new_group.set(key, Value { Value::Type::String, new_value, 0, false, true });
                if (notify)
                    async_notify_changed_string_value(domain_name, group_name, key, new_value);
            }
            if (notify)
                async_notify_added_group(domain_name, group_name);
            continue;
        }

        auto& group = group_it->value;
        Vector<ByteString> removed_keys;
        for (auto const& key_entry : group) {
            if (!config.has_key(group_name, key_entry.key))
                removed_keys.append(key_entry.key);
        }
        for (auto const& key : removed_keys) {
            group.remove(key);
            if (notify)
                async_notify_removed_key(domain_name, group_name, key);
        }

        for (auto const& key : config.keys(group_name)) {
            auto new_text = config.read_entry(group_name, key);
            auto key_it = group.find(key);
            if (key_it == group.end()) {
                group.set(key, Value { Value::Type::String, new_text, 0, false, true });
                if (notify)
                    async_notify_changed_string_value(domain_name, group_name, key, new_text);
                continue;
            }

            auto& value = key_it->value;
            switch (value.type) {
            case Value::Type::I32: {
                auto parsed = new_text.to_number<i32>();
                if (parsed.has_value() && *parsed != static_cast<i32>(value.integer)) {
                    value.integer = *parsed;
                    value.from_disk = false;
                    if (notify)
                        async_notify_changed_i32_value(domain_name, group_name, key, *parsed);
                }
                break;
            }
            case Value::Type::U32: {
                auto parsed = new_text.to_number<u32>();
                if (parsed.has_value() && *parsed != static_cast<u32>(value.integer)) {
                    value.integer = *parsed;
                    value.from_disk = false;
                    if (notify)
                        async_notify_changed_u32_value(domain_name, group_name, key, *parsed);
                }
                break;
            }
            case Value::Type::Bool: {
                Optional<bool> parsed;
                if (new_text.equals_ignoring_ascii_case("true"sv) || new_text == "1"sv)
                    parsed = true;
                else if (new_text.equals_ignoring_ascii_case("false"sv) || new_text == "0"sv)
                    parsed = false;
                if (parsed.has_value() && *parsed != value.boolean) {
                    value.boolean = *parsed;
                    value.from_disk = false;
                    if (notify)
                        async_notify_changed_bool_value(domain_name, group_name, key, *parsed);
                }
                break;
            }
            case Value::Type::String:
                if (value.string != new_text) {
                    value.string = new_text;
                    value.from_disk = false;
                    if (notify)
                        async_notify_changed_string_value(domain_name, group_name, key, new_text);
                }
                break;
            }
        }
    }

    Vector<ByteString> removed_groups;
    for (auto const& group_entry : groups) {
        if (!config.has_group(group_entry.key))
            removed_groups.append(group_entry.key);
    }
    for (auto const& group_name : removed_groups) {
        groups.remove(group_name);
        if (notify)
            async_notify_removed_group(domain_name, group_name);
    }
}

void ConfigServerConnection::load_domain_from_disk(ByteString const& domain_name, GroupMap& groups)
{
    auto path = domain_file_path(domain_name);
    auto config_or_error = Core::ConfigFile::open(path, Core::ConfigFile::AllowWriting::No);
    if (config_or_error.is_error())
        return;
    auto& config = *config_or_error.value();
    for (auto const& group_name : config.groups()) {
        auto& group = groups.ensure(group_name);
        for (auto const& key : config.keys(group_name)) {
            if (!group.contains(key))
                group.set(key, Value { Value::Type::String, config.read_entry(group_name, key), 0, false, true });
        }
    }
}

void ConfigServerConnection::sync_domain_to_disk(ByteString const& domain_name)
{
    auto dir = config_directory();
    if (Core::Directory::create(dir, Core::Directory::CreateDirectories::Yes).is_error())
        return;
    auto path = domain_file_path(domain_name);
    auto file_or_error = Core::File::open(path, Core::File::OpenMode::Write);
    if (file_or_error.is_error())
        return;

    StringBuilder builder;
    if (auto domain_it = m_domains.find(domain_name); domain_it != m_domains.end()) {
        for (auto const& group_entry : domain_it->value) {
            builder.appendff("[{}]\n", group_entry.key);
            for (auto const& key_entry : group_entry.value) {
                auto const& val = key_entry.value;
                switch (val.type) {
                case Value::Type::String:
                    builder.appendff("{}={}\n", key_entry.key, val.string);
                    break;
                case Value::Type::I32:
                    builder.appendff("{}={}\n", key_entry.key, static_cast<i32>(val.integer));
                    break;
                case Value::Type::U32:
                    builder.appendff("{}={}\n", key_entry.key, static_cast<u32>(val.integer));
                    break;
                case Value::Type::Bool:
                    builder.appendff("{}={}\n", key_entry.key, val.boolean ? "true"sv : "false"sv);
                    break;
                }
            }
            builder.append('\n');
        }
    }
    (void)file_or_error.value()->write_until_depleted(builder.string_view());
}

ConfigServerConnection::Value* ConfigServerConnection::find_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key)
{
    auto& groups = domain(domain_name);
    auto group_it = groups.find(group_name);
    if (group_it == groups.end())
        return nullptr;
    auto key_it = group_it->value.find(key);
    if (key_it == group_it->value.end())
        return nullptr;
    return &key_it->value;
}

void ConfigServerConnection::store(ByteString const& domain_name, ByteString const& group_name, ByteString const& key, Value value)
{
    domain(domain_name).ensure(group_name).set(key, move(value));
    sync_domain_to_disk(domain_name);
}

void ConfigServerConnection::monitor_domain(ByteString const& domain_name)
{
    m_monitored_domains.set(domain_name);
}

void ConfigServerConnection::pledge_domains(Vector<ByteString> const& domains)
{
    for (auto const& domain_name : domains)
        m_pledged_domains.set(domain_name);
}

Messages::ConfigServer::ListConfigGroupsResponse ConfigServerConnection::list_config_groups(ByteString const& domain_name)
{
    Vector<ByteString> groups;
    for (auto const& entry : domain(domain_name))
        groups.append(entry.key);
    return Messages::ConfigServer::ListConfigGroupsResponse(move(groups));
}

Messages::ConfigServer::ListConfigKeysResponse ConfigServerConnection::list_config_keys(ByteString const& domain_name, ByteString const& group_name)
{
    Vector<ByteString> keys;
    auto& groups = domain(domain_name);
    if (auto group_it = groups.find(group_name); group_it != groups.end()) {
        for (auto const& entry : group_it->value)
            keys.append(entry.key);
    }
    return Messages::ConfigServer::ListConfigKeysResponse(move(keys));
}

Messages::ConfigServer::ReadStringValueResponse ConfigServerConnection::read_string_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key)
{
    if (auto* value = find_value(domain_name, group_name, key); value && (value->type == Value::Type::String || value->from_disk))
        return Messages::ConfigServer::ReadStringValueResponse(value->string);
    return Messages::ConfigServer::ReadStringValueResponse(Optional<ByteString> {});
}

Messages::ConfigServer::ReadI32ValueResponse ConfigServerConnection::read_i32_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key)
{
    if (auto* value = find_value(domain_name, group_name, key)) {
        if (value->type == Value::Type::I32)
            return Messages::ConfigServer::ReadI32ValueResponse(Optional<i32> { static_cast<i32>(value->integer) });
        if (value->from_disk) {
            if (auto parsed = value->string.to_number<i32>(); parsed.has_value()) {
                // Remember how this entry is used: a later external write is
                // delivered as an i32 notification, not as a string one.
                value->type = Value::Type::I32;
                value->integer = *parsed;
                value->from_disk = false;
                return Messages::ConfigServer::ReadI32ValueResponse(parsed);
            }
        }
    }
    return Messages::ConfigServer::ReadI32ValueResponse(Optional<i32> {});
}

Messages::ConfigServer::ReadU32ValueResponse ConfigServerConnection::read_u32_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key)
{
    if (auto* value = find_value(domain_name, group_name, key)) {
        if (value->type == Value::Type::U32)
            return Messages::ConfigServer::ReadU32ValueResponse(Optional<u32> { static_cast<u32>(value->integer) });
        if (value->from_disk) {
            if (auto parsed = value->string.to_number<u32>(); parsed.has_value()) {
                value->type = Value::Type::U32;
                value->integer = *parsed;
                value->from_disk = false;
                return Messages::ConfigServer::ReadU32ValueResponse(parsed);
            }
        }
    }
    return Messages::ConfigServer::ReadU32ValueResponse(Optional<u32> {});
}

Messages::ConfigServer::ReadBoolValueResponse ConfigServerConnection::read_bool_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key)
{
    if (auto* value = find_value(domain_name, group_name, key)) {
        if (value->type == Value::Type::Bool)
            return Messages::ConfigServer::ReadBoolValueResponse(Optional<bool> { value->boolean });
        if (value->from_disk) {
            Optional<bool> parsed;
            if (value->string.equals_ignoring_ascii_case("true"sv) || value->string == "1"sv)
                parsed = true;
            else if (value->string.equals_ignoring_ascii_case("false"sv) || value->string == "0"sv)
                parsed = false;
            if (parsed.has_value()) {
                value->type = Value::Type::Bool;
                value->boolean = *parsed;
                value->from_disk = false;
                return Messages::ConfigServer::ReadBoolValueResponse(parsed);
            }
        }
    }
    return Messages::ConfigServer::ReadBoolValueResponse(Optional<bool> {});
}

void ConfigServerConnection::write_string_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key, ByteString const& value)
{
    store(domain_name, group_name, key, Value { Value::Type::String, value, 0, false, false });
}

void ConfigServerConnection::write_i32_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key, i32 value)
{
    store(domain_name, group_name, key, Value { Value::Type::I32, {}, value, false, false });
}

void ConfigServerConnection::write_u32_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key, u32 value)
{
    store(domain_name, group_name, key, Value { Value::Type::U32, {}, value, false, false });
}

void ConfigServerConnection::write_bool_value(ByteString const& domain_name, ByteString const& group_name, ByteString const& key, bool value)
{
    store(domain_name, group_name, key, Value { Value::Type::Bool, {}, 0, value, false });
}

void ConfigServerConnection::remove_key_entry(ByteString const& domain_name, ByteString const& group_name, ByteString const& key)
{
    auto& groups = domain(domain_name);
    if (auto group_it = groups.find(group_name); group_it != groups.end()) {
        group_it->value.remove(key);
        sync_domain_to_disk(domain_name);
    }
}

void ConfigServerConnection::remove_group_entry(ByteString const& domain_name, ByteString const& group_name)
{
    domain(domain_name).remove(group_name);
    sync_domain_to_disk(domain_name);
}

void ConfigServerConnection::add_group_entry(ByteString const& domain_name, ByteString const& group_name)
{
    domain(domain_name).ensure(group_name);
    sync_domain_to_disk(domain_name);
}

}
