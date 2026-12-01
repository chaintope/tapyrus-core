// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <httpservermanager.h>

#include <rpc/server.h>

HTTPServerManager::HTTPServerManager(const OptionsBuilder& builder, NodeContext& node)
    : m_options(builder.BuildHTTPServerOptions()), m_node(node) {}

HTTPServerManager::~HTTPServerManager()
{
    Interrupt();
    Stop();
}

bool HTTPServerManager::Start()
{
    if (!InitHTTPServer(m_options.http)) return false;
    StartRPC();
    if (!StartHTTPRPC(m_node, m_options.http_rpc)) return false;
    if (m_options.rest && !StartREST(m_node)) return false;
    StartHTTPServer(m_options.http);
    return true;
}

void HTTPServerManager::Interrupt()
{
    InterruptHTTPServer();
    InterruptHTTPRPC();
    InterruptRPC();
    InterruptREST();
}

void HTTPServerManager::Stop()
{
    StopHTTPRPC();
    StopREST();
    StopRPC();
    StopHTTPServer();
}
