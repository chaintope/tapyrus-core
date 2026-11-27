// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2018-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <tapyrus-config.h>

#include <init.h>

#include <addrman.h>
#include <amount.h>
#include <nodeargsmanager.h>
#include <blockfilemanager.h>
#include <blockindex.h>
#include <cachesettings.h>
#include <diskblockpos.h>
#include <chainparams.h>
#include <chainstatemanager.h>
#include <debuglogfile.h>
#include <checkpoints.h>
#include <consensusconstants.h>
#include <consensussettings.h>
#include <federationparams.h>
#include <eccverifyhandle.h>
#include <genesisfile.h>
#include <consensus/validation.h>
#include <fs.h>
#include <httpserver.h>
#include <httprpc.h>
#include <key.h>
#include <notificationhub.h>
#include <validation.h>
#include <miner.h>
#include <netbase.h>
#include <net.h>
#include <connman.h>
#include <localaddress.h>
#include <mapport.h>
#include <net_processing.h>
#include <nodecontext.h>
#include <policy/feerate.h>
#include <policy/fees.h>
#include <policy/mempoolfeelistener.h>
#include <policy/policy.h>
#include <rpc/server.h>
#include <rpc/rpctable.h>
#include <rpc/register.h>
#include <rpc/blockchain.h>
#include <script/standard.h>
#include <script/sigcache.h>
#include <scheduler.h>
#include <chainservicesmanager.h>
#include <signalsmanager.h>
#include <shutdown.h>
#include <txdb.h>
#include <issuedcolorids.h>
#include <txmempool.h>
#include <torcontrol.h>
#include <ui_interface.h>
#include <util.h>
#include <validationinterface.h>
#include <walletinitinterface.h>
#include <stdexcept>
#include <stdint.h>
#include <stdio.h>
#include <tapyrusmodes.h>
#include <xfieldhistory.h>
#include <xfieldhistorymap.h>
#include <tempxfieldhistory.h>
#include <verifydb.h>
#include <file_io.h>

#ifndef WIN32
#include <signal.h>
#endif

#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/replace.hpp>
#include <boost/algorithm/string/split.hpp>
#include <boost/interprocess/sync/file_lock.hpp>

#include <thread>

#if ENABLE_ZMQ
#include <zmq/zmqnotificationinterface.h>
#include <zmq/zmqrpc.h>
#endif

bool fFeeEstimatesInitialized = false;

// Set once by InitLogging(), before the signal handlers are installed; null with -nodebuglogfile.
static DebugLogFile* g_debug_log_file = nullptr;

#if !defined(ENABLE_WALLET) || !(ENABLE_WALLET)
class DummyWalletInit : public WalletInitInterface {
public:

    void AddWalletOptions(ArgsManager& args) const override;
    void SetOptions(const WalletOptions& options) const override {}
    const WalletOptions& GetOptions() const override { static const WalletOptions options; return options; }
    void RegisterRPC(CRPCTable &) const override {}
    bool Verify() const override {return true;}
    void SetChainInterface(interfaces::Chain* chain) const override {}
    interfaces::Chain* GetChainInterface() const override {return nullptr;}
    WalletEvents* GetWalletEvents() const override {return nullptr;}
    void SyncWalletEvents() const override {}
    bool Open() const override {LogPrintf("No wallet support compiled in!\n"); return true;}
    void Start() const override {}
    void Flush() const override {}
    void Stop() const override {}
    void Close() const override {}
};

void DummyWalletInit::AddWalletOptions(ArgsManager& args) const
{
    std::vector<std::string> opts = {"-addresstype", "-changetype", "-disablewallet", "-discardfee=<amt>", "-fallbackfee=<amt>",
        "-keypool=<n>", "-mintxfee=<amt>", "-paytxfee=<amt>", "-rescan", "-salvagewallet", "-spendzeroconfchange",  "-txconfirmtarget=<n>",
        "-upgradewallet", "-wallet=<path>", "-walletbroadcast", "-walletdir=<dir>", "-walletnotify=<cmd>", "-walletrbf", "-zapwallettxes=<mode>",
        "-dblogsize=<n>", "-flushwallet", "-privdb", "-walletrejectlongchains"};
    args.AddHiddenArgs(opts);
}

const WalletInitInterface& g_wallet_init_interface = DummyWalletInit();
#endif

#ifdef WIN32
// Win32 LevelDB doesn't use filedescriptors, and the ones used for
// accessing block files don't count towards the fd_set size limit
// anyway.
#define MIN_CORE_FILEDESCRIPTORS 0
#else
#define MIN_CORE_FILEDESCRIPTORS 150
#endif


//////////////////////////////////////////////////////////////////////////////
//
// Shutdown
//

//
// Thread management and startup/shutdown:
//
// The network-processing threads are all part of a thread group
// created by AppInit() or the Qt main() function.
//
// A clean exit happens when StartShutdown() or the SIGTERM
// signal handler sets ShutdownRequested(), which makes main thread's
// WaitForShutdown() interrupts the thread group.
// And then, WaitForShutdown() makes all other on-going threads
// in the thread group join the main thread.
// Shutdown() is then called to clean up database connections, and stop other
// threads that should only be stopped after the main network-processing
// threads have exited.
//
// Shutdown for Qt is very similar, only it uses a QTimer to detect
// ShutdownRequested() getting set, and then does the normal Qt
// shutdown thing.
//

static std::unique_ptr<ECCVerifyHandle> globalVerifyHandle;

void Interrupt(NodeContext& node)
{
    InterruptHTTPServer();
    InterruptHTTPRPC();
    InterruptRPC();
    InterruptREST();
    InterruptTorControl();
    InterruptMapPort();
    if (node.connman)
        node.connman->Interrupt();
    if (node.chain_services) node.chain_services->Interrupt();
}

