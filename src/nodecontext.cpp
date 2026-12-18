// Copyright (c) 2019 The Bitcoin Core developers
// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <nodecontext.h>

#include <cachesettings.h>
#include <chainstatemanager.h>
#include <connman.h>
#include <net_processing.h>
#include <notificationhub.h>
#include <policy/fees.h>
#include <policy/mempoolfeelistener.h>
#include <policy/policysettings.h>
#include <chainservicesmanager.h>
#include <httpservermanager.h>
#include <signalsmanager.h>
#if ENABLE_ZMQ
#include <zmq/zmqnotificationinterface.h>
#endif
#include <txmempool.h>
#include <walletmanagerinterface.h>

NodeContext::NodeContext()
{
    // From the start, so a request made before init gets far still stops the node.
    notifications.SetShutdownRequests(&node_shutdown);
}

NodeContext::~NodeContext()
{
    if (g_policy_settings == policy.get()) g_policy_settings = nullptr;
}

TxIndex* NodeContext::GetTxIndex() const
{
    return chain_services ? chain_services->GetTxIndex() : nullptr;
}
