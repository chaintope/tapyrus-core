// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_SHUTDOWNLISTENER_H
#define TAPYRUS_SHUTDOWNLISTENER_H

#include <notificationsinterface.h>

#include <optional>

/** Why the node shuts down. */
struct ShutdownCause {
    enum class Kind {
        //! The user or operator asked: RPC stop, the GUI, a signal, or a start-up option.
        USER_REQUEST,
        //! The chain reached -stopatheight.
        STOP_HEIGHT,
        //! A component hit an error it cannot continue after.
        FATAL_ERROR,
    };
    Kind kind{Kind::USER_REQUEST};
    //! Set for FATAL_ERROR.
    std::optional<FatalErrorReason> fatal_error;

    bool operator==(const ShutdownCause& other) const { return kind == other.kind && fatal_error == other.fatal_error; }
};

/**
 * A component NodeShutdownRequestManager tells, on the main thread, when the
 * node shuts down. It only stops taking work and wakes its own waits; its
 * threads then finish, and the main thread waits for them.
 */
class ShutdownListener
{
public:
    virtual ~ShutdownListener() = default;
    //! Must not block; may be called more than once, but only with causes that differ.
    virtual void OnShutdownRequested(const ShutdownCause& cause) = 0;
};

#endif // TAPYRUS_SHUTDOWNLISTENER_H