void Shutdown(NodeContext& node)
{
    LogPrintf("%s: In progress...\n", __func__);
    static Mutex cs_Shutdown;
    TRY_LOCK(cs_Shutdown, lockShutdown);
    if (!lockShutdown)
        return;

    /// Note: Shutdown() must be able to handle cases in which initialization failed part of the way,
    /// for example if the data directory was found to be locked.
    /// Be sure that anything that writes files or flushes caches only does this if the respective
    /// module was initialized.
    RenameThread("tapyrus-shutoff");
    if (node.mempool) node.mempool->AddTransactionsUpdated(1);

    StopHTTPRPC();
    StopREST();
    StopRPC();
    StopHTTPServer();
    g_wallet_init_interface.Flush();
    StopMapPort();

    // Because these depend on each-other, we make sure that neither can be
    // using the other before destroying them.
    if (node.peerman) node.signals->ValidationSignals().UnregisterValidationInterface(node.peerman.get());
    if (node.connman) node.connman->Stop();
    // After everything has been shut down, but before things get flushed, stop the
    // transaction index and the block import thread, then the scheduler they may wait on.
    if (node.chain_services) node.chain_services->Stop();
    if (node.signals) node.signals->Stop();

    StopTorControl();

    // After the threads that potentially access these pointers have been stopped,
    // destruct and reset all to nullptr.
    node.peerman.reset();
    // Closes the transaction index's database.
    node.chain_services.reset();
    node.connman.reset();

    if (node.mempool && node.mempool_loaded && node.policy && node.policy->persistMempool) {
        DumpMempool(*node.mempool);
    }

    if (fFeeEstimatesInitialized)
    {
        node.fee_estimator->FlushUnconfirmed();
        fs::path est_path = FederationParams().Paths().FeeEstimatesFile();
        CAutoFile est_fileout(fsbridge::fopen(est_path, "wb"), SER_DISK, CLIENT_VERSION);
        if (!est_fileout.IsNull())
            node.fee_estimator->Write(est_fileout);
        else
            LogPrintf("%s: Failed to write fee estimates to %s\n", __func__, est_path.string());
        fFeeEstimatesInitialized = false;
    }

    // FlushStateToDisk generates a ChainStateFlushed callback, which we should avoid missing
    bool fCanFlush = false;
    {
        LOCK(cs_main);
        fCanFlush = node.chainman && node.chainman->HasChainstate() && node.chainman->ActiveChainstate().CanFlushToDisk();
    }
    if (fCanFlush) {
        node.chainman->ActiveChainstate().ForceFlushStateToDisk();
    }

    // After there are no more peers/RPC left to give us new data which may generate
    // CValidationInterface callbacks, flush them...
    if (node.signals) node.signals->ValidationSignals().FlushBackgroundCallbacks();
    // Delivers the events just flushed to the wallet thread while the chainstate still exists.
    g_wallet_init_interface.Stop();

    // Any future callbacks will be dropped. This should absolutely be safe - if
    // missing a callback results in an unrecoverable situation, unclean shutdown
    // would too. The only reason to do the above flushes is to let the wallet catch
    // up with our current chain to avoid any strange pruning edge cases and make
    // next startup faster by avoiding rescan.

    // Absent when start-up failed before the manager or its chainstate was created.
    if (node.chainman) {
        LOCK(cs_main);
        ChainstateManager& chainman = *node.chainman;
        if (chainman.HasChainstate()) {
            Chainstate& chainstate = chainman.ActiveChainstate();
            if (chainstate.CanFlushToDisk()) {
                chainstate.ForceFlushStateToDisk();
            }
            chainstate.ResetCoinsViews();
        }
        chainman.IssuedColorIds() = CIssuedColorIds();
        chainman.BlockIndex().CloseDB();
        chainman.ReleaseBlockFileManager();
    }

#if ENABLE_ZMQ
    if (g_zmq_notification_interface) {
        node.signals->ValidationSignals().UnregisterValidationInterface(g_zmq_notification_interface);
        delete g_zmq_notification_interface;
        g_zmq_notification_interface = nullptr;
    }
#endif

#ifndef WIN32
    try {
        fs::remove(FederationParams().Paths().PidFile());
    } catch (const fs::filesystem_error& e) {
        LogPrintf("%s: Unable to remove pidfile: %s\n", __func__, e.what());
    }
#endif
    if (node.signals) {
        CMainSignals& signals = node.signals->ValidationSignals();
        signals.UnregisterAllValidationInterfaces();
        signals.UnregisterBackgroundSignalScheduler();
        if (node.mempool) signals.UnregisterWithMempoolSignals(*node.mempool);
    }
    node.mempool_fee_listener.reset();
    g_wallet_init_interface.Close();
    // The chain interface reads the NodeContext, which the caller destroys after this.
    g_wallet_init_interface.SetChainInterface(nullptr);
    // The chainstate refers to the node's mempool, and the manager to the
    // notifications; both outlive it.
    node.chainman.reset();
    globalVerifyHandle.reset();
    ECC_Stop();
    LogPrintf("%s: done\n", __func__);
}

/**
 * Signal handlers are very limited in what they are allowed to do.
 * The execution context the handler is invoked in is not guaranteed,
 * so we restrict handler operations to just touching variables:
 */
#ifndef WIN32
static void HandleSIGTERM(int)
{
    StartShutdown();
}

static void HandleSIGHUP(int)
{
    if (g_debug_log_file) g_debug_log_file->Reopen();
}
#else
static BOOL WINAPI consoleCtrlHandler(DWORD dwCtrlType)
{
    StartShutdown();
    Sleep(INFINITE);
    return true;
}
#endif

#ifndef WIN32
static void registerSignalHandler(int signal, void(*handler)(int))
{
    struct sigaction sa;
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(signal, &sa, nullptr);
}
#endif

static void OnRPCStarted()
{
    uiInterface.NotifyBlockTip.connect(&RPCNotifyBlockChange);
}

static void OnRPCStopped(NodeContext& node)
{
    uiInterface.NotifyBlockTip.disconnect(&RPCNotifyBlockChange);
    RPCNotifyBlockChange(false, nullptr);
    if (node.chainman) node.chainman->InterruptBestBlockWaits();
    LogPrint(BCLog::RPC, "RPC stopped.\n");
}

std::string CopyrightInfo()
{
    std::string strCopyrightHolderBitcoin = strprintf("Copyright (C) %i-%i %s", 2009, COPYRIGHT_YEAR, COPYRIGHT_HOLDERS_FINAL);
    std::string strCopyrightHolderChaintope = strprintf("Copyright (C) %i-%i %s", COPYRIGHT_YEAR, COPYRIGHT_YEAR_CHAINTOPE, COPYRIGHT_HOLDER_CHAINTOPE);

    return strCopyrightHolderBitcoin + "\n" + strCopyrightHolderChaintope + "\n";
}

std::string LicenseInfo()
{
    const std::string URL_SOURCE_CODE = "<https://github.com/chaintope/tapyrus-core>";
    const std::string URL_WEBSITE = "<https://www.chaintope.com/en/chaintope-blockchain-protocol>";

    return CopyrightInfo() +
           "\n" +
           strprintf(_("Please contribute if you find %s useful. "
                       "Visit %s for further information about the software."),
               PACKAGE_NAME, URL_WEBSITE) +
           "\n" +
           strprintf(_("The source code is available from %s."),
               URL_SOURCE_CODE) +
           "\n" +
           "\n" +
           _("This is experimental software.") + "\n" +
           strprintf(_("Distributed under the MIT software license, see the accompanying file %s or %s"), "COPYING", "<https://opensource.org/licenses/MIT>") + "\n" +
           "\n";
}

