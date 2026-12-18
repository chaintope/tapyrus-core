// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2018-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// The node's start-up and shutdown, shared by tapyrusd and tapyrus-qt, which differ only in where
// they report errors, how they daemonize and which thread runs each phase. The node starts in five phases:
//   1. CheckProcess(): sanity and security checks;
//   2. the parameters: each front end parses its command line, then LoadConfiguration(), InitLogging(),
//      CheckBeforeStart() and TakeOverDataDirectory() (the lock, the log file and the wallet files'
//      verification), before any thread starts (tapyrusd daemonizes between the last two);
//   3. AppInitComponents(), on tapyrusd's init thread or tapyrus-qt's core thread: the node's components,
//      then the wallets open and start;
//   4. the main thread's event loop (tapyrus-qt's GUI loop): shutdown requests and its timers;
//   5. Interrupt() and Shutdown().
// The functions name no threads; each front end names its own, so a log line tells which process wrote it.

#include <tapyrus-config.h>

#include <init.h>

#include <addrman.h>
#include <amount.h>
#include <nodeargsmanager.h>
#include <blockfilemanager.h>
#include <blockindex.h>
#include <cachesettings.h>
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
#include <interfaces/chain.h>
#include <key.h>
#include <lockwaitmonitor.h>
#include <notificationhub.h>
#include <validation.h>
#include <miner.h>
#include <netbase.h>
#include <net.h>
#include <connman.h>
#include <localaddress.h>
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
#include <httpservermanager.h>
#include <signalsmanager.h>
#include <shutdownstatus.h>
#include <txdb.h>
#include <issuedcolorids.h>
#include <txmempool.h>
#include <ui_interface.h>
#include <util.h>
#include <validationinterface.h>
#include <walletmanagerinterface.h>
#include <stdexcept>
#include <stdint.h>
#include <stdio.h>
#include <tapyrusmodes.h>
#include <xfieldindex.h>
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
#include <optional>
#include <vector>

#if ENABLE_ZMQ
#include <zmq/zmqnotificationinterface.h>
#include <zmq/zmqrpc.h>
#endif

// Set once by InitLogging(), before the signal handlers are installed; null with -nodebuglogfile.
static DebugLogFile* g_debug_log_file = nullptr;

static std::unique_ptr<ECCVerifyHandle> globalVerifyHandle;

#if !defined(ENABLE_WALLET) || !(ENABLE_WALLET)
std::unique_ptr<WalletManagerInterface> WalletManagerInterface::Make(std::unique_ptr<interfaces::Chain> chain, const WalletOptionsBuilder& builder)
{
    return nullptr;
}

void WalletManagerInterface::RegisterOptions(ArgsManager& args)
{
    std::vector<std::string> opts = {"-addresstype", "-changetype", "-disablewallet", "-discardfee=<amt>", "-fallbackfee=<amt>",
        "-keypool=<n>", "-mintxfee=<amt>", "-paytxfee=<amt>", "-rescan", "-salvagewallet", "-spendzeroconfchange",  "-txconfirmtarget=<n>",
        "-upgradewallet", "-wallet=<path>", "-walletbroadcast", "-walletdir=<dir>", "-walletnotify=<cmd>", "-walletrbf", "-zapwallettxes=<mode>",
        "-dblogsize=<n>", "-flushwallet", "-privdb", "-walletrejectlongchains"};
    args.AddHiddenArgs(opts);
}
#endif


//////////////////////////////////////////////////////////////////////////////
//
// Phase 1: sanity and security checks
//

[[noreturn]] static void new_handler_terminate()
{
    // Rather than throwing std::bad-alloc if allocation fails, terminate
    // immediately to (try to) avoid chain corruption.
    // Since LogInfo may itself allocate memory, set the handler directly
    // to terminate first.
    std::set_new_handler(std::terminate);
    LogError("Out of memory. Terminating.\n");

    // The log was successful, terminate now.
    std::terminate();
};

