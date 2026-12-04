// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_MAPPORT_H
#define TAPYRUS_MAPPORT_H

#include <threadinterrupt.h>

#include <thread>

/** Maps the P2P port on the router with UPnP, on its own thread, renewing it until stopped; CConnman owns it. */
class PortMapper
{
public:
    PortMapper() = default;
    ~PortMapper();
    PortMapper(const PortMapper&) = delete;
    PortMapper& operator=(const PortMapper&) = delete;

    //! Does nothing if the thread is running, or in a build without UPnP.
    void Start();
    void Interrupt();
    //! Waits for the thread, which removes the mapping, and readies it to start again.
    void Stop();

private:
    void ThreadMapPort();

    CThreadInterrupt m_interrupt;
    std::thread m_thread;
};

#endif // TAPYRUS_MAPPORT_H
