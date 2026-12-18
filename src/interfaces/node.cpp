// Copyright (c) 2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <interfaces/node.h>

#include <addrdb.h>
#include <amount.h>
#include <blockfilemanager.h>
#include <blockindex.h>
#include <chainstatemanager.h>
#include <consensussettings.h>
#include <federationparams.h>
#include <init.h>
#include <nodeargsmanager.h>
#include <interfaces/handler.h>
#include <interfaces/wallet.h>
#include <net.h>
#include <connman.h>
#include <netnode.h>
#include <net_processing.h>
#include <nodecontext.h>
#include <nodeshutdownrequestmanager.h>
#include <netaddress.h>
#include <netbase.h>
#include <notificationhub.h>
#include <policy/feerate.h>
#include <policy/fees.h>
#include <policy/policy.h>
#include <primitives/block.h>
#include <rpc/jsonrpcrequest.h>
#include <rpc/rpctable.h>
#include <rpc/rpctimerinterface.h>
#include <scheduler.h>
#include <shutdownstatus.h>
#include <sync.h>
#include <txmempool.h>
#include <ui_interface.h>
#include <util.h>
#include <validation.h>
#include <walletmanagerinterface.h>

#include <tapyrus-config.h>
#if ENABLE_WALLET
#include <wallet/fees.h>
#include <wallet/wallet.h>
#define CHECK_WALLET(x) x
#else
#define CHECK_WALLET(x) throw std::logic_error("Wallet function called in non-wallet build.")
#endif

#include <atomic>
#include <stdexcept>
#include <univalue.h>

namespace interfaces {
namespace {

//! Tells a callback each shutdown cause, as the node's components are told, until it is disconnected.
class ShutdownRequestedHandler : public Handler, public ShutdownListener
{
public:
    ShutdownRequestedHandler(NodeShutdownRequestManager& requests, Node::ShutdownRequestedFn fn)
        : m_requests(requests), m_fn(std::move(fn))
    {
        m_requests.Subscribe(*this);
    }
    ~ShutdownRequestedHandler() override { disconnect(); }

    void disconnect() override
    {
        if (m_connected) {
            m_requests.Unsubscribe(*this);
            m_connected = false;
        }
    }
    void OnShutdownRequested(const ShutdownCause& cause) override { m_fn(cause); }

private:
    NodeShutdownRequestManager& m_requests;
    const Node::ShutdownRequestedFn m_fn;
    bool m_connected{true};
};

class NodeImpl : public Node
{
public:
    NodeImpl(NodeContext& context, NodeArgsManager& args) : m_context(context), m_args(args) {}