static void BlockNotifyCallback(const std::string& command, bool initialSync, const CBlockIndex *pBlockIndex)
{
    if (initialSync || !pBlockIndex)
        return;

    std::string strCmd = command;
    if (!strCmd.empty()) {
        boost::replace_all(strCmd, "%s", pBlockIndex->GetBlockHash().GetHex());
        std::thread t(runCommand, strCmd);
        t.detach(); // thread runs free
    }
}

static bool fHaveGenesis = false;
static Mutex cs_GenesisWait;
static CConditionVariable condvar_GenesisWait;

static void BlockNotifyGenesisWait(bool, const CBlockIndex *pBlockIndex, double)
{
    if (pBlockIndex != nullptr) {
        {
            WaitableLock lock_GenesisWait(cs_GenesisWait);
            fHaveGenesis = true;
        }
        condvar_GenesisWait.notify_all();
    }
}

struct CImportingNow
{
    explicit CImportingNow(BlockFileManager& block_files) : m_block_files(block_files) {
        assert(m_block_files.IsImporting() == false);
        m_block_files.SetImporting(true);
    }

    ~CImportingNow() {
        assert(m_block_files.IsImporting() == true);
        m_block_files.SetImporting(false);
    }

    BlockFileManager& m_block_files;
};


static void ThreadImport(NodeContext& node, std::vector<fs::path> vImportFiles, bool stop_after_block_import)
{
    ChainstateManager& chainman = *node.chainman;
    BlockIndexMap& blockIndex = chainman.BlockIndex();
    RenameThread("tapyrus-loadblk");
    ScheduleBatchPriority();
    CTempXFieldHistory tempXFieldHistory(chainman.XFieldHistory());

    {
    CImportingNow imp{chainman.GetBlockFileManager()};
    std::vector<XFieldAggpubkey> xFieldList;

    // -reindex
    BlockFileManager& blockFileManager = chainman.GetBlockFileManager();
    if (chainman.ShouldWipeBlockTree()) {
        // To avoid ending up in a situation without genesis block, initialize it:
        chainman.ActiveChainstate().LoadGenesisBlock();

        int nFile = 0;
        while (true) {
            CDiskBlockPos pos(nFile, 0);
            if (!fs::exists(blockFileManager.GetBlockPosFilename(pos, "blk")))
                break; // No block files left to reindex
            FILE *file = blockFileManager.OpenBlockFile(pos, true);
            if (!file)
                break; // This error is logged in OpenBlockFile
            LogPrintf("Reindexing block file blk%05u.dat...\n", (unsigned int)nFile);
            chainman.LoadExternalBlockFile(file, &pos, &tempXFieldHistory);
            nFile++;
        }
        {
            LOCK(cs_main);
            blockIndex.DB().WriteReindexing(false);
        }
        chainman.SetReindexing(false);
        LogPrintf("Reindexing finished\n");
    }

    // hardcoded $DATADIR/bootstrap.dat
    fs::path pathBootstrap = FederationParams().Paths().BootstrapFile();
    if (fs::exists(pathBootstrap)) {
        FILE *file = fsbridge::fopen(pathBootstrap, "rb");
        if (file) {
            fs::path pathBootstrapOld = FederationParams().Paths().BootstrapOldFile();
            LogPrintf("Importing bootstrap.dat...\n");
            chainman.LoadExternalBlockFile(file, nullptr, &tempXFieldHistory);
            RenameOver(pathBootstrap, pathBootstrapOld);
        } else {
            LogPrintf("Warning: Could not open bootstrap file %s\n", pathBootstrap.string());
        }
    }

    // -loadblock=
    for (const fs::path& path : vImportFiles) {
        FILE *file = fsbridge::fopen(path, "rb");
        if (file) {
            LogPrintf("Importing blocks file %s...\n", path.string());
            chainman.LoadExternalBlockFile(file, nullptr, &tempXFieldHistory);
        } else {
            LogPrintf("Warning: Could not open blocks file %s\n", path.string());
        }
    }

    // scan for better chains in the block chain database, that are not yet connected in the active best chain
    CValidationState state;
    if (!chainman.ActiveChainstate().ActivateBestChain(state, nullptr)) {
        LogPrintf("Failed to connect best block (%s)\n", FormatStateMessage(state));
        StartShutdown();
        return;
    }

    if (chainman.GetOptions().fReloadXField) {
        // Rebuild the persisted xfield list from the active chain only.
        // tempXFieldHistory was populated from all processed blocks including orphans;
        // after ActivateBestChain the chain's CXFieldHistory only contains active-chain entries.
        CXFieldHistory& xfieldHistory = chainman.XFieldHistory();
        for (const auto& type : XFIELDTYPES_INIT_LIST) {
            XFieldChangeList changes = xfieldHistory.GetListCopy(type);
            if (!changes.empty()) {
                LOCK(cs_main);
                blockIndex.DB().RewriteXField(changes);
            }
        }
    }

    if (stop_after_block_import) {
        LogPrintf("Stopping after block import\n");
        StartShutdown();
        return;
    }
    } // End scope of CImportingNow
    if (g_policy_settings->persistMempool) {
        chainman.ActiveChainstate().LoadMempool();
    }
    node.mempool_loaded = !ShutdownRequested();
}

/** Sanity checks
 *  Ensure that Bitcoin is running in a usable environment with all
 *  necessary library support.
 */
static bool InitSanityCheck(void)
{
    if(!ECC_InitSanityCheck()) {
        InitError("Elliptic curve cryptography sanity check failure. Aborting.");
        return false;
    }

    if (!Random_SanityCheck()) {
        InitError("OS cryptographic RNG sanity check failure. Aborting.");
        return false;
    }

    return true;
}

static bool AppInitServers(NodeContext& node, const NodeArgsManager::RPCOptions& options)
{
    RPCServer::OnStarted(&OnRPCStarted);
    RPCServer::OnStopped([&node] { OnRPCStopped(node); });
    if (!InitHTTPServer(options.http))
        return false;
    StartRPC();
    if (!StartHTTPRPC(node, options.http_rpc))
        return false;
    if (options.rest && !StartREST(node))
        return false;
    StartHTTPServer(options.http);
    return true;
}

// Parameter interaction based on rules
/**
 * Initialize global loggers.
 *
 * Note that this is called very early in the process lifetime, so you should be
 * careful about what global state you rely on here.
 */