static bool SetupProcess()
{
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
        return InitError(_("Initializing networking failed"));

#ifndef WIN32
    // Ignore SIGPIPE, otherwise it will bring the daemon down if the client closes unexpectedly
    signal(SIGPIPE, SIG_IGN);
#endif

    std::set_new_handler(new_handler_terminate);
    return true;
}

/** Sanity checks
 *  Ensure that Bitcoin is running in a usable environment with all
 *  necessary library support.
 */
static bool InitSanityCheck(void)
{
    if(!ECC_InitSanityCheck()) {
        InitError(_("Elliptic curve cryptography sanity check failure. Aborting."));
        return false;
    }

    if (!Random_SanityCheck()) {
        InitError(_("OS cryptographic RNG sanity check failure. Aborting."));
        return false;
    }

    return true;
}

static bool CheckCrypto()
{
    // Initialize elliptic curve code
    const std::string sha256_algo = SHA256AutoDetect();
    LogInfo("Using the '%s' SHA256 implementation\n", sha256_algo);
    RandomInit();
    ECC_Start();
    globalVerifyHandle = std::make_unique<ECCVerifyHandle>();

    if (!InitSanityCheck())
        return InitError(strprintf(_("Initialization sanity check failed. %s is shutting down."), _(PACKAGE_NAME)));
    return true;
}

bool CheckProcess()
{
    if (!SetupProcess()) return false;
    if (!CheckCrypto()) return false;
    return true;
}

//////////////////////////////////////////////////////////////////////////////
//
// Phase 2: the parameters
//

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
    LogInfo("\n\n\n\n\n");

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
    LogInfo(PACKAGE_NAME " version %s\n", version_string);
}

static void SetFilePermissions(const NodeArgsManager& args)
{
#ifndef WIN32
    if (!args.BuildStartupOptions().sysperms) {
        umask(077);
    }
#endif
}

bool LoadConfiguration(NodeArgsManager& args, std::string& error)
{
    if (args.GetDataDirBase().empty()) {
        error = strprintf("Error: Specified data directory \"%s\" does not exist.", args.GetArg("-datadir", ""));
        return false;
    }
    std::string config_error;
    if (!args.ReadConfigFiles(config_error, true)) {
        error = strprintf("Error reading configuration file: %s", config_error);
        return false;
    }
    // Check for -dev and -networkid (Params() and FederationParams() calls are only valid after this clause)
    std::string network_error;
    if (!args.SelectNetwork(network_error)) {
        error = strprintf("Error: %s", network_error);
        return false;
    }
    // Before the first file or directory is created.
    SetFilePermissions(args);
    FederationParams().Paths().CreateDirectories();
    return true;
}

static bool CheckStartupParameters(const NodeArgsManager& args)
{
    // also see: NodeArgsManager::InterpretParameters()
    std::string error;
    if (!args.CheckParameters(error)) {
        return InitError(error);
    }
    if (!args.CheckPaths(error)) {
        return InitError(error);
    }

    const NodeArgsManager::ConnectionLimits limits = args.BuildConnectionLimits();
    if (limits.max_connections < limits.user_max_connections)
        InitWarning(strprintf(_("Reducing -maxconnections from %d to %d, because of system limitations."), limits.user_max_connections, limits.max_connections));

    // Each component builds its options from args when phase 3 constructs it, after daemonizing;
    // building them once here reports an invalid option now, as Core does.
    const PolicySettings::Options policy_options = args.BuildPolicyOptions();
    // Also the raw-transaction RPCs' limit, so warned about with or without a wallet.
    if (policy_options.maxTxFee > HIGH_MAX_TX_FEE) {
        InitWarning(_("-maxtxfee is set very high! Fees this large could be paid on a single transaction."));
    }

    args.BuildCacheOptions();
    args.BuildMempoolOptions();
    args.BuildChainstateOptions();
    args.BuildBlockFileOptions();
    args.BuildChainServicesOptions();
    args.BuildBlockImportOptions();
    args.BuildConnmanOptions();
    args.BuildPeerManagerOptions();
    args.BuildHTTPServerOptions();
    args.BuildZMQOptions();
    args.BuildWalletOptions();

    // Option to startup with mocktime set (used for regression testing):
    SetMockTime(args.BuildStartupOptions().mock_time); // SetMockTime(0) is a no-op
    return true;
}

