// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_HTTPSERVERMANAGER_H
#define TAPYRUS_HTTPSERVERMANAGER_H

#include <httprpc.h>
#include <httpserver.h>

struct NodeContext;

/**
 * The HTTP server and what it serves: the RPC server, HTTP RPC and REST.
 * NodeContext owns it last, as its requests read every other component.
 */
class HTTPServerManager
{
public:
    //! Default for -rest.
    static constexpr bool DEFAULT_REST_ENABLE{false};

    struct Options {
        //! -rest.
        bool rest{DEFAULT_REST_ENABLE};
        HTTPServerOptions http;
        HTTPRPCOptions http_rpc;
    };

    /** Builds the options from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
    class OptionsBuilder
    {
    public:
        //! @throws OptionsError for an invalid -rpcallowip or -rpcport, or the unsupported -rpcssl.
        virtual Options BuildHTTPServerOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    //! Every request runs against node. @throws OptionsError for an invalid option.
    HTTPServerManager(const OptionsBuilder& builder, NodeContext& node);
    //! Interrupts and stops whatever Start() started, also after a partial or failed Start().
    ~HTTPServerManager();
    HTTPServerManager(const HTTPServerManager&) = delete;
    HTTPServerManager& operator=(const HTTPServerManager&) = delete;

    //! Binds the server and starts its worker threads; false if any part fails to start.
    bool Start();
    //! Stops accepting requests and ends long polls; may be called more than once.
    void Interrupt();
    //! Waits for the requests in progress and the worker threads, then releases the server; may be called more than once.
    void Stop();

private:
    const Options m_options;
    NodeContext& m_node;
};

#endif // TAPYRUS_HTTPSERVERMANAGER_H
