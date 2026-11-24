/*

    Sartorial Programming Interface (SPI) runtime libraries
    Copyright (C) 2012-2023 Sartorial Programming Ltd.

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public
    License along with this library; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301
    USA

*/
#include "CommonRuntime.hpp"

#include "Service.hpp"
#include "ObjectTextStreamer.hpp"
#ifndef SPI_STATIC
#include "ObjectCompressedTextStreamer.hpp"
#endif
#include "ObjectJSONStreamer.hpp"
#include "ObjectBinaryStreamer.hpp"
#include "Function.hpp"
#include "EnumHelper.hpp"
#include "ValueToObject.hpp"
#include "IObjectMap.hpp"
#include "RuntimeError.hpp"
#include "InputValues.hpp"
#include "StringUtil.hpp"
#include "Session.hpp"

#ifndef SPI_STATIC
#include "ObjectURL.hpp"
#endif

#include <spi_util/Utils.hpp>

#undef SPI_UTIL_CLOCK_EVENTS
#include <spi_util/ClockUtil.hpp>
#include <spi_util/FileUtil.hpp>

#include <time.h>

#include <atomic>

SPI_BEGIN_NAMESPACE

namespace {
    // Nesting depth of logged calls, per thread: calls on different threads
    // nest independently.
    thread_local int g_log_level = 0;

    // Counts start_logging calls. A call that is running when logging stops
    // skips its DecrementLogLevel (the generated code tests the logging flag
    // again at the end), and stop_logging can only reset the level of its own
    // thread. So each thread remembers the logging session its level belongs
    // to, and starts again from 0 in a new session.
    std::atomic<unsigned> g_log_session{0};
    thread_local unsigned g_log_level_session = 0;

    // Ids of logged calls (see CommonRuntime.hpp). The call of this thread
    // whose begin record has been written and whose end record has not, with
    // the logging session it belongs to: an end record is only written for
    // a begin record in the same log.
    std::atomic<int> g_last_call_id{0};
    std::atomic<int> g_last_thread_number{0};
    thread_local int g_thread_number = 0;
    thread_local int g_open_call_id = 0;
    thread_local unsigned g_open_call_session = 0;

    int ThreadNumber()
    {
        if (g_thread_number == 0)
            g_thread_number = ++g_last_thread_number;
        return g_thread_number;
    }

    MapSP CallRecord(int callId)
    {
        MapSP record(new Map(""));
        record->SetValue("call_id", callId);
        record->SetValue("thread_id", ThreadNumber());
        return record;
    }

    // The record that ends this thread's open call; a plain map (the format
    // without ids) when there is none, e.g. for log_error outside a call.
    MapSP EndRecord()
    {
        int callId = g_open_call_id;
        bool open = callId != 0 &&
            g_open_call_session == g_log_session.load(std::memory_order_relaxed);
        g_open_call_id = 0;
        return open ? CallRecord(callId) : MapSP(new Map(""));
    }
}

int IncrementLogLevel()
{
    unsigned session = g_log_session.load(std::memory_order_relaxed);
    if (g_log_level_session != session)
    {
        g_log_level_session = session;
        g_log_level = 0;
    }
    // POST-INCREMENT to return previous value
    return g_log_level++;
}

void DecrementLogLevel()
{
    if (g_log_level > 0)
        --g_log_level;
    else
        g_log_level = 0;
}

CommonRuntime::CommonRuntime()
    :
    use_read_cache(false)
{
    // construction common to all services
    //
    // the order of registration is important since the first streamer
    // registered is the default when you stream an object without giving
    // the format string
    ObjectTextStreamer::Register();
    ObjectJSONStreamer::Register();
#ifndef SPI_STATIC
    ObjectCompressedTextStreamer::Register();
#endif
    ObjectBinaryStreamer::Register();
    // ShortText is registered last since it doesn't have a recognizer
    ObjectShortTextStreamer::Register();
}

CommonRuntime::~CommonRuntime()
{
    if (is_logging())
        stop_logging();
}

CommonRuntimeSP CommonRuntime::Make()
{
    // the danger of this approach is that crt once created
    // is never deleted until all the services have themselves
    // been deleted, but on the other hand it doesn't point to
    // any persistent memory within the services
    //
    // there is a case for using a pointer to static instead of
    // shared pointer
    //
    // a function-local static is initialised once even when several threads
    // make the first call at the same time
    static const CommonRuntimeSP crt(new CommonRuntime());

    return crt;
}

