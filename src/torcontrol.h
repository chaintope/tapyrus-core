// Copyright (c) 2015-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

/**
 * Functionality for communicating with Tor.
 */
#ifndef BITCOIN_TORCONTROL_H
#define BITCOIN_TORCONTROL_H

#include <netaddress.h>
#include <scheduler.h>
#include <tinyformat.h>

#include <cstdint>
#include <string>
#include <thread>

extern const std::string DEFAULT_TOR_CONTROL;
static const bool DEFAULT_LISTEN_ONION = true;

//! Asks Tor for a new v3 onion service key; Tor 0.4.6 and later reject the old RSA1024 (v2) type.
inline constexpr const char* TOR_NEW_ONION_KEY = "NEW:ED25519-V3";

/**
 * The ADD_ONION request for the onion service this node creates: Tor forwards connections on
 * virtual_port of the onion service to target. An empty private_key requests a new key.
 */
inline const auto BuildTorAddOnionCommand = [](const std::string& private_key, uint16_t virtual_port, const CService& target) -> std::string {
    return strprintf("ADD_ONION %s Port=%u,%s", private_key.empty() ? TOR_NEW_ONION_KEY : private_key, virtual_port, target.ToStringIPPort());
};

/** How this node reaches Tor and what it asks for; CConnman reads it once at start-up. */
struct TorControlOptions {
    //! -torcontrol: Tor's control port.
    std::string control{DEFAULT_TOR_CONTROL};
    //! -torpassword: authenticate with HASHEDPASSWORD when set.
    std::string password;
    //! -onion was given, so the onion proxy Tor offers is not used.
    bool onion_proxy_given{false};
    //! Local address Tor forwards the onion service's connections to.
    CService service_target;
};

struct event_base;

/** The Tor control connection, on its own thread, that sets up this node's onion service. CConnman owns it. */
class TorControl
{
public:
    //! options must outlive it; CConnman keeps them in its own options.
    explicit TorControl(const TorControlOptions& options) : m_options(options) {}
    ~TorControl();
    TorControl(const TorControl&) = delete;
    TorControl& operator=(const TorControl&) = delete;

    void Start();
    //! Breaks the thread's event loop; safe before the loop has started.
    void Interrupt();
    void Stop();

private:
    const TorControlOptions& m_options;
    struct event_base* m_base{nullptr};
    std::thread m_thread;
};

#endif /* BITCOIN_TORCONTROL_H */