void InitLogging(const NodeArgsManager& args)
{
    const BCLog::Logger::Options options = args.BuildLoggingOptions();
    if (options.print_to_file) {
        g_debug_log_file = new DebugLogFile(FederationParams().Paths().DebugLogFile());
        SetLogInstance(g_debug_log_file);
    }

    // Add newlines to the logfile to distinguish this execution from the last
    // one; called before console logging is set up, so this is only sent to
    // debug.log.
    LogPrintf("\n\n\n\n\n");

    for (const auto& [option, value] : LogInstance().ApplyOptions(options)) {
        if (option != "-loglevel") {
            InitWarning(strprintf(_("Unsupported logging category %s=%s."), option, value));
        } else if (value.find(':') == std::string::npos) {
            InitWarning(strprintf(_("Unsupported global logging level %s=%s. Valid values: %s."), option, value, BCLog::Logger::LogLevelsString()));
        } else {
            InitWarning(strprintf(_("Unsupported category-specific logging level %s=%s. Expected %s=<category>:<loglevel>. Valid categories: %s. Valid loglevels: %s."), option, value, option, ListLogCategories(), BCLog::Logger::LogLevelsString()));
        }
    }

    std::string version_string = FormatFullVersion();
#ifdef DEBUG
    version_string += " (debug build)";
#else
    version_string += " (release build)";
#endif
    LogPrintf(PACKAGE_NAME " version %s\n", version_string);
}

namespace { // Variables internal to initialization process only

int nMaxConnections;
int nUserMaxConnections;
int nFD;
ServiceFlags nLocalServices = ServiceFlags(NODE_NETWORK | NODE_NETWORK_LIMITED);

} // namespace

[[noreturn]] static void new_handler_terminate()
{
    // Rather than throwing std::bad-alloc if allocation fails, terminate
    // immediately to (try to) avoid chain corruption.
    // Since LogPrintf may itself allocate memory, set the handler directly
    // to terminate first.
    std::set_new_handler(std::terminate);
    LogPrintf("Error: Out of memory. Terminating.\n");

    // The log was successful, terminate now.
    std::terminate();
};

bool AppInitBasicSetup(const NodeArgsManager& args)
{
    // ********************************************************* Step 1: setup
#ifdef _MSC_VER
    // Turn off Microsoft heap dump noise
    _CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_WARN, CreateFileA("NUL", GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, 0));
    // Disable confusing "helpful" text message on abort, Ctrl-C
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
#ifdef WIN32
    // Enable Data Execution Prevention (DEP)
    // Minimum supported OS versions: WinXP SP3, WinVista >= SP1, Win Server 2008
    // A failure is non-critical and needs no further attention!
#ifndef PROCESS_DEP_ENABLE
    // We define this here, because GCCs winbase.h limits this to _WIN32_WINNT >= 0x0601 (Windows 7),
    // which is not correct. Can be removed, when GCCs winbase.h is fixed!
#define PROCESS_DEP_ENABLE 0x00000001
#endif
    typedef BOOL (WINAPI *PSETPROCDEPPOL)(DWORD);
    PSETPROCDEPPOL setProcDEPPol = (PSETPROCDEPPOL)GetProcAddress(GetModuleHandleA("Kernel32.dll"), "SetProcessDEPPolicy");
    if (setProcDEPPol != nullptr) setProcDEPPol(PROCESS_DEP_ENABLE);
#endif

    if (!SetupNetworking())
        return InitError("Initializing networking failed");

#ifndef WIN32
    if (!args.BuildStartupOptions().sysperms) {
        umask(077);
    }

    // Clean shutdown on SIGTERM
    registerSignalHandler(SIGTERM, HandleSIGTERM);
    registerSignalHandler(SIGINT, HandleSIGTERM);

    // Reopen debug.log on SIGHUP
    registerSignalHandler(SIGHUP, HandleSIGHUP);

    // Ignore SIGPIPE, otherwise it will bring the daemon down if the client closes unexpectedly
    signal(SIGPIPE, SIG_IGN);
#else
    SetConsoleCtrlHandler(consoleCtrlHandler, true);
#endif

    std::set_new_handler(new_handler_terminate);

    return true;
}

bool AppInitParameterInteraction(NodeContext& node, const NodeArgsManager& args)
{
    const CChainParams& chainparams = Params();
    // ********************************************************* Step 2: parameter interactions

    // also see: NodeArgsManager::InterpretParameters()

    std::string error;
    if (!args.CheckParameters(error)) {
        return InitError(error);
    }
    node.notifications.InitOptions(args.BuildNotificationOptions());

    const NodeArgsManager::ConnectionLimits limits = args.BuildConnectionLimits();

    // Make sure enough file descriptors are available
    const int32_t nBind = static_cast<int32_t>(std::max<uint64_t>(limits.binds, 1));
    nUserMaxConnections = limits.max_connections;
    nMaxConnections = std::max(nUserMaxConnections, 0);

    // Trim requested connection counts, to fit into system limitations
    // <int> in std::min<int>(...) to work around FreeBSD compilation issue described in #2695
    nMaxConnections = std::max(std::min<int>(nMaxConnections, FD_SETSIZE - nBind - MIN_CORE_FILEDESCRIPTORS - MAX_ADDNODE_CONNECTIONS), 0);
    nFD = RaiseFileDescriptorLimit(nMaxConnections + MIN_CORE_FILEDESCRIPTORS + MAX_ADDNODE_CONNECTIONS);
    if (nFD < MIN_CORE_FILEDESCRIPTORS)
        return InitError(_("Not enough file descriptors available."));
    nMaxConnections = std::min(nFD - MIN_CORE_FILEDESCRIPTORS - MAX_ADDNODE_CONNECTIONS, nMaxConnections);

    if (nMaxConnections < nUserMaxConnections)
        InitWarning(strprintf(_("Reducing -maxconnections from %d to %d, because of system limitations."), nUserMaxConnections, nMaxConnections));

    // ********************************************************* Step 3: parameter-to-internal-flags

    // Set before the wallet RPCs are registered; wallets loaded later by RPC use them too.
    WalletOptions wallet_options;
    if (!args.BuildWalletOptions(wallet_options, error)) {
        return InitError(error);
    }
    g_wallet_init_interface.SetOptions(wallet_options);

    node.policy = std::make_unique<const PolicySettings>(args);
    g_policy_settings = node.policy.get();
    // Also the raw-transaction RPCs' limit, so warned about with or without a wallet.
    if (node.policy->maxTxFee > HIGH_MAX_TX_FEE) {
        InitWarning(_("-maxtxfee is set very high! Fees this large could be paid on a single transaction."));
    }

    node.cache = std::make_unique<const CacheSettings>(args);
    node.signals = std::make_unique<SignalsManager>();
    node.chainman = std::make_unique<ChainstateManager>(node.signals->ValidationSignals());
    ChainstateManager& chainman = *node.chainman;
    chainman.InitOptions(args.BuildChainstateOptions(chainparams.DefaultConsistencyChecks(), node.cache->nCoinCacheUsage));
    node.notifications.Subscribe(FatalErrorDialog::Instance());
    node.notifications.Subscribe(NodeShutdown::Instance());
    chainman.SetNotifications(&node.notifications);
    const uint256& hashAssumeValid = chainman.GetOptions().hashAssumeValid;
    if (!hashAssumeValid.IsNull())
        LogPrintf("Assuming ancestors of block %s have valid signatures.\n", hashAssumeValid.GetHex());
    else
        LogPrintf("Validating signatures for all blocks.\n");
    BlockFileManager::Options block_file_options;
    if (!args.BuildBlockFileOptions(Params().PruneAfterHeight(), block_file_options, error)) {
        return InitError(error);
    }
    chainman.InitBlockFileManager(block_file_options);
    node.fee_estimator = std::make_unique<CBlockPolicyEstimator>();
    // Checkmempool and checkblockindex default to true in dev mode
    CTxMemPool::Options mempool_options;
    if (!args.BuildMempoolOptions(chainparams.DefaultConsistencyChecks(), mempool_options, error)) {
        return InitError(error);
    }
    node.mempool = std::make_unique<CTxMemPool>(mempool_options);
    chainman.InitializeChainstate(*node.mempool);

    // Option to startup with mocktime set (used for regression testing):
    SetMockTime(args.BuildStartupOptions().mock_time); // SetMockTime(0) is a no-op

    return true;
}