    bool parseParameters(int argc, const char* const argv[], std::string& error) override
    {
        return m_args.ParseParameters(argc, argv, error);
    }
    bool loadConfiguration(std::string& error) override { return LoadConfiguration(m_args, error); }
    std::string getArg(const std::string& arg, const std::string& default_value) override { return m_args.GetArg(arg, default_value); }
    bool getBoolArg(const std::string& arg, bool default_value) override { return m_args.GetBoolArg(arg, default_value); }
    int64_t getIntArg(const std::string& arg, int64_t default_value) override { return m_args.GetArg(arg, default_value); }
    std::string getHelpMessage() override { return m_args.GetHelpMessage(); }
    bool softSetArg(const std::string& arg, const std::string& value) override { return m_args.SoftSetArg(arg, value); }
    bool softSetBoolArg(const std::string& arg, bool value) override { return m_args.SoftSetBoolArg(arg, value); }
    std::string getNetwork() override { return FederationParams().NetworkIDString(); }
    void initLogging() override { InitLogging(m_args); }
    void initParameterInteraction() override { m_args.InterpretParameters(); }
    std::string getWarnings(const std::string& type) override
    {
        return m_context.notifications.GetWarnings(type);
    }
    uint32_t getLogCategories() override { return LogInstance().GetCategoryMask(); }
    // Phases 1 and 2 on the GUI thread, once its main() has read the parameters; there is no -daemon.
    bool baseInitialize() override
    {
        // Phase 1 runs here rather than first, so its errors show in the window the GUI has opened by now.
        if (!CheckProcess()) return false;
        if (!CheckBeforeStart(m_context, m_args, m_genesis_block)) return false;
        return TakeOverDataDirectory(m_context, m_args);
    }
    // Phase 3 on the core thread, which is also the thread the node's shutdown requests are handled on.
    bool appInitMain() override
    {
        m_context.node_shutdown.SetMainThread();
        return AppInitComponents(m_context, m_args, m_genesis_block);
    }
    void appShutdown() override
    {
        Interrupt(m_context);
        Shutdown(m_context);
    }
    void RequestShutdown() override { m_context.notifications.ReportShutdownRequested(); }
    bool IsShutdownRequested() override { return m_context.shutdown_status.IsShutdownRequested(); }
    void ProcessShutdownRequests() override { m_context.node_shutdown.Process(); }
    void mapPort(bool use_upnp) override
    {
        if (m_context.connman) m_context.connman->MapPort(use_upnp);
    }
    bool getProxy(Network net, proxyType& proxy_info) override { return GetProxy(net, proxy_info); }
    size_t getNodeCount(CConnman::NumConnections flags) override
    {
        return m_context.connman ? m_context.connman->GetNodeCount(flags) : 0;
    }
    bool getNodesStats(NodesStats& stats) override
    {
        stats.clear();

        if (m_context.connman && m_context.peerman) {
            std::vector<CNodeStats> stats_temp;
            m_context.connman->GetNodeStats(stats_temp);

            stats.reserve(stats_temp.size());
            for (auto& node_stats_temp : stats_temp) {
                stats.emplace_back(std::move(node_stats_temp), false, CNodeStateStats());
            }

            // Try to retrieve the CNodeStateStats for each node.
            TRY_LOCK(::cs_main, lockMain);
            if (lockMain) {
                for (auto& node_stats : stats) {
                    std::get<1>(node_stats) =
                        m_context.peerman->GetNodeStateStats(std::get<0>(node_stats).nodeid, std::get<2>(node_stats));
                }
            }
            return true;
        }
        return false;
    }
    bool getBanned(banmap_t& banmap) override
    {
        if (m_context.connman) {
            m_context.connman->GetBanned(banmap);
            return true;
        }
        return false;
    }
    bool ban(const CNetAddr& net_addr, BanReason reason, int64_t ban_time_offset) override
    {
        if (m_context.connman) {
            m_context.connman->Ban(net_addr, reason, ban_time_offset);
            return true;
        }
        return false;
    }
    bool unban(const CSubNet& ip) override
    {
        if (m_context.connman) {
            m_context.connman->Unban(ip);
            return true;
        }
        return false;
    }
    bool disconnect(NodeId id) override
    {
        if (m_context.connman) {
            return m_context.connman->DisconnectNode(id);
        }
        return false;
    }
    int64_t getTotalBytesRecv() override { return m_context.connman ? m_context.connman->GetTotalBytesRecv() : 0; }
    int64_t getTotalBytesSent() override { return m_context.connman ? m_context.connman->GetTotalBytesSent() : 0; }
    size_t getMempoolSize() override { LOCK(m_context.mempool->cs); return m_context.mempool->size(); }
    size_t getMempoolDynamicUsage() override { return m_context.mempool->DynamicMemoryUsage(); }
    bool getHeaderTip(int& height, int64_t& block_time) override
    {
        LOCK(::cs_main);
        if (m_context.chainman->BestHeader()) {
            height = m_context.chainman->BestHeader()->nHeight;
            block_time = m_context.chainman->BestHeader()->GetBlockTime();
            return true;
        }
        return false;
    }
    int getNumBlocks() override
    {
        LOCK(::cs_main);
        return m_context.chainman->ActiveChain().Height();
    }
    int64_t getLastBlockTime() override
    {
        LOCK(::cs_main);
        if (m_context.chainman->ActiveChain().Tip()) {
            return m_context.chainman->ActiveChain().Tip()->GetBlockTime();
        }
        return m_context.chainman->Settings().GenesisBlock().GetBlockTime(); // Genesis block's time of current network
    }
    double getVerificationProgress() override
    {
        return m_context.chainman->GuessTipProgress();
    }
    bool isInitialBlockDownload() override { return m_context.chainman->ActiveChainstate().IsInitialBlockDownload(); }
    bool getReindex() override { return m_context.chainman->IsReindexing(); }
    bool getImporting() override { return m_context.chainman->GetBlockFileManager().IsImporting(); }
    void setNetworkActive(bool active) override
    {
        if (m_context.connman) {
            m_context.connman->SetNetworkActive(active);
        }
    }
    bool getNetworkActive() override { return m_context.connman && m_context.connman->GetNetworkActive(); }
    CFeeRate estimateSmartFee(int num_blocks, bool conservative, int* returned_target = nullptr) override
    {
        FeeCalculation fee_calc;
        CFeeRate result = m_context.fee_estimator->estimateSmartFee(num_blocks, &fee_calc, conservative);
        if (returned_target) {
            *returned_target = fee_calc.returnedTarget;
        }
        return result;
    }
    CFeeRate getDustRelayFee() override { return m_context.policy->dustRelayFee; }
    int64_t getExpectedBlockTime() override { return CFederationParams::EXPECTED_BLOCK_TIME; }
    CAmount getMaxTxFee() override { return m_context.policy->maxTxFee; }
    UniValue executeRpc(const std::string& command, const UniValue& params, const std::string& uri) override
    {
        JSONRPCRequest req(m_context);
        req.params = params;
        req.strMethod = command;
        req.URI = uri;
        return ::tableRPC.execute(req);
    }
    std::vector<std::string> listRpcCommands() override { return ::tableRPC.listCommands(); }
    void rpcSetTimerInterfaceIfUnset(RPCTimerInterface* iface) override { RPCSetTimerInterfaceIfUnset(iface); }
    void rpcUnsetTimerInterface(RPCTimerInterface* iface) override { RPCUnsetTimerInterface(iface); }
    bool getUnspentOutput(const COutPoint& output, Coin& coin) override
    {
        LOCK(::cs_main);
        Chainstate& chainstate = m_context.chainman->ActiveChainstate();
        LOCK(chainstate.m_cs_utxo);
        return chainstate.CoinsTip().GetCoin(output, coin);
    }
    std::vector<std::unique_ptr<Wallet>> getWallets() override
    {
#if ENABLE_WALLET
        std::vector<std::unique_ptr<Wallet>> wallets;
        if (!m_context.wallet) return wallets;
        for (const std::shared_ptr<CWallet>& wallet : m_context.wallet->GetWallets()) {
            wallets.emplace_back(MakeWallet(wallet));
        }
        return wallets;
#else
        throw std::logic_error("Node::getWallets() called in non-wallet build.");
#endif
    }
    std::unique_ptr<Handler> handleInitMessage(InitMessageFn fn) override
    {
        return MakeHandler(::uiInterface.InitMessage.connect(fn));
    }
    std::unique_ptr<Handler> handleMessageBox(MessageBoxFn fn) override
    {
        return MakeHandler(::uiInterface.ThreadSafeMessageBox.connect(fn));
    }
    std::unique_ptr<Handler> handleQuestion(QuestionFn fn) override
    {
        return MakeHandler(::uiInterface.ThreadSafeQuestion.connect(fn));
    }
    std::unique_ptr<Handler> handleShowProgress(ShowProgressFn fn) override
    {
        return MakeHandler(::uiInterface.ShowProgress.connect(fn));
    }
    std::unique_ptr<Handler> handleShutdownRequested(ShutdownRequestedFn fn) override
    {
        return MakeUnique<ShutdownRequestedHandler>(m_context.node_shutdown, std::move(fn));
    }
    std::unique_ptr<Handler> handleLoadWallet(LoadWalletFn fn) override
    {
        CHECK_WALLET(
            return MakeHandler(::uiInterface.LoadWallet.connect([fn](std::shared_ptr<CWallet> wallet) { fn(MakeWallet(wallet)); })));
    }
    std::unique_ptr<Handler> handleNotifyNumConnectionsChanged(NotifyNumConnectionsChangedFn fn) override
    {
        return MakeHandler(::uiInterface.NotifyNumConnectionsChanged.connect(fn));
    }
    std::unique_ptr<Handler> handleNotifyNetworkActiveChanged(NotifyNetworkActiveChangedFn fn) override
    {
        return MakeHandler(::uiInterface.NotifyNetworkActiveChanged.connect(fn));
    }
    std::unique_ptr<Handler> handleNotifyAlertChanged(NotifyAlertChangedFn fn) override
    {
        return MakeHandler(::uiInterface.NotifyAlertChanged.connect(fn));
    }
    std::unique_ptr<Handler> handleBannedListChanged(BannedListChangedFn fn) override
    {
        return MakeHandler(::uiInterface.BannedListChanged.connect(fn));
    }
    std::unique_ptr<Handler> handleNotifyBlockTip(NotifyBlockTipFn fn) override
    {
        return MakeHandler(::uiInterface.NotifyBlockTip.connect([fn](bool initial_download, const CBlockIndex* block, double verification_progress) {
            fn(initial_download, block->nHeight, block->GetBlockTime(), verification_progress);
        }));
    }
    std::unique_ptr<Handler> handleNotifyHeaderTip(NotifyHeaderTipFn fn) override
    {
        return MakeHandler(
            ::uiInterface.NotifyHeaderTip.connect([fn](bool initial_download, const CBlockIndex* block, double verification_progress) {
                fn(initial_download, block->nHeight, block->GetBlockTime(), verification_progress);
            }));
    }

private:
    NodeContext& m_context;
    NodeArgsManager& m_args;
    //! Read in baseInitialize(), built into the chain in appInitMain().
    std::vector<unsigned char> m_genesis_block;
};

} // namespace

std::unique_ptr<Node> MakeNode(NodeContext& context, NodeArgsManager& args) { return MakeUnique<NodeImpl>(context, args); }

} // namespace interfaces