std::vector<std::string> CommonRuntime::GetContextNames()
{
    return Make()->get_client_names();
}

void CommonRuntime::AddContext(const char* contextName)
{
    return Make()->add_client(contextName);
}

bool CommonRuntime::HasContext(const char* contextName)
{
    return Make()->has_client(contextName);
}

ObjectConstSP CommonRuntime::object_from_read_cache(
    const std::string & filename,
    double timestamp)
{
    ObjectConstSP stale; // destroyed after the lock is released
    std::lock_guard<std::mutex> guard(m_lock);
    ReadCache::iterator iter = m_readCache.find(filename);

    if (iter != m_readCache.end())
    {
        if (timestamp == iter->second.second)
            return iter->second.first;
        stale = iter->second.first;
        m_readCache.erase(iter);
    }

    return ObjectConstSP();
}

void CommonRuntime::object_to_read_cache(
    const ObjectConstSP & obj,
    const std::string & filename,
    double timestamp)
{
    ReadCacheEntry previous; // destroyed after the lock is released
    std::lock_guard<std::mutex> guard(m_lock);
    ReadCacheEntry& entry = m_readCache[filename];
    previous = entry;
    entry = ReadCacheEntry(obj, timestamp);
    // might we do something if the cache gets too big?
}

void CommonRuntime::clear_read_cache()
{
    ReadCache cleared; // destroyed after the lock is released
    std::lock_guard<std::mutex> guard(m_lock);
    cleared.swap(m_readCache);
}

bool CommonRuntime::is_minimal_logging() const
{
    std::lock_guard<std::recursive_mutex> guard(m_logLock);
    return !!(m_logger.streamer);
}

bool CommonRuntime::is_logging() const
{
    std::lock_guard<std::recursive_mutex> guard(m_logLock);
    return m_logger.streamer && !m_logger.minimal;
}

void CommonRuntime::start_logging(
    const char* filename,
    const char* options,
    bool minimal)
{
    // we will always use maximum accuracy unless otherwise specified
    //
    // one use case for specifying something else is when you have a log file
    // that you want to replay with two versions of the software and want to
    // avoid the noise of object references which can mess up the comparison
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    stop_logging();
    ++g_log_session; // levels left over from the previous session are reset

    m_logStream.open(filename);
    m_logStream << "# Logging starts: " << spi_util::Timestamp() << std::endl;
    bool hasOptions = options && *options;
    m_logger.streamer = ObjectTextStreamer::Make(ServiceConstSP(), hasOptions ? options : "ACC");
    m_logger.minimal = minimal;
    std::lock_guard<std::mutex> guard(m_lock);
    for (std::list<Service*>::const_iterator iter = m_allServices.begin();
        iter != m_allServices.end(); ++iter)
    {
        Service* svc = *iter;
        svc->set_logging(!minimal);
        const std::string& serviceNamespace = svc->get_namespace();
        if (serviceNamespace.length() > 0)
        {
            m_logStream << "# Service: " << serviceNamespace
                << " " << svc->get_version() << std::endl;
        }
    }
}

void CommonRuntime::clear_logging_cache()
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (m_logger.streamer)
        m_logger.streamer->clear_cache();
}

void CommonRuntime::stop_logging()
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (m_logStream.is_open())
    {
        m_logStream << "# Logging ends: " << spi_util::Timestamp() << std::endl;
        m_logStream.close();
    }
    m_logger.minimal = false;
    m_logger.streamer.reset();
    {
        std::lock_guard<std::mutex> guard(m_lock);
        for (std::list<Service*>::const_iterator iter = m_allServices.begin();
             iter != m_allServices.end(); ++iter)
        {
            Service* svc = *iter;
            svc->set_logging(false);
        }
    }
    // per thread since the prototype: only this thread's level is reset; the
    // others return to 0 as their calls complete
    g_log_level = 0;
}

void CommonRuntime::log_inputs(const FunctionConstSP& func)
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (is_logging())
    {
        // the begin record is written before the call runs, so that a call
        // which crashes the process is still in the log
        int callId = ++g_last_call_id;
        g_open_call_id = callId;
        g_open_call_session = g_log_session.load(std::memory_order_relaxed);
        MapSP record = CallRecord(callId);
        record->SetValue("inputs", Value(ObjectConstSP(func)));
        m_logger.streamer->to_stream(m_logStream, MapConstSP(record));
        m_logStream << std::endl;
    }
}