//! The genesis block's bytes, or nothing, with the error reported, if the file cannot be read.
static std::optional<std::vector<unsigned char>> ReadGenesisFile()
{
    try {
        return ReadGenesisBlock(FederationParams().Paths().GenesisFile());
    } catch (const std::exception& e) {
        InitError(e.what());
        return std::nullopt;
    }
}

static bool LockOrProbeDataDirectory(bool probeOnly)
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

static bool ProbeDataDirectory()
{
    // Probe the data directory lock to give an early error message, if possible.
    // We cannot hold the data directory lock here, as the forking for daemon() hasn't yet happened,
    // and a fork will cause weird behavior to it.
    return LockOrProbeDataDirectory(true);
}

static bool LockDataDirectory(NodeContext& node)
{
    // After daemonization get the data directory lock again and hold on to it until exit
    // This creates a slight window for a race condition to happen, however this condition is harmless: it
    // will at most make us exit without printing a message to console.
    if (!LockOrProbeDataDirectory(false)) return false;
#ifndef WIN32
    CreatePidFile(FederationParams().Paths().PidFile(), getpid());
    node.pid_file_created = true;
#endif
    return true;
}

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

//! Stops handling SIGTERM and SIGINT: one shutdown request is enough, and no handler may run
//! while the node's NodeShutdownRequestManager goes away. Async-signal-safe.
static void IgnoreShutdownSignals()
{
#ifndef WIN32
    registerSignalHandler(SIGTERM, SIG_IGN);
    registerSignalHandler(SIGINT, SIG_IGN);
#endif
}

/**
 * Signal handlers are very limited in what they are allowed to do.
 * The execution context the handler is invoked in is not guaranteed,
 * so we restrict handler operations to just touching variables:
 */
#ifndef WIN32
static void HandleSIGTERM(int)
{
    IgnoreShutdownSignals();
    NodeShutdownRequestManager::RequestFromSignal();
}

static void HandleSIGHUP(int)
{
    if (g_debug_log_file) g_debug_log_file->Reopen();
}
#else
static BOOL WINAPI consoleCtrlHandler(DWORD dwCtrlType)
{
    NodeShutdownRequestManager::RequestFromSignal();
    Sleep(INFINITE);
    return true;
}
#endif

static void RegisterShutdownSignals(NodeContext& node)
{
    node.node_shutdown.ReceiveSignals();
#ifndef WIN32
    // Clean shutdown on SIGTERM
    registerSignalHandler(SIGTERM, HandleSIGTERM);
    registerSignalHandler(SIGINT, HandleSIGTERM);

    // Reopen debug.log on SIGHUP
    registerSignalHandler(SIGHUP, HandleSIGHUP);
#else
    SetConsoleCtrlHandler(consoleCtrlHandler, true);
#endif
}

