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
#ifndef SPI_UTIL_INIT_CURL_HPP
#define SPI_UTIL_INIT_CURL_HPP

#include "../Namespace.hpp"

#include <curl/curl.h>

#include <shared_mutex>

SPI_UTIL_NAMESPACE

void InitializeCURL();
void errorHandler(CURLcode status);
// waits until no CurlUse is active on any thread
void ShutdownCURL();

// Held for as long as a thread uses CURL: initialises CURL if needed, and
// keeps ShutdownCURL (curl_global_cleanup) from running meanwhile.
class CurlUse
{
public:
    CurlUse();

private:
    std::shared_lock<std::shared_mutex> m_lock;
};

SPI_UTIL_END_NAMESPACE

#endif