static bool LockDataDirectory(bool probeOnly)
{
    // Make sure only a single Tapyrus process is using the data directory.
    const fs::path lock_file = FederationParams().Paths().LockFile();
    const fs::path datadir = lock_file.parent_path();
    switch(LockDirectory(datadir, lock_file.filename(), probeOnly))
    {
        case LockResult::ErrorWrite:
            return InitError(strprintf(_("Cannot write to data directory '%s'; check permissions."), datadir.string()));
        case LockResult::ErrorLock:
            return InitError(strprintf(_("Cannot obtain a lock on data directory %s. %s is probably already running."), datadir.string(), PACKAGE_NAME));
        case LockResult::Success:
            return true;
    } // no default case, so the compiler can warn about missing cases
    return true;
}

bool AppInitSanityChecks()
{
    // ********************************************************* Step 4: sanity checks

    // Initialize elliptic curve code
    std::string sha256_algo = SHA256AutoDetect();
    LogPrintf("Using the '%s' SHA256 implementation\n", sha256_algo);
    RandomInit();
    ECC_Start();
    globalVerifyHandle.reset(new ECCVerifyHandle());

    // Sanity check
    if (!InitSanityCheck())
        return InitError(strprintf(_("Initialization sanity check failed. %s is shutting down."), _(PACKAGE_NAME)));

    // Probe the data directory lock to give an early error message, if possible
    // We cannot hold the data directory lock here, as the forking for daemon() hasn't yet happened,
    // and a fork will cause weird behavior to it.
    return LockDataDirectory(true);
}

bool AppInitLockDataDirectory()
{
    // After daemonization get the data directory lock again and hold on to it until exit
    // This creates a slight window for a race condition to happen, however this condition is harmless: it
    // will at most make us exit without printing a message to console.
    if (!LockDataDirectory(false)) {
        // Detailed error printed inside LockDataDirectory
        return false;
    }
    return true;
}