static bool OpenDebugLog(const NodeArgsManager& args)
{
    const BCLog::Logger::Options logging_options = args.BuildLoggingOptions();
    if (g_debug_log_file) {
        if (logging_options.shrink_debug_file.value_or(g_debug_log_file->DefaultShrink())) {
            // Do this first since it both loads a bunch of debug.log into memory,
            // and because this needs to happen before any other debug.log printing
            g_debug_log_file->Shrink();
        }
        if (!g_debug_log_file->Open()) {
            return InitError(strprintf(_("Could not open debug log file %s"),
                                       g_debug_log_file->m_file_path.string()));
        }
    }

    if (!LogInstance().m_log_timestamps)
        LogInfo("Startup time: %s\n", FormatISO8601DateTime(GetTime()));
    LogInfo("Default data directory %s\n", FileSystemPaths::DefaultDataDir().string());
    LogInfo("Using data directory %s\n", FederationParams().Paths().NetDataDir().string());
    LogInfo("Using config file %s\n", FederationParams().Paths().ConfigFile().string());
    const NodeArgsManager::ConnectionLimits limits = args.BuildConnectionLimits();
    LogInfo("Using at most %i automatic connections (%i file descriptors available)\n", limits.max_connections, limits.available_fds);

    // Warn about relative -datadir path.
    const NodeArgsManager::StartupOptions startup = args.BuildStartupOptions();
    if (!startup.relative_data_dir.empty()) {
        LogWarning("Relative datadir option '%s' specified, which will be interpreted relative to the "
                   "current working directory '%s'. This is fragile, because if tapyrus is started in the future "
                   "from a different location, it will be unable to locate the current data files. There could "
                   "also be data loss if tapyrus is started while in a temporary directory.\n",
            startup.relative_data_dir, fs::current_path().string());
    }

    // tapyrusd's main thread, or tapyrus-qt's timer, starts a new window every RATELIMIT_WINDOW.
    if (logging_options.rate_limit) {
        LogInstance().SetRateLimiting(std::make_shared<BCLog::LogRateLimiter>(BCLog::RATELIMIT_MAX_BYTES, BCLog::RATELIMIT_WINDOW));
    } else {
        LogInfo("Log rate limiting disabled\n");
    }
    return true;
}

//! Builds the wallet manager, so its RPCs are registered with the others, and verifies its wallet files. The wallets
//! open and start after the node. The data directory is locked and no thread has started.
static bool VerifyWallets(NodeContext& node, const NodeArgsManager& args)
{
    try {
        node.wallet = WalletManagerInterface::Make(interfaces::MakeChain(node), args);
    } catch (const OptionsError& e) {
        return InitError(e.what());
    }
    if (!node.wallet) {
#if ENABLE_WALLET
        LogInfo("Wallet disabled!\n");
#else
        LogInfo("No wallet support compiled in!\n");
#endif
        return true;
    }
    node.node_shutdown.Subscribe(*node.wallet);
    return node.wallet->VerifyWallets();
}

bool CheckBeforeStart(NodeContext& node, const NodeArgsManager& args, std::vector<unsigned char>& genesis_block)
{
    if (!CheckStartupParameters(args)) return false;
    std::optional<std::vector<unsigned char>> genesis{ReadGenesisFile()};
    if (!genesis) return false;
    genesis_block = std::move(*genesis);
    if (!ProbeDataDirectory()) return false;
    RegisterShutdownSignals(node);
    return true;
}

bool TakeOverDataDirectory(NodeContext& node, const NodeArgsManager& args)
{
    if (!LockDataDirectory(node)) return false;
    if (!OpenDebugLog(args)) return false;
    if (!VerifyWallets(node, args)) return false;
    return true;
}

//////////////////////////////////////////////////////////////////////////////
//
// Phase 3: the components
//

static void OnRPCStarted()
{
    uiInterface.NotifyBlockTip.connect(&RPCNotifyBlockChange);
}

