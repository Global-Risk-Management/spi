/*

    Sartorial Programming Interface (SPI) runtime libraries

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

#include "CurlUtil.hpp"

#include "MutexLock.hpp"
#include "RuntimeError.hpp"

#undef SPI_UTIL_CLOCK_EVENTS
#include "ClockUtil.hpp"

#include <sstream>

#include <curl/curl.h>

#include <spi_boost/shared_ptr.hpp>

#define BEGIN_ANONYMOUS_NAMESPACE namespace {
#define END_ANONYMOUS_NAMESPACE }

SPI_UTIL_NAMESPACE

BEGIN_ANONYMOUS_NAMESPACE

// designed to manage global initialisation and tidy-up of the CURL library
struct GlobalInit
{
    GlobalInit()
    {
        errorHandler(curl_global_init(CURL_GLOBAL_ALL));
    }

    ~GlobalInit()
    {
        curl_global_cleanup();
    }

private:
    GlobalInit(const GlobalInit&);
    GlobalInit& operator=(const GlobalInit&);
};

spi_boost::shared_ptr<GlobalInit> GlobalInitialisation;

// Guards GlobalInitialisation. Shared while CURL is in use (CurlUse),
// exclusive to initialise or shut down. Previously InitializeCURL and
// ShutdownCURL each had their own function-local lock, so they did not
// exclude each other, and ShutdownCURL (called before every UDP upload)
// could run while another thread was reading a URL.
std::shared_mutex g_curlLock;

END_ANONYMOUS_NAMESPACE

void InitializeCURL()
{
    std::unique_lock<std::shared_mutex> lock(g_curlLock);

    if (!GlobalInitialisation)
        GlobalInitialisation.reset(new GlobalInit());
}

CurlUse::CurlUse()
{
    for (;;)
    {
        std::shared_lock<std::shared_mutex> shared(g_curlLock);
        if (GlobalInitialisation)
        {
            m_lock = std::move(shared);
            return;
        }
        shared.unlock();
        InitializeCURL();
    }
}

void errorHandler(CURLcode status)
{
    if (status != CURLE_OK)
    {
        throw RuntimeError("CURL error: %d: %s",
            (int)status,
            curl_easy_strerror(status));
    }
}

void ShutdownCURL()
{
    std::unique_lock<std::shared_mutex> lock(g_curlLock);

    if (GlobalInitialisation)
        GlobalInitialisation.reset();
}

SPI_UTIL_END_NAMESPACE

