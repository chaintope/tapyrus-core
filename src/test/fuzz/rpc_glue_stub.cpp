// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Fuzz-only placeholder definitions -- see add_pstt_fuzz_target_with_rpc_glue()
// in src/test/CMakeLists.txt for why these exist. ParsePsttInputEntries
// (one of the functions these fuzz harnesses actually call, and called by
// rpc/pstt.cpp's decodepstt neighbour createpstt) lives in
// rpc/rawtransaction.cpp next to sendrawtransaction/gettxoutproof/
// createrawtransaction/signrawtransaction and friends; a static archive is
// pulled in per translation unit, so the whole file comes along once it is
// referenced. Tracing the undefined-symbol chain (see the
// comment in src/test/CMakeLists.txt) showed exactly one chokepoint keeping
// that dead code from needing the entire node: rawtransaction.cpp's
// deprecated signrawtransaction alias references three functions defined in
// wallet/rpcwallet.cpp, and pulling that one translation unit in turn drags
// in CWallet's entire API, mining.cpp (for its own generate handler) and
// httpserver.cpp (for URL decoding) -- none of it reachable from
// ParsePsttInputEntries/decodepstt, none of it ever executed by these
// harnesses. Defining the three functions here breaks that chain without
// needing tapyrus_wallet, tapyrus_zmq, or their init-time glue at all.
// sendrawtransaction's g_wallet_init_interface is a second route into
// wallet/init.cpp, whose RPC registration pulls rpcwallet.cpp in too, so it
// is defined here as well.

#include <httpservermanager.h>
#include <univalue.h>
#include <wallet/rpcwallet.h>
#include <walletinitinterface.h>
#include <zmq/zmqnotificationinterface.h>

#include <stdexcept>

std::shared_ptr<CWallet> GetWalletForJSONRPCRequest(const JSONRPCRequest&) { return nullptr; }
std::string HelpRequiringPassphrase(CWallet*) { return std::string(); }
UniValue signrawtransactionwithwallet(const JSONRPCRequest&)
{
    throw std::runtime_error("unreachable: fuzz-only stub, never invoked by the harness");
}

//! NodeContext's destructor deletes the HTTP server manager, whose real definition is in tapyrus_rpc, which
//! these harnesses do not link. None creates one, so nothing has to stop.
HTTPServerManager::~HTTPServerManager() = default;

//! Likewise for the ZMQ interface, whose definition is in tapyrus_zmq; none creates one.
CZMQNotificationInterface::~CZMQNotificationInterface() = default;

//! Does nothing: the harnesses never start a node or load a wallet.
class FuzzWalletInit : public WalletInitInterface
{
public:
    void AddWalletOptions(ArgsManager&) const override {}
    void SetOptions(const WalletOptions&) const override {}
    const WalletOptions& GetOptions() const override { return m_options; }
    void RegisterRPC(CRPCTable&) const override {}
    bool Verify() const override { return true; }
    void SetChainInterface(interfaces::Chain*) const override {}
    interfaces::Chain* GetChainInterface() const override { return nullptr; }
    WalletEvents* GetWalletEvents() const override { return nullptr; }
    void SyncWalletEvents() const override {}
    bool Open() const override { return true; }
    void Start() const override {}
    void Flush() const override {}
    void Stop() const override {}
    void Close() const override {}

private:
    const WalletOptions m_options;
};

const WalletInitInterface& g_wallet_init_interface = FuzzWalletInit();