void CommonRuntime::log_output(const Value& output)
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (is_logging())
    {
        MapSP record = EndRecord();
        record->SetValue("output", output);
        m_logger.streamer->to_stream(m_logStream, MapConstSP(record));
        m_logStream << std::endl;
    }
}

void CommonRuntime::log_outputs(const MapConstSP& outputs)
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (is_logging())
    {
        MapSP record = EndRecord();
        for (const std::string& name : outputs->FieldNames())
            record->SetValue(name, outputs->GetValue(name));
        m_logger.streamer->to_stream(m_logStream, MapConstSP(record));
        m_logStream << std::endl;
    }
}

void CommonRuntime::log_error(const std::exception& e)
{
    {
        std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
        if (is_logging())
        {
            MapSP record = EndRecord();
            record->SetValue("error", Value(e));
            m_logger.streamer->to_stream(m_logStream, MapConstSP(record));
            m_logStream << std::endl;
        }
    }
    set_last_error(e.what());
}

void CommonRuntime::log_end()
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (is_logging() && g_open_call_id != 0)
    {
        MapSP record = EndRecord();
        if (record->NumFields() > 0)
        {
            m_logger.streamer->to_stream(m_logStream, MapConstSP(record));
            m_logStream << std::endl;
        }
    }
}

void CommonRuntime::log_message(const std::string& msg)
{
    std::lock_guard<std::recursive_mutex> logGuard(m_logLock);
    if (is_minimal_logging())
    {
        m_logStream << "# " << msg << std::endl;
    }
}

void CommonRuntime::set_last_error(const std::string& error)
{
    std::lock_guard<std::mutex> guard(m_lock);
    m_lastError = error;
}

std::string CommonRuntime::get_last_error() const
{
    std::lock_guard<std::mutex> guard(m_lock);
    return m_lastError;
}

std::vector<std::string> CommonRuntime::get_service_names() const
{
    std::vector<std::string> serviceNames;

    std::lock_guard<std::mutex> guard(m_lock);
    for (std::list<Service*>::const_iterator iter = m_allServices.begin();
        iter != m_allServices.end(); ++iter)
    {
        Service* svc = *iter;
        serviceNames.push_back(svc->get_name());
    }

    return serviceNames;
}

std::vector<std::string> CommonRuntime::get_client_names() const
{
    std::lock_guard<std::mutex> guard(m_lock);
    std::vector<std::string> clientNames(m_clients.begin(), m_clients.end());

    return clientNames;
}

void CommonRuntime::add_service(Service* svc)
{
    std::lock_guard<std::mutex> guard(m_lock);
    m_allServices.push_back(svc);
    m_typeRegistry.clear();
}

void CommonRuntime::remove_service(Service* svc)
{
    clear_read_cache();
    std::lock_guard<std::mutex> guard(m_lock);
    m_allServices.remove(svc);
    m_typeRegistry.clear();
}

void CommonRuntime::add_client(const char * client)
{
    if (client)
    {
        std::lock_guard<std::mutex> guard(m_lock);
        m_clients.insert(std::string(client));
    }
}

bool CommonRuntime::has_client(const char * client) const
{
    if (!client)
        return false;

    std::lock_guard<std::mutex> guard(m_lock);
    std::set<std::string>::const_iterator iter = m_clients.find(std::string(client));
    if (iter == m_clients.end())
        return false;

    return true;
}

ObjectType* CommonRuntime::get_object_type(const std::string& className) const
{
    // first time we ask for an object type we create the typeRegistry from
    // the registered services - note that every time we change the list of
    // services we clear the type registry
    //
    // previously we looped through the services to search for the object type
    // this was inefficient since each time we couldn't find an object we
    // threw and ignored an exception - as well as having to do multiple
    // searches instead of just the one

    std::lock_guard<std::mutex> guard(m_lock);
    if (m_typeRegistry.size() == 0)
    {
        std::list<Service*>::const_iterator iter;
        for (iter = m_allServices.begin(); iter != m_allServices.end(); ++iter)
        {
            Service* svc = *iter;
            m_typeRegistry.import_types(svc->m_typeRegistry);
        }
    }

    return m_typeRegistry.get_type(className);
}

SPI_END_NAMESPACE