static void OnRPCStopped(NodeContext& node)
{
    uiInterface.NotifyBlockTip.disconnect(&RPCNotifyBlockChange);
    RPCNotifyBlockChange(false, nullptr);
    if (node.chainman) node.chainman->InterruptBestBlockWaits();
    LogDebug(BCLog::RPC, "RPC stopped.\n");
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

//! The node's components, built, wired and started in their stages.
static bool StartNodeComponents(NodeContext& node, const NodeArgsManager& args, const std::vector<unsigned char>& genesis_block)
{
    // The node's settings, the scheduler with the validation signals, and the stores the chain uses.
    node.policy = std::make_unique<const PolicySettings>(args);
    g_policy_settings = node.policy.get();
    node.cache = std::make_unique<const CacheSettings>(args);
    node.signals = std::make_unique<SignalsManager>();
    node.fee_estimator = std::make_unique<CBlockPolicyEstimator>(FederationParams().Paths().FeeEstimatesFile());
    node.mempool = std::make_unique<CTxMemPool>(args);
    node.notifications.InitOptions(args.BuildNotificationOptions());
    node.notifications.Subscribe(FatalErrorDialog::Instance());

    // The chain. It parses the genesis block now and validates it once it loads.
    node.chainman = std::make_unique<ChainstateManager>(args, FederationParams(), genesis_block, *node.mempool, node.notifications,
                                                        node.shutdown_status, node.signals->ValidationSignals());
    ChainstateManager& chainman = *node.chainman;
    const uint256& hashAssumeValid = chainman.AssumeValidBlock();
    if (!hashAssumeValid.IsNull())
        LogInfo("Assuming ancestors of block %s have valid signatures.\n", hashAssumeValid.GetHex());
    else
        LogInfo("Validating signatures for all blocks.\n");
    LogInfo("Genesis Block [%s] of Tapyrus network [%s] Loaded successfully\n", chainman.Settings().GenesisBlock().GetHash().ToString(), FederationParams().NetworkIDString());
    // ChainstateManager starts them with the chain load.
    LogInfo("Using %u threads for script verification\n", chainman.ScriptCheckThreads());

    // Start the lightweight task scheduler thread, which delivers the validation signals.
    node.signals->Start();
    node.signals->ValidationSignals().RegisterWithMempoolSignals(*node.mempool);
    node.mempool_fee_listener = std::make_unique<MempoolFeeListener>(*node.mempool, *node.fee_estimator);

    /* Register RPC commands regardless of -server setting so they will be
     * available in the GUI RPC console even if external calls are disabled.
     */
    RegisterAllCoreRPCCommands(tableRPC);
    if (node.wallet) node.wallet->RegisterRPC(tableRPC);
#if ENABLE_ZMQ
    RegisterZMQRPCCommands(tableRPC);
#endif

    /* Start the RPC server already.  It will be started in "warmup" mode
     * and not really process calls already (but it will signify connections
     * that the server is there and will be ready later).  Warmup mode will
     * be disabled when initialisation is finished.
     */
    const NodeArgsManager::RPCOptions rpc_options = args.BuildRPCOptions();
    SetRPCServerOptions(rpc_options.rpc);
    if (rpc_options.server)
    {
        uiInterface.InitMessage.connect(SetRPCWarmupStatus);
        RPCServer::OnStarted(&OnRPCStarted);
        RPCServer::OnStopped([&node] { OnRPCStopped(node); });
        node.http_server = std::make_unique<HTTPServerManager>(args, node);
        if (!node.http_server->Start())
            return InitError(_("Unable to start HTTP server. See debug log for details."));
    }

    // The network. Note that we absolutely cannot open any actual connections
    // until the very end ("start node") as the UTXO/block state
    // is not yet setup and may end up being set up twice if we
    // need to reindex later.
    NodeArgsManager::NetOptions net_options;
    std::string net_error;
    if (!args.BuildNetOptions(net_options, net_error)) {
        return InitError(net_error);
    }

    strSubVersion = net_options.sub_version;

    assert(!node.connman);
    node.connman = std::make_unique<CConnman>(args, GetRand(std::numeric_limits<uint64_t>::max()), GetRand(std::numeric_limits<uint64_t>::max()), &uiInterface);
    node.node_shutdown.Subscribe(*node.connman);
    CConnman& connman = *node.connman;

    node.peerman = std::make_unique<PeerManager>(args, connman, chainman, *node.mempool, node.notifications);
    node.peerman->Start();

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
    node.zmq = CZMQNotificationInterface::Create(args, node.signals->ValidationSignals(),
        [&chainman = *node.chainman](CBlock& block, const CBlockIndex* pindex) { return chainman.ReadBlock(block, *pindex); });
    if (node.zmq) node.zmq->Start();
#endif

    // The chain load.
    const NodeArgsManager::StartupOptions startup = args.BuildStartupOptions();
    const CacheSettings& cache = *node.cache;
    int64_t nMempoolSizeMax = node.mempool->MaxSize();
    LogInfo("Cache configuration:\n");
    LogInfo("* Using %.1fMiB for block index database\n", cache.nBlockTreeDBCache * (1.0 / 1024 / 1024));
    if (startup.txindex) {
        LogInfo("* Using %.1fMiB for transaction index database\n", cache.nTxIndexCache * (1.0 / 1024 / 1024));
    }
    LogInfo("* Using %.1fMiB for chain state database\n", cache.nCoinDBCache * (1.0 / 1024 / 1024));
    LogInfo("* Using %.1fMiB for in-memory UTXO set (plus up to %.1fMiB of unused mempool space)\n", cache.nCoinCacheUsage * (1.0 / 1024 / 1024), nMempoolSizeMax * (1.0 / 1024 / 1024));

    // The chain loads on this thread, as in Core, and once more with a reindex if the load fails and the user agrees.
    chainman.Start();
    ChainstateLoadResult load{ChainstateLoadStatus::INTERRUPTED, {}};
    while (!node.shutdown_status.IsShutdownRequested()) {
        // Read before the load, which can switch reindexing on to resume an interrupted reindex.
        const bool was_reindexing{chainman.IsReindexing()};
        load = chainman.LoadChain();
        // Only a failure that a reindex may fix is worth a retry, and only if the node was not reindexing already.
        if (load.status != ChainstateLoadStatus::FAILURE || was_reindexing) break;
        // A shutdown requested since the attempt failed needs no answer, and its error needs no report.
        if (node.shutdown_status.IsShutdownRequested()) {
            load = {ChainstateLoadStatus::INTERRUPTED, {}};
            break;
        }
        // The GUI asks; tapyrusd answers no.
        if (!uiInterface.ThreadSafeQuestion(
                load.error + ".\n\n" + _("Do you want to rebuild the block database now?"),
                load.error + ".\nPlease restart with -reindex or -reindex-chainstate to recover.",
                "", CClientUIInterface::MSG_ERROR | CClientUIInterface::BTN_ABORT)) {
            LogInfo("Aborted block database rebuild. Exiting.\n");
            return false;
        }
        chainman.SetReindexing(true);
    }
    switch (load.status) {
    case ChainstateLoadStatus::SUCCESS:
        break;
    case ChainstateLoadStatus::INTERRUPTED:
        // As in Core, a shutdown requested during the load is a clean stop.
        LogInfo("Exiting before start-up finished.\n");
        return true;
    case ChainstateLoadStatus::FAILURE:
    case ChainstateLoadStatus::FAILURE_INCOMPATIBLE_DB:
        return InitError(load.error);
    } // no default case, so the compiler can warn about missing cases
    const CBlockIndex* loaded_tip;
    {
        LOCK(cs_main);
        loaded_tip = chainman.ActiveChain().Tip();
    }
    if (loaded_tip) RPCNotifyBlockChange(true, loaded_tip);

    // The block size limit that caps -maxstandardtxsize is known only now. With -reindex the
    // tip is still genesis here, so this checks the genesis limit.
    const std::string standardSizeError = node.policy->CheckMinStandardTxSize(chainman.XFieldIndex().GetCurrentMaxBlockSize());
    if (!standardSizeError.empty()) {
        return InitError(standardSizeError);
    }

    node.fee_estimator->Load();

    // The indexes, which start with the block import.
    node.chain_services = std::make_unique<ChainServicesManager>(args, chainman, node.notifications);
    node.node_shutdown.Subscribe(*node.chain_services);

    const BlockFileManager& blockFileManager = chainman.GetBlockFileManager();
    // Each reports its own error; as in Core, either directory short of space stops the start.
    if (!blockFileManager.CheckDiskSpace()) return false;
    if (!blockFileManager.CheckDiskSpace(0, true)) return false;

    if (!startup.block_notify.empty()) {
        uiInterface.NotifyBlockTip.connect([command = startup.block_notify](bool initialSync, const CBlockIndex* pBlockIndex, double) {
            BlockNotifyCallback(command, initialSync, pBlockIndex);
        });
    }

    node.chain_services->Start();

    // A chain that loaded with a tip has one already; a fresh one gets it once the import connects genesis.
    // A shutdown requested before then is a clean stop, as in Core; a fatal error of the import fails the node through its request.
    if (!loaded_tip && !node.notifications.WaitForTip(node.shutdown_status)) {
        return true;
    }

    // Start the node. The height the chain loaded at is the one the version message starts from.
    const int chain_active_height{loaded_tip ? loaded_tip->nHeight : -1};
    LogInfo("nBestHeight = %d\n", chain_active_height);
    if (node.peerman) node.peerman->SetBestHeight(chain_active_height);

    Discover();

    if (!connman.Start(node.peerman.get())) {
        return false;
    }
    return true;
}

static void FinishStartup(NodeContext& node)
{
    // Pruning waited for the wallets to rescan the blocks they need; the service bit was unset with the network.
    node.chainman->AllowPruning();

    SetRPCWarmupFinished();
    uiInterface.InitMessage(_("Done loading"));

    // A request made during start-up keeps the status; the main thread then stops at once.
    node.node_shutdown.SetRunning();
}

bool AppInitComponents(NodeContext& node, const NodeArgsManager& args, const std::vector<unsigned char>& genesis_block)
{
    try {
        if (!StartNodeComponents(node, args, genesis_block)) return false;
        // As in Core, a shutdown requested during start-up is a clean stop: the rest of start-up is skipped.
        if (node.shutdown_status.IsShutdownRequested()) return true;
        // The wallets start only after the node has started.
        if (node.wallet) {
            if (!node.wallet->StartWallets()) return false;
        }
    } catch (const OptionsError& e) {
        // An invalid option the phase-2 checks did not reach, reported as any other start-up error.
        return InitError(e.what());
    }
    FinishStartup(node);
    return true;
}

//////////////////////////////////////////////////////////////////////////////
//
// Phase 5: shutdown
//

void Interrupt(NodeContext& node)
{
    // The HTTP server stops taking requests before the components are told: its requests read every component.
    if (node.http_server) node.http_server->Interrupt();
    // A signal handler only sets the status, and a failed start-up asks nothing, so a request is posted on their behalf.
    if (!node.node_shutdown.WasPosted()) node.notifications.ReportShutdownRequested();
    // Tells every component, on this thread, why the node shuts down.
    node.node_shutdown.Process();
}

void Shutdown(NodeContext& node)
{
    IgnoreShutdownSignals();
    LogInfo("%s: In progress...\n", __func__);
    static Mutex cs_Shutdown;
    TRY_LOCK(cs_Shutdown, lockShutdown);
    if (!lockShutdown)
        return;

    /// Note: Shutdown() must be able to handle cases in which initialization failed part of the way,
    /// for example if the data directory was found to be locked.
    /// Be sure that anything that writes files or flushes caches only does this if the respective
    /// module was initialized.
    if (node.mempool) node.mempool->AddTransactionsUpdated(1);

    // The HTTP server stops first, an exception to the reverse start order:
    // its requests read every component below.
    if (node.http_server) {
        node.http_server->Stop();
    } else {
        // The GUI console runs RPCs without a server; its timers, such as walletpassphrase's relock, go here.
        StopRPC();
    }

    // The services, in the reverse of their start order. The shutdown broadcast
    // interrupted each, so its threads finish on their own; Wait() returns once they have.
    // The wallet, started last, only stops its timers here and finishes after the stores.
    if (node.wallet) node.wallet->Flush();
    if (node.connman) {
        node.node_shutdown.Unsubscribe(*node.connman);
        node.connman->Wait();
    }
    if (node.chain_services) {
        node.node_shutdown.Unsubscribe(*node.chain_services);
        // Joins the block import before the scheduler it may wait on stops.
        node.chain_services->Wait();
    }
    if (node.peerman) node.peerman->Stop();
    // Stopped explicitly, after the services that wait on it; its last events are delivered below.
    if (node.signals) node.signals->Stop();

    // The peer manager refers to the connection manager, so it goes first.
    node.peerman.reset();
    // Read before the import that loaded the mempool goes.
    const bool mempool_loaded{node.chain_services && node.chain_services->IsMempoolLoaded()};
    // Closes the transaction index's database.
    node.chain_services.reset();
    node.connman.reset();

    if (node.mempool && mempool_loaded && node.policy && node.policy->persistMempool) {
        DumpMempool(*node.mempool);
    }

    if (node.fee_estimator) node.fee_estimator->Flush();

    // FlushStateToDisk generates a ChainStateFlushed callback, which we should avoid missing
    bool fCanFlush = false;
    {
        LOCK(cs_main);
        if (node.chainman && node.chainman->HasChainstate()) {
            Chainstate& chainstate = node.chainman->ActiveChainstate();
            LOCK(chainstate.m_cs_utxo);
            fCanFlush = chainstate.CanFlushToDisk();
        }
    }
    if (fCanFlush) {
        node.chainman->ActiveChainstate().ForceFlushStateToDisk();
    }

    // After there are no more peers/RPC left to give us new data which may generate
    // CValidationInterface callbacks, flush them...
    if (node.signals) node.signals->ValidationSignals().FlushBackgroundCallbacks();
    // Delivers the events just flushed to the wallet thread while the chainstate still exists.
    if (node.wallet) node.wallet->Stop();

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
            bool can_flush;
            {
                LOCK(chainstate.m_cs_utxo);
                can_flush = chainstate.CanFlushToDisk();
            }
            if (can_flush) {
                chainstate.ForceFlushStateToDisk();
            }
            LOCK(chainstate.m_cs_utxo);
            chainstate.ResetCoinsViews();
        }
        chainman.IssuedColorIds() = CIssuedColorIds();
        chainman.BlockIndex().CloseDB();
        chainman.ReleaseBlockFileManager();
    }