bool AppInitMain(NodeContext& node, const NodeArgsManager& args)
{
    ChainstateManager& chainman = *node.chainman;
    BlockIndexMap& blockIndex = chainman.BlockIndex();
    // ********************************************************* Step 4a: application initialization
#ifndef WIN32
    CreatePidFile(FederationParams().Paths().PidFile(), getpid());
#endif
    const BCLog::Logger::Options logging_options = args.BuildLoggingOptions();
    if (g_debug_log_file) {
        if (logging_options.shrink_debug_file.value_or(g_debug_log_file->DefaultShrink())) {
            // Do this first since it both loads a bunch of debug.log into memory,
            // and because this needs to happen before any other debug.log printing
            g_debug_log_file->Shrink();
        }
        if (!g_debug_log_file->Open()) {
            return InitError(strprintf("Could not open debug log file %s",
                                       g_debug_log_file->m_file_path.string()));
        }
    }

    if (!LogInstance().m_log_timestamps)
        LogPrintf("Startup time: %s\n", FormatISO8601DateTime(GetTime()));
    LogPrintf("Default data directory %s\n", FileSystemPaths::DefaultDataDir().string());
    LogPrintf("Using data directory %s\n", FederationParams().Paths().NetDataDir().string());
    LogPrintf("Using config file %s\n", FederationParams().Paths().ConfigFile().string());
    LogPrintf("Using at most %i automatic connections (%i file descriptors available)\n", nMaxConnections, nFD);

    // Warn about relative -datadir path.
    const NodeArgsManager::StartupOptions startup = args.BuildStartupOptions();
    if (!startup.relative_data_dir.empty()) {
        LogPrintf("Warning: relative datadir option '%s' specified, which will be interpreted relative to the " /* Continued */
                  "current working directory '%s'. This is fragile, because if tapyrus is started in the future "
                  "from a different location, it will be unable to locate the current data files. There could "
                  "also be data loss if tapyrus is started while in a temporary directory.\n",
            startup.relative_data_dir, fs::current_path().string());
    }
    //Read genesis block from file now - we are sure that data dir exists.
    try {
        chainman.InitConsensusSettings(std::make_unique<const ConsensusSettings>(ReadGenesisBlock(FederationParams().Paths().GenesisFile()), FederationParams().Mode(), FederationParams().NetworkId()));
        chainman.InitXFieldHistory();
    } catch (const std::exception& e) {
        return InitError(e.what());
    }
    LogPrintf("Genesis Block [%s] of Tapyrus network [%s] Loaded successfully\n", chainman.Settings().GenesisBlock().GetHash().ToString(), FederationParams().NetworkIDString());

    // Seed the verification progress estimate from the genesis block timestamp
    // so that it produces meaningful values during IBD.
    // nTime is wall-clock time (so nNow - nTime ≈ 0 and fTxTotal ≈ nTxCount),
    // and nTxCount is the expected total transactions from genesis to now.
    if (!chainman.Settings().GenesisBlock().vtx.empty()) {
        const int64_t genesisTime = chainman.Settings().GenesisBlock().nTime;
        const double dTxRate = 1.0 / CFederationParams::EXPECTED_BLOCK_TIME;
        const int64_t nNow = time(nullptr);
        const int64_t nTxCount = std::max(int64_t(1),
            static_cast<int64_t>((nNow - genesisTime) * dTxRate));
        chainman.Progress().Set({nNow, nTxCount, dTxRate});
    }

    {
        LOCK(cs_main);
        chainman.ValidationCaches().Resize(node.cache->nValidationCacheBytes);
    }

    const int32_t nScriptCheckThreads = chainman.GetOptions().nScriptCheckThreads;
    LogPrintf("Using %u threads for script verification\n", nScriptCheckThreads);
    if (nScriptCheckThreads) {
        chainman.StartScriptCheckWorkerThreads();
    }

    // Start the lightweight task scheduler thread, which delivers the validation signals.
    node.signals->Start();
    CScheduler& scheduler = node.signals->Scheduler();

    // Gather some entropy once per minute.
    scheduler.scheduleEvery([]{
        RandAddPeriodic();
    }, 60000);

    if (logging_options.rate_limit) {
        LogInstance().SetRateLimiting(BCLog::LogRateLimiter::Create(
            [&scheduler](std::function<void()> func, std::chrono::milliseconds window) { scheduler.scheduleEvery(std::move(func), window.count()); },
            BCLog::RATELIMIT_MAX_BYTES, BCLog::RATELIMIT_WINDOW));
    } else {
        LogPrintf("Log rate limiting disabled\n");
    }

    node.signals->ValidationSignals().RegisterWithMempoolSignals(*node.mempool);
    node.mempool_fee_listener = std::make_unique<MempoolFeeListener>(*node.mempool, *node.fee_estimator);

    /* Register RPC commands regardless of -server setting so they will be
     * available in the GUI RPC console even if external calls are disabled.
     */
    RegisterAllCoreRPCCommands(tableRPC);
    g_wallet_init_interface.RegisterRPC(tableRPC);
#if ENABLE_ZMQ
    RegisterZMQRPCCommands(tableRPC);
#endif

    /* Start the RPC server already.  It will be started in "warmup" mode
     * and not really process calls already (but it will signify connections
     * that the server is there and will be ready later).  Warmup mode will
     * be disabled when initialisation is finished.
     */
    NodeArgsManager::RPCOptions rpc_options;
    std::string rpc_error;
    if (!args.BuildRPCOptions(rpc_options, rpc_error)) {
        return InitError(rpc_error);
    }
    SetRPCServerOptions(rpc_options.rpc);
    if (rpc_options.server)
    {
        uiInterface.InitMessage.connect(SetRPCWarmupStatus);
        if (!AppInitServers(node, rpc_options))
            return InitError(_("Unable to start HTTP server. See debug log for details."));
    }

    // ********************************************************* Step 5: verify wallet database integrity
    if (!g_wallet_init_interface.Verify()) return false;

    // ********************************************************* Step 6: network initialization
    // Note that we absolutely cannot open any actual connections
    // until the very end ("start node") as the UTXO/block state
    // is not yet setup and may end up being set up twice if we
    // need to reindex later.

    assert(!node.connman);
    node.connman = std::unique_ptr<CConnman>(new CConnman(GetRand(std::numeric_limits<uint64_t>::max()), GetRand(std::numeric_limits<uint64_t>::max())));
    CConnman& connman = *node.connman;

    NodeArgsManager::NetOptions net_options;
    std::string net_error;
    if (!args.BuildNetOptions(net_options, net_error)) {
        return InitError(net_error);
    }

    node.peerman.reset(new PeerManager(net_options.peerman, connman, chainman, *node.mempool, node.signals->Scheduler(), node.notifications));
    node.signals->ValidationSignals().RegisterValidationInterface(node.peerman.get());

    strSubVersion = net_options.sub_version;
    if (net_options.peer_bloom_filters)
        nLocalServices = ServiceFlags(nLocalServices | NODE_BLOOM);

    if (!net_options.only_nets.empty()) {
        for (int n = 0; n < NET_MAX; n++) {
            enum Network net = (enum Network)n;
            if (!net_options.only_nets.count(net))
                SetLimited(net);
        }
    }

    fNameLookup = net_options.name_lookup;
    nConnectTimeout = net_options.connect_timeout;
    SetListenPort(net_options.listen_port);
    g_addrman_test = net_options.addrman_test;

    SetLimited(NET_ONION);
    if (net_options.proxy) {
        SetProxy(NET_IPV4, *net_options.proxy);
        SetProxy(NET_IPV6, *net_options.proxy);
        SetProxy(NET_ONION, *net_options.proxy);
        SetNameProxy(*net_options.proxy);
        SetLimited(NET_ONION, false); // by default, -proxy sets onion as reachable, unless -noonion later
    }
    if (net_options.onion_disabled) {
        SetLimited(NET_ONION); // set onions as unreachable
    } else if (net_options.onion_proxy) {
        SetProxy(NET_ONION, *net_options.onion_proxy);
        SetLimited(NET_ONION, false);
    }

    fListen = net_options.listen;
    fDiscover = net_options.discover;
    fRelayTxes = net_options.relay_txes;

    for (const CService& addrLocal : net_options.external_ips) {
        AddLocal(addrLocal, LOCAL_MANUAL);
    }

#if ENABLE_ZMQ
    g_zmq_notification_interface = CZMQNotificationInterface::Create(args.BuildZMQOptions(),
        [&chainman = *node.chainman](CBlock& block, const CBlockIndex* pindex) { return chainman.ReadBlock(block, pindex); });

    if (g_zmq_notification_interface) {
        node.signals->ValidationSignals().RegisterValidationInterface(g_zmq_notification_interface);
    }
#endif
    // ********************************************************* Step 7: load block chain

    BlockFileManager& blockFileManager = chainman.GetBlockFileManager();
    chainman.SetReindexing(startup.reindex);

    const CacheSettings& cache = *node.cache;
    int64_t nMempoolSizeMax = node.mempool->MaxSize();
    LogPrintf("Cache configuration:\n");
    LogPrintf("* Using %.1fMiB for block index database\n", cache.nBlockTreeDBCache * (1.0 / 1024 / 1024));
    if (startup.txindex) {
        LogPrintf("* Using %.1fMiB for transaction index database\n", cache.nTxIndexCache * (1.0 / 1024 / 1024));
    }
    LogPrintf("* Using %.1fMiB for chain state database\n", cache.nCoinDBCache * (1.0 / 1024 / 1024));
    LogPrintf("* Using %.1fMiB for in-memory UTXO set (plus up to %.1fMiB of unused mempool space)\n", cache.nCoinCacheUsage * (1.0 / 1024 / 1024), nMempoolSizeMax * (1.0 / 1024 / 1024));

    bool fLoaded = false;
    while (!fLoaded && !ShutdownRequested()) {
        // Taken before LoadBlockIndex, which can switch reindexing on to resume an interrupted reindex.
        const bool wipeBlockTree = chainman.ShouldWipeBlockTree();
        std::string strLoadError;

        uiInterface.InitMessage(_("Loading block index..."));

        LOCK(cs_main);

        do {
            const int64_t load_block_index_start_time = GetTimeMillis();
            try {
                chainman.UnloadBlockIndex();
                chainman.ActiveChainstate().ResetCoinsViews();
                // Close the previous loop's block tree database; opening one that
                // wipes deletes the existing files, which fails while they are open.
                blockIndex.CloseDB();
                blockIndex.OpenDB(cache.nBlockTreeDBCache, false, wipeBlockTree, chainman.GetOptions().db_options);

                if (wipeBlockTree) {
                    blockIndex.DB().WriteReindexing(true);
                    //If we're reindexing in prune mode, wipe away unusable block files and all undo data files
                    if (blockFileManager.GetOptions().fPruneMode)
                        blockFileManager.CleanupBlockRevFiles();
                }

                if (ShutdownRequested()) break;

                // LoadBlockIndex will load the pruned flag if we've ever removed a
                // block file from disk.
                // Note that it also sets the reindexing flag based on the disk flag!
                // From here on out IsReindexing() and wipeBlockTree mean something different!
                if (!chainman.LoadBlockIndex()) {
                    strLoadError = _("Error loading block database");
                    break;
                }

                // If the loaded chain has a wrong genesis, bail out immediately
                // (we're likely using a testnet datadir, or the other way around).
                if (!blockIndex.Entries().empty() && !blockIndex.LookupBlockIndex(chainman.Settings().GenesisBlock().GetHash())) {
                    return InitError(_("Incorrect or no genesis block found. Wrong datadir for network?"));
                }

                // Check for changed -prune state.  What we are concerned about is a user who has pruned blocks
                // in the past, but is now trying to run unpruned.
                if (chainman.HavePruned() && !blockFileManager.GetOptions().fPruneMode) {
                    strLoadError = _("You need to rebuild the database using -reindex to go back to unpruned mode.  This will redownload the entire blockchain");
                    break;
                }

                // At this point blocktree args are consistent with what's on disk.
                // If we're not mid-reindex (based on disk + args), add a genesis block on disk
                // (otherwise we use the one already on disk).
                // This is called again in ThreadImport after the reindex completes.
                if (!chainman.IsReindexing() && !chainman.ActiveChainstate().LoadGenesisBlock()) {
                    strLoadError = _("Error initializing block database");
                    break;
                } else {
                    // Initialize xfieldHistory here as it is not initialized
                    // when genesis block is loaded from the file during reindex
                    chainman.InitXFieldHistory();
                }

                // At this point we're either in reindex or we've loaded a useful
                // block tree into the block index!

                chainman.ActiveChainstate().InitCoinsDB(cache.nCoinDBCache, false, wipeBlockTree || chainman.GetOptions().fReindexChainState);

                // Reset the issued colorIds before ReplayBlocks so that DisconnectBlock
                // inside the replay can stage erases that CommitToBatch writes atomically
                // with the replay's UTXO flush.  cs_main is already held by the outer LOCK.
                chainman.IssuedColorIds() = CIssuedColorIds();

                // If necessary, upgrade from older database format.
                // This is a no-op if we cleared the coinsviewdb with -reindex or -reindex-chainstate
                if (!chainman.ActiveChainstate().CoinsDB().Upgrade()) {
                    strLoadError = _("Error upgrading chainstate database");
                    break;
                }

                // ReplayBlocks is a no-op if we cleared the coinsviewdb with -reindex or -reindex-chainstate
                if (!chainman.ActiveChainstate().ReplayBlocks()) {
                    strLoadError = _("Unable to replay blocks. You will need to rebuild the database using -reindex-chainstate.");
                    break;
                }

                // The on-disk coinsdb is now in a good state, create the cache
                chainman.ActiveChainstate().InitCoinsCache();

                bool is_coinsview_empty = wipeBlockTree || chainman.GetOptions().fReindexChainState || chainman.ActiveChainstate().CoinsTip().GetBestBlock().IsNull();
                if (!is_coinsview_empty) {
                    // LoadChainTip sets the active chain based on the coins tip's best block
                    if (!chainman.ActiveChainstate().LoadChainTip()) {
                        strLoadError = _("Error initializing block database");
                        break;
                    }
                    assert(chainman.ActiveChain().Tip() != nullptr);
                }

                if (!wipeBlockTree) {
                    // Note that RewindBlockIndex MUST run even if we're about to -reindex-chainstate.
                    // It reduces validity/have-data flags in the block index and rebuilds
                    // setBlockIndexCandidates for the current active chain.
                    uiInterface.InitMessage(_("Rewinding blocks..."));
                    if (!chainman.RewindBlockIndex()) {
                        strLoadError = _("Unable to rewind the database to a pre-fork state. You will need to redownload the blockchain");
                        break;
                    }
                }
                // Step 7a: Load Xfield data from db
                CXFieldHistory& xFieldHistory = chainman.XFieldHistory();
                for(auto x : XFIELDTYPES_INIT_LIST)
                {
                    const char key = xFieldHistory.DBKey(x);
                    XFieldChangeListWrapper xFieldListDB(key);
                    blockIndex.DB().ReadXField(key, xFieldListDB);
                    for(auto &XFieldDB:xFieldListDB)
                        xFieldHistory.Add(x, XFieldDB);
                }

                // Step 7b: Load issued NON_REISSUABLE/NFT colorId set from the chainstate DB.
                // The set lives in the same LevelDB as the UTXO state, so it is automatically
                // wiped by -reindex or -reindex-chainstate (both construct CCoinsViewDB with
                // fWipe=true).  ConnectBlock then rebuilds both stores as blocks are reconnected.
                // cs_main is already held by the outer LOCK.
                {
                    std::set<ColorIdentifier> colorIds;
                    if (!chainman.ActiveChainstate().CoinsDB().LoadIssuedColorIds(colorIds)) {
                        strLoadError = _("Failed to load issued colorId set from chainstate database");
                        break;
                    }
                    chainman.IssuedColorIds().SetConfirmed(std::move(colorIds));
                }

                if (!is_coinsview_empty) {
                    uiInterface.InitMessage(_("Verifying blocks..."));
                    if (chainman.HavePruned() && int64_t{chainman.GetOptions().nCheckBlocks} > BlockFileManager::MIN_BLOCKS_TO_KEEP) {
                        LogPrintf("Prune: pruned datadir may not have more than %d blocks; only checking available blocks\n",
                            BlockFileManager::MIN_BLOCKS_TO_KEEP);
                    }

                    CBlockIndex* tip = chainman.ActiveChain().Tip();
                    RPCNotifyBlockChange(true, tip);
                    if (tip && tip->nTime > GetAdjustedTime() + 2 * 60 * 60) {
                        strLoadError = _("The block database contains a block which appears to be from the future. "
                                "This may be due to your computer's date and time being set incorrectly. "
                                "Only rebuild the block database if you are sure that your computer's date and time are correct");
                        break;
                    }

                    if (!CVerifyDB().VerifyDB(chainman.ActiveChainstate(), &chainman.ActiveChainstate().CoinsDB(), chainman.GetOptions().nCheckLevel,
                                  chainman.GetOptions().nCheckBlocks)) {
                        strLoadError = _("Corrupted block database detected");
                        break;
                    }
                }
            } catch (const std::exception& e) {
                LogPrintf("%s\n", e.what());
                strLoadError = _("Error opening block database");
                break;
            }

            fLoaded = true;
            LogPrintf(" block index %15dms\n", GetTimeMillis() - load_block_index_start_time);
        } while(false);

        if (!fLoaded && !ShutdownRequested()) {
            // first suggest a reindex
            if (!wipeBlockTree) {
                bool fRet = uiInterface.ThreadSafeQuestion(
                    strLoadError + ".\n\n" + _("Do you want to rebuild the block database now?"),
                    strLoadError + ".\nPlease restart with -reindex or -reindex-chainstate to recover.",
                    "", CClientUIInterface::MSG_ERROR | CClientUIInterface::BTN_ABORT);
                if (fRet) {
                    chainman.SetReindexing(true);
                    AbortShutdown();
                } else {
                    LogPrintf("Aborted block database rebuild. Exiting.\n");
                    return false;
                }
            } else {
                return InitError(strLoadError);
            }
        }
    }

    // As LoadBlockIndex can take several minutes, it's possible the user
    // requested to kill the GUI during the last operation. If so, exit.
    // As the program has not fully started yet, Shutdown() is possibly overkill.
    if (ShutdownRequested()) {
        LogPrintf("Shutdown requested. Exiting.\n");
        return false;
    }

    // The block size limit that caps -maxstandardtxsize is known only now. With -reindex the
    // xfield history holds only the genesis entries here, so this checks the genesis limit.
    const std::string standardSizeError = node.policy->CheckMinStandardTxSize(chainman.RulesLatest().MaxBlockSize());
    if (!standardSizeError.empty()) {
        return InitError(standardSizeError);
    }

    fs::path est_path = FederationParams().Paths().FeeEstimatesFile();
    CAutoFile est_filein(fsbridge::fopen(est_path, "rb"), SER_DISK, CLIENT_VERSION);
    // Allowed to fail as this file IS missing on first startup.
    if (!est_filein.IsNull())
        node.fee_estimator->Read(est_filein);
    fFeeEstimatesInitialized = true;

    // ********************************************************* Step 8: open the indexes, which start with the block import
    node.chain_services = std::make_unique<ChainServicesManager>(ChainServicesManager::Options{startup.txindex, static_cast<uint64_t>(cache.nTxIndexCache)}, chainman, node.notifications);

    // ********************************************************* Step 9: load wallet
    if (!g_wallet_init_interface.Open()) return false;

    // ********************************************************* Step 10: data directory maintenance

    // if pruning, unset the service bit and perform the initial blockstore prune
    // after any wallet rescanning has taken place.
    if (blockFileManager.GetOptions().fPruneMode) {
        LogPrintf("Unsetting NODE_NETWORK on prune mode\n");
        nLocalServices = ServiceFlags(nLocalServices & ~NODE_NETWORK);
        if (!chainman.IsReindexing()) {
            uiInterface.InitMessage(_("Pruning blockstore..."));
            chainman.ActiveChainstate().PruneAndFlush();
        }
    }

    // ********************************************************* Step 11: import blocks

    if (!blockFileManager.CheckDiskSpace() && !blockFileManager.CheckDiskSpace(0, true))
        return false;

    // Either install a handler to notify us when genesis activates, or set fHaveGenesis directly.
    // No locking, as this happens before any background thread is started.
    if (chainman.ActiveChain().Tip() == nullptr) {
        uiInterface.NotifyBlockTip.connect(&BlockNotifyGenesisWait);
    } else {
        fHaveGenesis = true;
    }

    if (!startup.block_notify.empty()) {
        uiInterface.NotifyBlockTip.connect([command = startup.block_notify](bool initialSync, const CBlockIndex* pBlockIndex, double) {
            BlockNotifyCallback(command, initialSync, pBlockIndex);
        });
    }

    node.chain_services->Start([&node, files = startup.load_blocks, stop_after = startup.stop_after_block_import] {
        ThreadImport(node, files, stop_after);
    });

    // Wait for genesis block to be processed
    {
        WaitableLock lock(cs_GenesisWait);
        // We previously could hang here if StartShutdown() is called prior to
        // ThreadImport getting started, so instead we just wait on a timer to
        // check ShutdownRequested() regularly.
        while (!fHaveGenesis && !ShutdownRequested()) {
            condvar_GenesisWait.wait_for(lock, std::chrono::milliseconds(500));
        }
        uiInterface.NotifyBlockTip.disconnect(&BlockNotifyGenesisWait);
    }

    if (ShutdownRequested()) {
        return false;
    }

    // ********************************************************* Step 12: start node

    int chain_active_height;

    //// debug print
    {
        LOCK(cs_main);
        LogPrintf("mapBlockIndex.size() = %u\n", blockIndex.Entries().size());
        chain_active_height = chainman.ActiveChain().Height();
    }
    LogPrintf("nBestHeight = %d\n", chain_active_height);
    if (node.peerman) node.peerman->SetBestHeight(chain_active_height);

    Discover();

    // Map ports with UPnP
    if (net_options.upnp) {
        StartMapPort();
    }

    CConnman::Options connOptions = net_options.connman;
    connOptions.nLocalServices = nLocalServices;
    connOptions.nMaxConnections = nMaxConnections;
    connOptions.nMaxOutbound = std::min(MAX_OUTBOUND_CONNECTIONS, connOptions.nMaxConnections);
    connOptions.nMaxAddnode = MAX_ADDNODE_CONNECTIONS;
    connOptions.nMaxFeeler = 1;
    connOptions.uiInterface = &uiInterface;
    connOptions.m_msgproc = node.peerman.get();

    if (net_options.tor_control) {
        StartTorControl(*net_options.tor_control);
    }

    if (!connman.Start(node.signals->Scheduler(), connOptions)) {
        return false;
    }

    // ********************************************************* Step 13: finished

    SetRPCWarmupFinished();
    uiInterface.InitMessage(_("Done loading"));

    g_wallet_init_interface.Start();

    return true;
}