#if ENABLE_ZMQ
    // Its destructor unsubscribes it.
    node.zmq.reset();
#endif

#ifndef WIN32
    // A start-up that failed earlier, e.g. on another node's data directory lock, must not remove that node's file.
    if (node.pid_file_created) {
        try {
            fs::remove(FederationParams().Paths().PidFile());
        } catch (const fs::filesystem_error& e) {
            LogWarning("%s: Unable to remove pidfile: %s\n", __func__, e.what());
        }
    }
#endif
    if (node.signals) {
        CMainSignals& signals = node.signals->ValidationSignals();
        signals.UnregisterAllValidationInterfaces();
        signals.UnregisterBackgroundSignalScheduler();
        if (node.mempool) signals.UnregisterWithMempoolSignals(*node.mempool);
    }
    node.mempool_fee_listener.reset();
    if (node.wallet) {
        node.wallet->Close();
        node.node_shutdown.Unsubscribe(*node.wallet);
    }
    // The chainstate refers to the node's mempool, and the manager to the
    // notifications; both outlive it.
    node.chainman.reset();
    globalVerifyHandle.reset();
    ECC_Stop();
#ifdef DEBUG_LOCKWAIT
    std::string lock_wait_report = LockWaitMonitor::Instance().Report();
    // The report ends with a newline of its own, and the log call adds one.
    if (!lock_wait_report.empty() && lock_wait_report.back() == '\n') lock_wait_report.pop_back();
    LogInfo("%s: %s\n", __func__, lock_wait_report);
#endif
    LogInfo("%s: done\n", __func__);
}

std::string CopyrightInfo()
{
    const std::string strCopyrightHolderBitcoin = strprintf("Copyright (C) %i-%i %s", 2009, COPYRIGHT_YEAR, COPYRIGHT_HOLDERS_FINAL);
    const std::string strCopyrightHolderChaintope = strprintf("Copyright (C) %i-%i %s", COPYRIGHT_YEAR, COPYRIGHT_YEAR_CHAINTOPE, COPYRIGHT_HOLDER_CHAINTOPE);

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

