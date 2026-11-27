// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <tapyrus-config.h>

#include <nodeargsmanager.h>

#include <blockfilemanager.h>
#include <cachesettings.h>
#include <chainparams.h>
#include <chainstatemanager.h>
#include <clientversion.h>
#include <consensusconstants.h>
#include <federationparams.h>
#include <filesystempaths.h>
#include <httpserver.h>
#include <localaddress.h>
#include <logging.h>
#include <miner.h>
#include <net.h>
#include <netbase.h>
#include <networkselection.h>
#include <policy/policysettings.h>
#include <script/sigcache.h>
#include <torcontrol.h>
#include <txdb.h>
#include <ui_interface.h>
#include <util.h>
#include <utilmoneystr.h>
#include <utilstrencodings.h>
#include <validation.h>
#include <walletinitinterface.h>

#include <boost/algorithm/string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

NodeArgsManager::NodeArgsManager(ArgsManager& args) : m_args(args)
{
}

void NodeArgsManager::RegisterOptions(const WalletInitInterface& wallet_init)
{
    //make sure ParseSignedBlockParameters was called before this call
    const auto defaultChainParams = CreateChainParams(TAPYRUS_OP_MODE::PROD);
    const auto devChainParams = CreateChainParams(TAPYRUS_OP_MODE::DEV);

    // Hidden Options
    std::vector<std::string> hidden_args = {"-rpcssl", "-benchmark", "-h", "-help", "-socks", "-tor", "-debugnet", "-whitelistalwaysrelay", "-promiscuousmempoolflags", "-blockminsize", "-dbcrashratio", "-forcecompactdb", "-usehd",
        // GUI args. These will be overwritten by SetupUIArgs for the GUI
         "-choosedatadir", "-lang=<lang>", "-min", "-resetguisettings", "-rootcertificates=<file>", "-splash", "-uiplatform"};

    // Set all of the args and their help
    // When adding new options to the categories, please keep and ensure alphabetical ordering.
    m_args.AddArg("-?", "Print this help message and exit", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-version", "Print version and exit", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-networkid=<id>", "Network Identifier, an unsigned number representing this tapyrus network. The range is from 1 to 4294967295.", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-alertnotify=<cmd>", "Execute command when a relevant alert is received or we see a really long fork (%s in cmd is replaced by message)", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-assumevalid=<hex>", "If this block is in the chain assume that it and its ancestors are valid and potentially skip their script verification (0 to verify all, default: 0)", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-blocksdir=<dir>", "Specify blocks directory (default: <datadir>/blocks)", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-blocknotify=<cmd>", "Execute command when the best block changes (%s in cmd is replaced by block hash)", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-blockreconstructionextratxn=<n>", strprintf("Extra transactions to keep in memory for compact block reconstructions (default: %u)", DEFAULT_BLOCK_RECONSTRUCTION_EXTRA_TXN), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-blocksonly", strprintf("Whether to operate in a blocks only mode (default: %u)", DEFAULT_BLOCKSONLY), true, OptionsCategory::OPTIONS);
    m_args.AddArg("-conf=<file>", strprintf("Specify configuration file. Relative paths will be prefixed by datadir location. (default: %s)", FileSystemPaths::DEFAULT_CONF_FILE), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-datadir=<dir>", "Specify data directory", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-dbbatchsize", strprintf("Maximum database write batch size in bytes (default: %u)", nDefaultDbBatchSize), true, OptionsCategory::OPTIONS);
    m_args.AddArg("-dbcache=<n>", strprintf("Set database cache size in megabytes (%d to %d, default: %d)", nMinDbCache, nMaxDbCache, nDefaultDbCache), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-debuglogfile=<file>", strprintf("Specify location of debug log file. Relative paths will be prefixed by a net-specific datadir location. (-nodebuglogfile to disable; default: %s)", FileSystemPaths::DEFAULT_DEBUG_LOG_FILE), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-feefilter", strprintf("Tell other nodes to filter invs to us by our mempool min fee (default: %u)", DEFAULT_FEEFILTER), true, OptionsCategory::OPTIONS);
    m_args.AddArg("-includeconf=<file>", "Specify additional configuration file, relative to the -datadir path (only useable from configuration file, not command line)", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-loadblock=<file>", "Imports blocks from external blk000??.dat file on startup", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-maxmempool=<n>", strprintf("Keep the transaction memory pool below <n> megabytes (default: %u)", DEFAULT_MAX_MEMPOOL_SIZE), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-maxorphantx=<n>", strprintf("Keep at most <n> unconnectable transactions in memory (default: %u)", DEFAULT_MAX_ORPHAN_TRANSACTIONS), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-maxorphantxsize=<n>", strprintf("Maximum size in bytes of an unconnectable transaction kept in memory, capped at -maxstandardtxsize; 0 keeps none (default: %u)", DEFAULT_MAX_ORPHAN_TX_SIZE), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-mempoolexpiry=<n>", strprintf("Do not keep transactions in the mempool longer than <n> hours (default: %u)", DEFAULT_MEMPOOL_EXPIRY), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-orphanexpiry=<n>", strprintf("Do not keep unconnectable transactions in memory longer than <n> seconds; expired ones are removed in sweeps up to %u seconds apart (at least %u, default: %u)", ORPHAN_TX_EXPIRE_INTERVAL, ORPHAN_TX_EXPIRE_INTERVAL, DEFAULT_ORPHAN_TX_EXPIRE_TIME), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-par=<n>", strprintf("Set the number of script verification threads (%u to %d, 0 = auto, <0 = leave that many cores free, default: %d)",
        -GetNumCores(), MAX_SCRIPTCHECK_THREADS, DEFAULT_SCRIPTCHECK_THREADS), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-persistmempool", strprintf("Whether to save the mempool on shutdown and load on restart (default: %u)", DEFAULT_PERSIST_MEMPOOL), false, OptionsCategory::OPTIONS);
#ifndef WIN32
    m_args.AddArg("-pid=<file>", strprintf("Specify pid file. Relative paths will be prefixed by a net-specific datadir location. (default: %s)", FileSystemPaths::DEFAULT_PID_FILE), false, OptionsCategory::OPTIONS);
#else
    hidden_args.emplace_back("-pid");
#endif
    m_args.AddArg("-prune=<n>", strprintf("Reduce storage requirements by enabling pruning (deleting) of old blocks. This allows the pruneblockchain RPC to be called to delete specific blocks, and enables automatic pruning of old blocks if a target size in MiB is provided. This mode is incompatible with -txindex and -rescan. "
            "Warning: Reverting this setting requires re-downloading the entire blockchain. "
            "(default: 0 = disable pruning blocks, 1 = allow manual pruning via RPC, >=%u = automatically prune block files to stay under the specified target size in MiB)", BlockFileManager::MIN_DISK_SPACE_FOR_BLOCK_FILES / 1024 / 1024), false, OptionsCategory::OPTIONS);
    m_args.AddArg("-reindex", "Rebuild chain state and block index from the blk*.dat files on disk", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-reindex-chainstate", "Rebuild chain state from the currently indexed blocks", false, OptionsCategory::OPTIONS);
    m_args.AddArg("-reloadxfield", "Rebuild xfield change list in blocktree db from xfield in block headers from the blk*.dat files on disk", false, OptionsCategory::OPTIONS);
#ifndef WIN32
    m_args.AddArg("-sysperms", "Create new files with system default permissions, instead of umask 077 (only effective with disabled wallet functionality)", false, OptionsCategory::OPTIONS);
#else
    hidden_args.emplace_back("-sysperms");
#endif
    m_args.AddArg("-txindex", strprintf("Maintain a full transaction index, used by the getrawtransaction rpc call (default: %u)", DEFAULT_TXINDEX), false, OptionsCategory::OPTIONS);

    m_args.AddArg("-addnode=<ip[:port]>", "Add a node to connect to and attempt to keep the connection open (see the `addnode` RPC command help for more info). Use [host]:port notation for IPv6 (e.g. [2001:db8::1]:8383). This option can be specified multiple times to add multiple nodes.", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-banscore=<n>", strprintf("Threshold for disconnecting and discouraging misbehaving peers (default: %u)", DEFAULT_BANSCORE_THRESHOLD), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-bantime=<n>", strprintf("Default duration (in seconds) of manually configured bans (default: %u)", DEFAULT_BANTIME), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-bind=<addr>[:<port>][=onion]", strprintf("Bind to given address and always listen on it (default: 0.0.0.0). Use [host]:port notation for IPv6. Append =onion to tag any incoming connections to that address and port as incoming Tor connections, which are never whitelisted by -whitelist (default: 127.0.0.1:%u=onion, dev: 127.0.0.1:%u=onion)", defaultChainParams->GetDefaultPort() + 1, devChainParams->GetDefaultPort() + 1), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-connect=<ip[:port]>", "Connect only to the specified node; -noconnect disables automatic connections (the rules for this peer are the same as for -addnode). Use [host]:port notation for IPv6 (e.g. [2001:db8::1]:8383). This option can be specified multiple times to connect to multiple nodes.", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-discover", "Discover own IP addresses (default: 1 when listening and no -externalip or -proxy)", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-dns", strprintf("Allow DNS lookups for -addnode, -seednode and -connect (default: %u)", DEFAULT_NAME_LOOKUP), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-dnsseed", "Query for peer addresses via DNS lookup, if low on addresses (default: 1 unless -connect used)", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-addseeder=<ip>", "IP address of the dns seeder server to use", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-externalip=<ip>", "Specify your own public address. Use bracket notation for IPv6 (e.g. [2001:db8::1])", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-forcednsseed", strprintf("Always query for peer addresses via DNS lookup (default: %u)", DEFAULT_FORCEDNSSEED), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-listen", "Accept connections from outside (default: 1 if no -proxy or -connect)", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-listenonion", strprintf("Automatically create Tor hidden service (default: %d)", DEFAULT_LISTEN_ONION), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-maxconnections=<n>", strprintf("Maintain at most <n> connections to peers (default: %u)", DEFAULT_MAX_PEER_CONNECTIONS), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-maxreceivebuffer=<n>", strprintf("Maximum per-connection receive buffer, <n>*1000 bytes (default: %u)", DEFAULT_MAXRECEIVEBUFFER), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-maxsendbuffer=<n>", strprintf("Maximum per-connection send buffer, <n>*1000 bytes (default: %u)", DEFAULT_MAXSENDBUFFER), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-maxuploadtarget=<n>", strprintf("Tries to keep outbound traffic under the given target (in MiB per 24h), 0 = no limit (default: %d)", DEFAULT_MAX_UPLOAD_TARGET), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-onion=<ip:port>", "Use separate SOCKS5 proxy to reach peers via Tor hidden services, set -noonion to disable (default: -proxy)", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-onlynet=<net>", "Make outgoing connections only through network <net> (ipv4, ipv6 or onion). Incoming connections are not affected by this option. This option can be specified multiple times to allow multiple networks.", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-peerbloomfilters", strprintf("Support filtering of blocks and transaction with bloom filters (default: %u)", DEFAULT_PEERBLOOMFILTERS), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-port=<port>", strprintf("Listen for connections on <port> (default: %u)", defaultChainParams->GetDefaultPort()), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-proxy=<ip:port>", "Connect through SOCKS5 proxy, set -noproxy to disable (default: disabled)", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-proxyrandomize", strprintf("Randomize credentials for every proxy connection. This enables Tor stream isolation (default: %u)", DEFAULT_PROXYRANDOMIZE), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-seednode=<ip>", "Connect to a node to retrieve peer addresses, and disconnect. This option can be specified multiple times to connect to multiple nodes.", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-timeout=<n>", strprintf("Specify connection timeout in milliseconds (minimum: 1, default: %d)", DEFAULT_CONNECT_TIMEOUT), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-torcontrol=<ip>:<port>", strprintf("Tor control port to use if onion listening enabled (default: %s)", DEFAULT_TOR_CONTROL), false, OptionsCategory::CONNECTION);
    m_args.AddArg("-torpassword=<pass>", "Tor control port password (default: empty)", false, OptionsCategory::CONNECTION);
#if USE_UPNP
    m_args.AddArg("-upnp", strprintf("Use UPnP to map the listening port (default: %u)", DEFAULT_UPNP), false, OptionsCategory::CONNECTION);
#else
    hidden_args.emplace_back("-upnp");
#endif
    m_args.AddArg("-whitebind=<addr>", "Bind to given address and whitelist peers connecting to it. Use [host]:port notation for IPv6", false, OptionsCategory::CONNECTION);
    m_args.AddArg("-whitelist=<IP address or network>", "Whitelist peers connecting from the given IP address (e.g. 1.2.3.4 or 2001:db8::1) or CIDR notated network (e.g. 1.2.3.0/24 or 2001:db8::/32). Can be specified multiple times."
        " Whitelisted peers cannot be DoS banned and their transactions are always relayed, even if they are already in the mempool, useful e.g. for a gateway."
        " Peers connecting to an onion bind (-bind=...=onion) are never whitelisted by this option, as their address is the Tor daemon's.", false, OptionsCategory::CONNECTION);

    wallet_init.AddWalletOptions(m_args);

#if ENABLE_ZMQ
    m_args.AddArg("-zmqpubhashblock=<address>", "Enable publish hash block in <address> (e.g. tcp://127.0.0.1:28332 or tcp://[::1]:28332)", false, OptionsCategory::ZMQ);
    m_args.AddArg("-zmqpubhashtx=<address>", "Enable publish hash transaction in <address> (e.g. tcp://127.0.0.1:28333 or tcp://[::1]:28333)", false, OptionsCategory::ZMQ);
    m_args.AddArg("-zmqpubrawblock=<address>", "Enable publish raw block in <address> (e.g. tcp://127.0.0.1:28334 or tcp://[::1]:28334)", false, OptionsCategory::ZMQ);
    m_args.AddArg("-zmqpubrawtx=<address>", "Enable publish raw transaction in <address> (e.g. tcp://127.0.0.1:28335 or tcp://[::1]:28335)", false, OptionsCategory::ZMQ);
#else
    hidden_args.emplace_back("-zmqpubhashblock=<address>");
    hidden_args.emplace_back("-zmqpubhashtx=<address>");
    hidden_args.emplace_back("-zmqpubrawblock=<address>");
    hidden_args.emplace_back("-zmqpubrawtx=<address>");
#endif

    m_args.AddArg("-checkblocks=<n>", strprintf("How many blocks to check at startup (default: %u, 0 = all)", DEFAULT_CHECKBLOCKS), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-checklevel=<n>", strprintf("How thorough the block verification of -checkblocks is (0-4, default: %u)", DEFAULT_CHECKLEVEL), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-checkblockindex", strprintf("Do a full consistency check for mapBlockIndex, setBlockIndexCandidates, the active chain and mapBlocksUnlinked occasionally. (default: %u)", defaultChainParams->DefaultConsistencyChecks()), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-checkmempool=<n>", strprintf("Run checks every <n> transactions (default: %u)", defaultChainParams->DefaultConsistencyChecks()), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-checkpoints", strprintf("Disable expensive verification for known chain history (default: %u)", DEFAULT_CHECKPOINTS_ENABLED), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-deprecatedrpc=<method>", "Allows deprecated RPC method(s) to be used", true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-dropmessagestest=<n>", "Randomly drop 1 of every <n> network messages", true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-stopafterblockimport", strprintf("Stop running after importing blocks from disk (default: %u)", DEFAULT_STOPAFTERBLOCKIMPORT), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-stopatheight", strprintf("Stop running after reaching the given height in the main chain (default: %u)", DEFAULT_STOPATHEIGHT), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-limitancestorcount=<n>", strprintf("Do not accept transactions if number of in-mempool ancestors is <n> or more (default: %u)", DEFAULT_ANCESTOR_LIMIT), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-limitancestorsize=<n>", strprintf("Do not accept transactions whose size with all in-mempool ancestors exceeds <n> kilobytes (default: %u)", DEFAULT_ANCESTOR_SIZE_LIMIT), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-limitdescendantcount=<n>", strprintf("Do not accept transactions if any ancestor would have <n> or more in-mempool descendants (default: %u)", DEFAULT_DESCENDANT_LIMIT), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-limitdescendantsize=<n>", strprintf("Do not accept transactions if any ancestor would have more than <n> kilobytes of in-mempool descendants (default: %u).", DEFAULT_DESCENDANT_SIZE_LIMIT), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-addrmantest", "Allows to test address relay on localhost", true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-debug=<category>", "Output debugging information (default: -nodebug, supplying <category> is optional). "
        "If <category> is not supplied or if <category> = 1, output all debugging information. <category> can be: " + ListLogCategories() + ".", false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-debugexclude=<category>", strprintf("Exclude debugging information for a category. Can be used in conjunction with -debug=1 to output debug logs for all categories except one or more specified categories."), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-help-debug", "Show all debugging options (usage: --help -help-debug)", false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-logips", strprintf("Include IP addresses in debug output (default: %u)", DEFAULT_LOGIPS), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-loglevel=<level>|<category>:<level>", strprintf("Set the global or per-category severity level for logging categories enabled with the -debug configuration option or the logging RPC. Possible values are %s (default=%s). The following levels are always logged: error, warning, info. If <category>:<level> is supplied, the setting will override the global one and may be specified multiple times to set multiple category-specific levels. <category> can be: %s.", BCLog::Logger::LogLevelsString(), BCLog::Logger::LogLevelToStr(BCLog::DEFAULT_LOG_LEVEL), ListLogCategories()), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-loglevelalways", strprintf("Always prepend a category and level (default: %u)", DEFAULT_LOGLEVELALWAYS), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-logratelimit", strprintf("Apply rate limiting to unconditional logging to mitigate disk-filling attacks (default: %u)", BCLog::DEFAULT_LOGRATELIMIT), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-logsourcelocations", strprintf("Prepend debug output with name of the originating source location (source file, line number and function name) (default: %u)", DEFAULT_LOGSOURCELOCATIONS), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-logthreadnames", strprintf("Prepend debug output with name of the originating thread (default: %u)", DEFAULT_LOGTHREADNAMES), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-logtimestamps", strprintf("Prepend debug output with timestamp (default: %u)", DEFAULT_LOGTIMESTAMPS), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-logtimemicros", strprintf("Add microsecond precision to debug timestamps (default: %u)", DEFAULT_LOGTIMEMICROS), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-mocktime=<n>", "Replace actual time with <n> seconds since epoch (default: 0)", true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-maxsigcachesize=<n>", strprintf("Limit sum of signature cache and script execution cache sizes to <n> MiB (default: %u)", DEFAULT_MAX_SIG_CACHE_SIZE), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-maxtipage=<n>", strprintf("Maximum tip age in seconds to consider node in initial block download (default: %u)", DEFAULT_MAX_TIP_AGE), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-printpriority", strprintf("Log transaction fee per kB when mining blocks (default: %u)", DEFAULT_PRINTPRIORITY), true, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-printtoconsole", "Send trace/debug info to console (default: 1 when no -daemon. To disable logging to file, set -nodebuglogfile)", false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-shrinkdebugfile", "Shrink debug.log file on client startup (default: 1 when no -debug)", false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-uacomment=<cmt>", "Append comment to the user agent string", false, OptionsCategory::DEBUG_TEST);

    SetupFederationParamsOptions(m_args);

    m_args.AddArg("-incrementalrelayfee=<amt>", strprintf("Fee rate (in %s/kB) used to define cost of relay, used for mempool limiting and BIP 125 replacement. (default: %s)", CURRENCY_UNIT, FormatMoney(DEFAULT_INCREMENTAL_RELAY_FEE)), true, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-dustrelayfee=<amt>", strprintf("Fee rate (in %s/kB) used to defined dust, the value of an output such that it will cost more than its value in fees at this fee rate to spend it. (default: %s)", CURRENCY_UNIT, FormatMoney(DUST_RELAY_TX_FEE)), true, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-bytespersigop", strprintf("Equivalent bytes per sigop in transactions for relay and mining (default: %u)", DEFAULT_BYTES_PER_SIGOP), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-datacarrier", strprintf("Relay and mine data carrier transactions (default: %u)", DEFAULT_ACCEPT_DATACARRIER), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-datacarriersize", strprintf("Maximum size of data in data carrier transactions we relay and mine (default: %u)", MAX_OP_RETURN_RELAY), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-datacarriermultiple", strprintf("Allow more than one OP_RETURN and data in a data carrier transactions. (default: false)"), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-mempoolreplacement", strprintf("Enable transaction replacement in the memory pool (default: %u)", DEFAULT_ENABLE_REPLACEMENT), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxreplacementcandidates=<n>", strprintf("Do not accept a replacement that would evict more than <n> mempool transactions (default: %u)", DEFAULT_MAX_REPLACEMENT_CANDIDATES), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxstandardtxsize=<n>", strprintf("Maximum size in bytes of transactions we relay and mine, capped at the block size limit (default: %u)", DEFAULT_MAX_STANDARD_TX_SIZE), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-minstandardtxsize=<n>", strprintf("Minimum size in bytes of transactions we relay and mine; must not exceed -maxstandardtxsize capped at the block size limit (default: %u)", DEFAULT_MIN_STANDARD_TX_SIZE), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxscriptsigsize=<n>", strprintf("Maximum size in bytes of a scriptSig in transactions we relay and mine (default: %u)", DEFAULT_MAX_SCRIPTSIG_SIZE), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxbaremultisigkeys=<n>", strprintf("Maximum number of keys in a bare multisig output we relay and mine (1 to %d, default: %u)", ConsensusConstants::MAX_PUBKEYS_PER_MULTISIG, DEFAULT_MAX_BAREMULTISIG_KEYS), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxp2shsigops=<n>", strprintf("Maximum number of signature operations in a P2SH redeem script we relay and mine (default: %u)", DEFAULT_MAX_P2SH_SIGOPS), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxpackagecount=<n>", strprintf("Maximum number of transactions in a package (default: %u)", DEFAULT_MAX_PACKAGE_COUNT), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-maxtxfee=<amt>", strprintf("Maximum total fees (in %s) of a single transaction: those the wallet creates, and those sendrawtransaction, testmempoolaccept and submitpackage accept unless allowhighfees is set (default: %s)",
        CURRENCY_UNIT, FormatMoney(DEFAULT_TRANSACTION_MAXFEE)), false, OptionsCategory::DEBUG_TEST);
    m_args.AddArg("-minrelaytxfee=<amt>", strprintf("Fees (in %s/kB) smaller than this are considered zero fee for relaying, mining and transaction creation (default: %s)",
        CURRENCY_UNIT, FormatMoney(DEFAULT_MIN_RELAY_TX_FEE)), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-whitelistforcerelay", strprintf("Force relay of transactions from whitelisted peers even if they violate local relay policy (default: %d)", DEFAULT_WHITELISTFORCERELAY), false, OptionsCategory::NODE_RELAY);
    m_args.AddArg("-whitelistrelay", strprintf("Accept relayed transactions received from whitelisted peers even when not relaying transactions (default: %d)", DEFAULT_WHITELISTRELAY), false, OptionsCategory::NODE_RELAY);


    m_args.AddArg("-blockmintxfee=<amt>", strprintf("Set lowest fee rate (in %s/kB) for transactions to be included in block creation. (default: %s)", CURRENCY_UNIT, FormatMoney(DEFAULT_BLOCK_MIN_TX_FEE)), false, OptionsCategory::BLOCK_CREATION);
    m_args.AddArg("-blockfeatures=<n>", "Override block features to test forking scenarios", true, OptionsCategory::BLOCK_CREATION);
    m_args.AddArg("-blockmaxsize=<n>", strprintf("Set maximum block size in bytes (default: %d)", DEFAULT_BLOCK_MAX_SIZE), false, OptionsCategory::BLOCK_CREATION);

    m_args.AddArg("-rest", strprintf("Accept public REST requests (default: %u)", DEFAULT_REST_ENABLE), false, OptionsCategory::RPC);
    m_args.AddArg("-rpcallowip=<ip>", "Allow JSON-RPC connections from specified source. Valid for <ip> are a single IP (e.g. 1.2.3.4 or 2001:db8::1), a network/netmask (e.g. 1.2.3.4/255.255.255.0) or a network/CIDR (e.g. 1.2.3.4/24 or 2001:db8::/32). This option can be specified multiple times", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcauth=<userpw>", "Username and hashed password for JSON-RPC connections. The field <userpw> comes in the format: <USERNAME>:<SALT>$<HASH>. A canonical python script is included in share/rpcauth. The client then connects normally using the rpcuser=<USERNAME>/rpcpassword=<PASSWORD> pair of arguments. This option can be specified multiple times", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcbind=<addr>[:port]", "Bind to given address to listen for JSON-RPC connections. This option is ignored unless -rpcallowip is also passed. Port is optional and overrides -rpcport. Use [host]:port notation for IPv6. This option can be specified multiple times (default: 127.0.0.1 and ::1 i.e., localhost, or if -rpcallowip has been specified, 0.0.0.0 and :: i.e., all addresses)", false, OptionsCategory::RPC);
    m_args.AddArg("-rpccookiefile=<loc>", "Location of the auth cookie. Relative paths will be prefixed by a net-specific datadir location. (default: data dir)", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcpassword=<pw>", "Password for JSON-RPC connections", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcport=<port>", strprintf("Listen for JSON-RPC connections on <port> (default: %u)", defaultChainParams->GetRPCPort()), false, OptionsCategory::RPC);
    m_args.AddArg("-rpcservertimeout=<n>", strprintf("Timeout during HTTP requests (default: %d)", DEFAULT_HTTP_SERVER_TIMEOUT), true, OptionsCategory::RPC);
    m_args.AddArg("-rpcthreads=<n>", strprintf("Set the number of threads to service RPC calls (default: %d)", DEFAULT_HTTP_THREADS), false, OptionsCategory::RPC);
    m_args.AddArg("-rpcuser=<user>", "Username for JSON-RPC connections", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcwhitelist=<whitelist>", "Set a whitelist to filter incoming RPC calls for a specific user. The field <whitelist> comes in the format: <USERNAME>:<rpc 1>,<rpc 2>,...,<rpc n>. If multiple whitelists are set for a given user, they are set-intersected. See -rpcwhitelistdefault documentation for information on default whitelist behavior.", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcwhitelistdefault", "Sets default behavior for rpc whitelisting. Unless rpcwhitelistdefault is set to 0, if any -rpcwhitelist is set, the rpc server acts as if all rpc users are subject to empty-unless-otherwise-specified whitelists. If rpcwhitelistdefault is set to 1 and no -rpcwhitelist is set, rpc server acts as if all rpc users are subject to empty whitelists.", false, OptionsCategory::RPC);
    m_args.AddArg("-rpcworkqueue=<n>", strprintf("Set the depth of the work queue to service RPC calls (default: %d)", DEFAULT_HTTP_WORKQUEUE), true, OptionsCategory::RPC);
    m_args.AddArg("-server", "Accept command line and JSON-RPC commands", false, OptionsCategory::RPC);


#ifdef DEBUG
    m_args.AddArg("-acceptnonstdtxn", "Relay and mine \"non-standard\" transactions (dev only; default: false)", true, OptionsCategory::NODE_RELAY);
#endif

#if HAVE_DECL_DAEMON
    m_args.AddArg("-daemon", "Run in the background as a daemon and accept commands", false, OptionsCategory::OPTIONS);
#else
    hidden_args.emplace_back("-daemon");
#endif

    // Add the hidden options
    m_args.AddHiddenArgs(hidden_args);
}

bool NodeArgsManager::SelectNetwork(std::string& error)
{
    return NetworkSelection::Select(m_args, error);
}

bool NodeArgsManager::ParseFeeRate(const std::string& name, CAmount defaultFee, CFeeRate& fee_rate, std::string& error) const
{
    if (!m_args.IsArgSet("-" + name)) {
        fee_rate = CFeeRate(defaultFee);
        return true;
    }
    CAmount n = 0;
    if (!ParseMoney(m_args.GetArg("-" + name, ""), n)) {
        error = AmountErrMsg(name.c_str(), m_args.GetArg("-" + name, ""));
        return false;
    }
    fee_rate = CFeeRate(n);
    return true;
}

bool NodeArgsManager::ParseMinRelayTxFee(const CFeeRate& incrementalRelayFee, CFeeRate& min_relay_tx_fee, std::string& error) const
{
    if (m_args.IsArgSet("-minrelaytxfee")) {
        // High fee check is done when the wallet is created
        return ParseFeeRate("minrelaytxfee", DEFAULT_MIN_RELAY_TX_FEE, min_relay_tx_fee, error);
    }
    min_relay_tx_fee = CFeeRate(DEFAULT_MIN_RELAY_TX_FEE);
    if (incrementalRelayFee > min_relay_tx_fee) {
        // Allow only setting incrementalRelayFee to control both
        LogPrintf("Increasing minrelaytxfee to %s to match incrementalrelayfee\n", incrementalRelayFee.ToString());
        min_relay_tx_fee = incrementalRelayFee;
    }
    return true;
}

bool NodeArgsManager::ParseMaxTxFee(const CFeeRate& minRelayTxFee, CAmount& max_tx_fee, std::string& error) const
{
    if (!m_args.IsArgSet("-maxtxfee")) {
        max_tx_fee = DEFAULT_TRANSACTION_MAXFEE;
        return true;
    }
    if (!ParseMoney(m_args.GetArg("-maxtxfee", ""), max_tx_fee)) {
        error = AmountErrMsg("maxtxfee", m_args.GetArg("-maxtxfee", ""));
        return false;
    }
    // A lower limit would leave transactions stuck below the relay fee.
    if (CFeeRate(max_tx_fee, 1000) < minRelayTxFee) {
        error = strprintf(_("Invalid amount for -maxtxfee=<amount>: '%s' (must be at least the minrelay fee of %s to prevent stuck transactions)"),
                          m_args.GetArg("-maxtxfee", ""), minRelayTxFee.ToString());
        return false;
    }
    return true;
}

bool NodeArgsManager::ParseMaxDatacarrierBytes(uint32_t& max_datacarrier_bytes, std::string& error) const
{
    const int64_t nArg = m_args.GetArg("-datacarriersize", MAX_OP_RETURN_RELAY);
    if (nArg < 0) {
        error = _("-datacarriersize cannot be configured with a negative value.");
        return false;
    }
    if (nArg > std::numeric_limits<uint32_t>::max()) {
        error = _("-datacarriersize must be less than 4294967296.");
        return false;
    }
    max_datacarrier_bytes = static_cast<uint32_t>(nArg);
    return true;
}

bool NodeArgsManager::ParseAcceptNonStdTxn(bool& accept_non_std_txn, std::string& error) const
{
#ifdef DEBUG
    accept_non_std_txn = m_args.GetBoolArg("-acceptnonstdtxn", false);
    if (m_args.GetChainMode() == TAPYRUS_OP_MODE::PROD && accept_non_std_txn) {
        error = strprintf("acceptnonstdtxn is not supported for %s chain", TAPYRUS_MODES::GetChainName(TAPYRUS_OP_MODE::PROD));
        return false;
    }
#else
    accept_non_std_txn = false;
#endif
    return true;
}

bool NodeArgsManager::ParseEnableReplacement() const
{
    bool enableReplacement = m_args.GetBoolArg("-mempoolreplacement", DEFAULT_ENABLE_REPLACEMENT);
    if (!enableReplacement && m_args.IsArgSet("-mempoolreplacement")) {
        // Minimal effort at forwards compatibility
        std::string strReplacementModeList = m_args.GetArg("-mempoolreplacement", "");  // default is impossible
        std::vector<std::string> vstrReplacementModes;
        boost::split(vstrReplacementModes, strReplacementModeList, boost::is_any_of(","));
        enableReplacement = (std::find(vstrReplacementModes.begin(), vstrReplacementModes.end(), "fee") != vstrReplacementModes.end());
    }
    return enableReplacement;
}

template <typename T>
bool NodeArgsManager::ParseInRange(const std::string& name, int64_t defaultValue, int64_t min, int64_t max, T& value, std::string& error) const
{
    const int64_t arg = m_args.GetArg("-" + name, defaultValue);
    if (arg < min || arg > max) {
        error = strprintf("-%s value %d is out of range [%d, %d]", name, arg, min, max);
        return false;
    }
    value = static_cast<T>(arg);
    return true;
}

bool NodeArgsManager::BuildPolicyOptions(PolicySettings::Options& options, std::string& error) const
{
    constexpr int64_t UINT32_LIMIT{std::numeric_limits<uint32_t>::max()};
    if (!ParseFeeRate("incrementalrelayfee", DEFAULT_INCREMENTAL_RELAY_FEE, options.incrementalRelayFee, error) ||
        !ParseMinRelayTxFee(options.incrementalRelayFee, options.minRelayTxFee, error) ||
        // Feerate used to define dust. Shouldn't be changed lightly as old
        // implementations may inadvertently create non-standard transactions
        !ParseFeeRate("dustrelayfee", DUST_RELAY_TX_FEE, options.dustRelayFee, error) ||
        !ParseFeeRate("blockmintxfee", DEFAULT_BLOCK_MIN_TX_FEE, options.blockMinTxFee, error) ||
        !ParseMaxTxFee(options.minRelayTxFee, options.maxTxFee, error) ||
        !ParseInRange("bytespersigop", DEFAULT_BYTES_PER_SIGOP, 1, UINT32_LIMIT, options.bytesPerSigOp, error) ||
        !ParseMaxDatacarrierBytes(options.maxDatacarrierBytes, error) ||
        !ParseAcceptNonStdTxn(options.acceptNonStdTxn, error) ||
        !ParseInRange("maxorphantxsize", DEFAULT_MAX_ORPHAN_TX_SIZE, 0, UINT32_LIMIT, options.maxOrphanTxSize, error) ||
        !ParseInRange("maxstandardtxsize", DEFAULT_MAX_STANDARD_TX_SIZE, 1, UINT32_LIMIT, options.maxStandardTxSize, error) ||
        !ParseInRange("minstandardtxsize", DEFAULT_MIN_STANDARD_TX_SIZE, 0, options.maxStandardTxSize, options.minStandardTxSize, error) ||
        !ParseInRange("maxscriptsigsize", DEFAULT_MAX_SCRIPTSIG_SIZE, 0, UINT32_LIMIT, options.maxScriptSigSize, error) ||
        !ParseInRange("maxbaremultisigkeys", DEFAULT_MAX_BAREMULTISIG_KEYS, 1, ConsensusConstants::MAX_PUBKEYS_PER_MULTISIG, options.maxBareMultisigKeys, error) ||
        !ParseInRange("maxp2shsigops", DEFAULT_MAX_P2SH_SIGOPS, 0, UINT32_LIMIT, options.maxP2shSigOps, error) ||
        !ParseInRange("maxreplacementcandidates", DEFAULT_MAX_REPLACEMENT_CANDIDATES, 0, UINT32_LIMIT, options.maxReplacementCandidates, error) ||
        !ParseInRange("orphanexpiry", DEFAULT_ORPHAN_TX_EXPIRE_TIME, ORPHAN_TX_EXPIRE_INTERVAL, UINT32_LIMIT, options.orphanExpiry, error) ||
        !ParseInRange("maxpackagecount", DEFAULT_MAX_PACKAGE_COUNT, 1, UINT32_LIMIT, options.maxPackageCount, error)) {
        return false;
    }
    options.acceptDatacarrier = m_args.GetBoolArg("-datacarrier", options.acceptDatacarrier);
    options.acceptMultipleDatacarrier = m_args.GetBoolArg("-datacarriermultiple", options.acceptMultipleDatacarrier);
    options.enableReplacement = ParseEnableReplacement();
    options.persistMempool = m_args.GetBoolArg("-persistmempool", options.persistMempool);
    options.ancestorLimit = m_args.GetArg("-limitancestorcount", DEFAULT_ANCESTOR_LIMIT);
    options.ancestorSizeLimit = m_args.GetArg("-limitancestorsize", DEFAULT_ANCESTOR_SIZE_LIMIT) * 1000;
    options.descendantLimit = m_args.GetArg("-limitdescendantcount", DEFAULT_DESCENDANT_LIMIT);
    options.descendantSizeLimit = m_args.GetArg("-limitdescendantsize", DEFAULT_DESCENDANT_SIZE_LIMIT) * 1000;
    options.maxOrphanTx = static_cast<uint32_t>(std::max<int64_t>(0, m_args.GetArg("-maxorphantx", DEFAULT_MAX_ORPHAN_TRANSACTIONS)));
    options.blockReconstructionExtraTxn = m_args.GetArg("-blockreconstructionextratxn", options.blockReconstructionExtraTxn);
    options.feeFilter = m_args.GetBoolArg("-feefilter", options.feeFilter);
    options.whitelistRelay = m_args.GetBoolArg("-whitelistrelay", options.whitelistRelay);
    options.whitelistForceRelay = m_args.GetBoolArg("-whitelistforcerelay", options.whitelistForceRelay);
    options.blockMaxSize = static_cast<uint32_t>(m_args.GetArg("-blockmaxsize", DEFAULT_BLOCK_MAX_SIZE));
    // -dev only: lets tests mine blocks with other features to test forking scenarios
    if (m_args.GetChainMode() == TAPYRUS_OP_MODE::DEV) {
        options.blockFeatures = static_cast<int32_t>(m_args.GetArg("-blockfeatures", ConsensusConstants::TAPYRUS_BLOCK_FEATURES));
    }
    options.printPriority = m_args.GetBoolArg("-printpriority", options.printPriority);
    return true;
}

CacheSettings::Options NodeArgsManager::BuildCacheOptions() const
{
    CacheSettings::Options options;
    options.dbCacheMiB = m_args.GetArg("-dbcache", options.dbCacheMiB);
    options.txIndex = m_args.GetBoolArg("-txindex", options.txIndex);
    options.maxSigCacheMiB = m_args.GetArg("-maxsigcachesize", options.maxSigCacheMiB);
    return options;
}

int32_t NodeArgsManager::ParseScriptCheckThreads() const
{
    // -par=0 means autodetect, but nScriptCheckThreads==0 means no concurrency
    int64_t threads = m_args.GetArg("-par", DEFAULT_SCRIPTCHECK_THREADS);
    if (threads <= 0)
        threads += GetNumCores();
    if (threads <= 1)
        threads = 0;
    else if (threads > MAX_SCRIPTCHECK_THREADS)
        threads = MAX_SCRIPTCHECK_THREADS;
    return static_cast<int32_t>(threads);
}

ChainstateManager::Options NodeArgsManager::BuildChainstateOptions(bool default_consistency_checks, uint64_t coin_cache_usage) const
{
    ChainstateManager::Options options;
    options.fReindexChainState = m_args.GetBoolArg("-reindex-chainstate", options.fReindexChainState);
    options.fReloadXField = m_args.GetBoolArg("-reloadxfield", options.fReloadXField);
    options.fCheckBlockIndex = m_args.GetBoolArg("-checkblockindex", default_consistency_checks);
    options.fCheckpointsEnabled = m_args.GetBoolArg("-checkpoints", options.fCheckpointsEnabled);
    options.hashAssumeValid = uint256S(m_args.GetArg("-assumevalid", ""));
    options.nMaxTipAge = m_args.GetArg("-maxtipage", options.nMaxTipAge);
    options.nScriptCheckThreads = ParseScriptCheckThreads();
    options.nCoinCacheUsage = coin_cache_usage;
    options.nStopAtHeight = m_args.GetArg("-stopatheight", options.nStopAtHeight);
    options.nCheckBlocks = m_args.GetArg("-checkblocks", options.nCheckBlocks);
    options.nCheckLevel = m_args.GetArg("-checklevel", options.nCheckLevel);
    options.db_options.force_compact = m_args.GetBoolArg("-forcecompactdb", options.db_options.force_compact);
    options.coins_view_options.batch_write_bytes = m_args.GetArg("-dbbatchsize", options.coins_view_options.batch_write_bytes);
    options.coins_view_options.simulate_crash_ratio = m_args.GetArg("-dbcrashratio", options.coins_view_options.simulate_crash_ratio);
    return options;
}

bool NodeArgsManager::ParsePruneTarget(uint64_t& prune_target, std::string& error) const
{
    // block pruning; get the amount of disk space (in MiB) to allot for block & undo files
    const int64_t nPruneArg = m_args.GetArg("-prune", 0);
    if (nPruneArg < 0) {
        error = _("Prune cannot be configured with a negative value.");
        return false;
    }
    if (nPruneArg == 1) {  // manual pruning: -prune=1
        LogPrintf("Block pruning enabled.  Use RPC call pruneblockchain(height) to manually prune block and undo files.\n");
        prune_target = std::numeric_limits<uint64_t>::max();
        return true;
    }
    prune_target = static_cast<uint64_t>(nPruneArg) * 1024 * 1024;
    if (prune_target) {
        if (prune_target < BlockFileManager::MIN_DISK_SPACE_FOR_BLOCK_FILES) {
            error = strprintf(_("Prune configured below the minimum of %d MiB.  Please use a higher number."), BlockFileManager::MIN_DISK_SPACE_FOR_BLOCK_FILES / 1024 / 1024);
            return false;
        }
        LogPrintf("Prune configured to target %uMiB on disk for block and undo files.\n", prune_target / 1024 / 1024);
    }
    return true;
}

bool NodeArgsManager::BuildBlockFileOptions(uint32_t prune_after_height, BlockFileManager::Options& options, std::string& error) const
{
    if (!ParsePruneTarget(options.nPruneTarget, error)) return false;
    options.fPruneMode = options.nPruneTarget != 0;
    options.nPruneAfterHeight = prune_after_height;
    options.blocksDir = FederationParams().Paths().BlocksDir();
    options.dataDir = FederationParams().Paths().NetDataDir();
    return true;
}

bool NodeArgsManager::BuildMempoolOptions(bool default_consistency_checks, CTxMemPool::Options& options, std::string& error) const
{
    options.check_ratio = std::min<int32_t>(std::max<int32_t>(m_args.GetArg("-checkmempool", default_consistency_checks ? 1 : 0), 0), 1000000);
    options.expiry = m_args.GetArg("-mempoolexpiry", DEFAULT_MEMPOOL_EXPIRY) * 60 * 60;
    const int64_t nMempoolSizeMax = m_args.GetArg("-maxmempool", DEFAULT_MAX_MEMPOOL_SIZE) * 1000000;
    const int64_t nMempoolSizeMin = m_args.GetArg("-limitdescendantsize", DEFAULT_DESCENDANT_SIZE_LIMIT) * 1000 * 40;
    if (nMempoolSizeMax < 0 || nMempoolSizeMax < nMempoolSizeMin) {
        error = strprintf(_("-maxmempool must be at least %d MB"), std::ceil(nMempoolSizeMin / 1000000.0));
        return false;
    }
    options.max_size = nMempoolSizeMax;
    return true;
}

void NodeArgsManager::InterpretParameters()
{
    // when specifying an explicit binding address, you want to listen on it
    // even when -connect or -proxy is specified
    if (m_args.IsArgSet("-bind")) {
        if (m_args.SoftSetBoolArg("-listen", true))
            LogPrintf("%s: parameter interaction: -bind set -> setting -listen=1\n", __func__);
    }
    if (m_args.IsArgSet("-whitebind")) {
        if (m_args.SoftSetBoolArg("-listen", true))
            LogPrintf("%s: parameter interaction: -whitebind set -> setting -listen=1\n", __func__);
    }

    if (m_args.IsArgSet("-connect")) {
        // when only connecting to trusted nodes, do not seed via DNS, or listen by default
        if (m_args.SoftSetBoolArg("-dnsseed", false))
            LogPrintf("%s: parameter interaction: -connect set -> setting -dnsseed=0\n", __func__);
        if (m_args.SoftSetBoolArg("-listen", false))
            LogPrintf("%s: parameter interaction: -connect set -> setting -listen=0\n", __func__);
    }

    if (m_args.IsArgSet("-proxy")) {
        // to protect privacy, do not listen by default if a default proxy server is specified
        if (m_args.SoftSetBoolArg("-listen", false))
            LogPrintf("%s: parameter interaction: -proxy set -> setting -listen=0\n", __func__);
        // to protect privacy, do not use UPNP when a proxy is set. The user may still specify -listen=1
        // to listen locally, so don't rely on this happening through -listen below.
        if (m_args.SoftSetBoolArg("-upnp", false))
            LogPrintf("%s: parameter interaction: -proxy set -> setting -upnp=0\n", __func__);
        // to protect privacy, do not discover addresses by default
        if (m_args.SoftSetBoolArg("-discover", false))
            LogPrintf("%s: parameter interaction: -proxy set -> setting -discover=0\n", __func__);
    }

    if (!m_args.GetBoolArg("-listen", DEFAULT_LISTEN)) {
        // do not map ports or try to retrieve public IP when not listening (pointless)
        if (m_args.SoftSetBoolArg("-upnp", false))
            LogPrintf("%s: parameter interaction: -listen=0 -> setting -upnp=0\n", __func__);
        if (m_args.SoftSetBoolArg("-discover", false))
            LogPrintf("%s: parameter interaction: -listen=0 -> setting -discover=0\n", __func__);
        if (m_args.SoftSetBoolArg("-listenonion", false))
            LogPrintf("%s: parameter interaction: -listen=0 -> setting -listenonion=0\n", __func__);
    }

    if (m_args.IsArgSet("-externalip")) {
        // if an explicit public IP is specified, do not try to find others
        if (m_args.SoftSetBoolArg("-discover", false))
            LogPrintf("%s: parameter interaction: -externalip set -> setting -discover=0\n", __func__);
    }

    // disable whitelistrelay in blocksonly mode
    if (m_args.GetBoolArg("-blocksonly", DEFAULT_BLOCKSONLY)) {
        if (m_args.SoftSetBoolArg("-whitelistrelay", false))
            LogPrintf("%s: parameter interaction: -blocksonly=1 -> setting -whitelistrelay=0\n", __func__);
    }

    // Forcing relay from whitelisted hosts implies we will accept relays from them in the first place.
    if (m_args.GetBoolArg("-whitelistforcerelay", DEFAULT_WHITELISTFORCERELAY)) {
        if (m_args.SoftSetBoolArg("-whitelistrelay", true))
            LogPrintf("%s: parameter interaction: -whitelistforcerelay=1 -> setting -whitelistrelay=1\n", __func__);
    }

#if ENABLE_WALLET
    if (m_args.GetBoolArg("-disablewallet", DEFAULT_DISABLE_WALLET)) {
        for (const std::string& wallet : m_args.GetArgs("-wallet")) {
            LogPrintf("%s: parameter interaction: -disablewallet -> ignoring -wallet=%s\n", __func__, wallet);
        }
    } else {
        // With no -wallet, the default wallet loads.
        m_args.SoftSetArg("-wallet", "");

        if (m_args.GetBoolArg("-blocksonly", DEFAULT_BLOCKSONLY) && m_args.SoftSetBoolArg("-walletbroadcast", false)) {
            LogPrintf("%s: parameter interaction: -blocksonly=1 -> setting -walletbroadcast=0\n", __func__);
        }
        // Rewrite just private keys: rescan to find transactions
        if (m_args.GetBoolArg("-salvagewallet", false) && m_args.SoftSetBoolArg("-rescan", true)) {
            LogPrintf("%s: parameter interaction: -salvagewallet=1 -> setting -rescan=1\n", __func__);
        }
        if (m_args.GetBoolArg("-zapwallettxes", false)) {
            // -zapwallettxes implies dropping the mempool on startup
            if (m_args.SoftSetBoolArg("-persistmempool", false)) {
                LogPrintf("%s: parameter interaction: -zapwallettxes enabled -> setting -persistmempool=0\n", __func__);
            }
            // -zapwallettxes implies a rescan
            if (m_args.SoftSetBoolArg("-rescan", true)) {
                LogPrintf("%s: parameter interaction: -zapwallettxes enabled -> setting -rescan=1\n", __func__);
            }
        }
    }
#endif

    // Warn if network-specific options (-addnode, -connect, etc) are
    // specified in default section of config file, but not overridden
    // on the command line or in this network's section of the config file.
    m_args.WarnForSectionOnlyArgs();
}

bool NodeArgsManager::CheckParameters(std::string& error) const
{
    if (!fs::is_directory(FederationParams().Paths().BlocksDir())) {
        error = strprintf(_("Specified blocks directory \"%s\" does not exist."), m_args.GetArg("-blocksdir", "").c_str());
        return false;
    }

    // if using block pruning, then disallow txindex
    if (m_args.GetArg("-prune", 0)) {
        if (m_args.GetBoolArg("-txindex", DEFAULT_TXINDEX)) {
            error = _("Prune mode is incompatible with -txindex.");
            return false;
        }
    }

    // -bind and -whitebind can't be set when not listening
    const size_t nUserBind = m_args.GetArgs("-bind").size() + m_args.GetArgs("-whitebind").size();
    if (nUserBind != 0 && !m_args.GetBoolArg("-listen", DEFAULT_LISTEN)) {
        error = "Cannot set -bind or -whitebind together with -listen=0";
        return false;
    }

    // Check for -debugnet
    if (m_args.GetBoolArg("-debugnet", false))
        InitWarning(_("Unsupported argument -debugnet ignored, use -debug=net."));
    // Check for -socks - as this is a privacy risk to continue, exit here
    if (m_args.IsArgSet("-socks")) {
        error = _("Unsupported argument -socks found. Setting SOCKS version isn't possible anymore, only SOCKS5 proxies are supported.");
        return false;
    }
    // Check for -tor - as this is a privacy risk to continue, exit here
    if (m_args.GetBoolArg("-tor", false)) {
        error = _("Unsupported argument -tor found, use -onion.");
        return false;
    }

    if (m_args.GetBoolArg("-benchmark", false))
        InitWarning(_("Unsupported argument -benchmark ignored, use -debug=bench."));

    if (m_args.GetBoolArg("-whitelistalwaysrelay", false))
        InitWarning(_("Unsupported argument -whitelistalwaysrelay ignored, use -whitelistrelay and/or -whitelistforcerelay."));

    if (m_args.IsArgSet("-blockminsize"))
        InitWarning("Unsupported argument -blockminsize ignored.");

    if (!m_args.GetBoolArg("-dnsseed", true) && m_args.IsArgSet("-addseeder")) {
        error = "DNS seeding is disabled. But DNS seeders are configured in -addseeder.";
        return false;
    }

#if ENABLE_WALLET
    if (!m_args.GetBoolArg("-disablewallet", DEFAULT_DISABLE_WALLET)) {
        const bool is_multiwallet = m_args.GetArgs("-wallet").size() > 1;
        for (const char* single_wallet_option : {"-salvagewallet", "-zapwallettxes", "-upgradewallet"}) {
            if (is_multiwallet && m_args.GetBoolArg(single_wallet_option, false)) {
                error = strprintf("%s is only allowed with a single wallet file", single_wallet_option);
                return false;
            }
        }
        if (m_args.GetBoolArg("-sysperms", false)) {
            error = "-sysperms is not allowed in combination with enabled wallet functionality";
            return false;
        }
        if (m_args.GetArg("-prune", 0) && m_args.GetBoolArg("-rescan", false)) {
            error = _("Rescans are not possible in pruned mode. You will need to use -reindex which will download the whole blockchain again.");
            return false;
        }
    }
#endif

    return true;
}

BCLog::Logger::Options NodeArgsManager::BuildLoggingOptions() const
{
    BCLog::Logger::Options options;
    options.print_to_file = !m_args.IsArgNegated("-debuglogfile");
    if (m_args.IsArgSet("-shrinkdebugfile")) {
        options.shrink_debug_file = m_args.GetBoolArg("-shrinkdebugfile", false);
    }
    options.print_to_console = m_args.GetBoolArg("-printtoconsole", !m_args.GetBoolArg("-daemon", false));
    options.log_timestamps = m_args.GetBoolArg("-logtimestamps", options.log_timestamps);
    options.log_time_micros = m_args.GetBoolArg("-logtimemicros", options.log_time_micros);
    options.log_threadnames = m_args.GetBoolArg("-logthreadnames", options.log_threadnames);
    options.log_sourcelocations = m_args.GetBoolArg("-logsourcelocations", options.log_sourcelocations);
    options.always_print_category_level = m_args.GetBoolArg("-loglevelalways", options.always_print_category_level);
    options.log_ips = m_args.GetBoolArg("-logips", options.log_ips);
    options.rate_limit = m_args.GetBoolArg("-logratelimit", options.rate_limit);
    if (m_args.IsArgSet("-debug")) {
        options.debug_categories = m_args.GetArgs("-debug");
    }
    options.excluded_categories = m_args.GetArgs("-debugexclude");
    options.log_levels = m_args.GetArgs("-loglevel");
    return options;
}

NotificationHub::Options NodeArgsManager::BuildNotificationOptions() const
{
    NotificationHub::Options options;
    options.alert_notify = m_args.GetArg("-alertnotify", options.alert_notify);
    options.wallet_notify = m_args.GetArg("-walletnotify", options.wallet_notify);
    return options;
}

NodeArgsManager::ConnectionLimits NodeArgsManager::BuildConnectionLimits() const
{
    ConnectionLimits limits;
    limits.max_connections = m_args.GetArg("-maxconnections", DEFAULT_MAX_PEER_CONNECTIONS);
    limits.binds = m_args.GetArgs("-bind").size() + m_args.GetArgs("-whitebind").size();
    return limits;
}

std::optional<proxyType> NodeArgsManager::ParseProxy(const std::string& name, const std::string& value, bool name_lookup, std::string& error) const
{
    CService proxyAddr;
    if (!Lookup(value.c_str(), proxyAddr, 9050, name_lookup)) {
        error = strprintf(_("Invalid -%s address or hostname: '%s'"), name, value);
        return std::nullopt;
    }
    proxyType proxy(proxyAddr, m_args.GetBoolArg("-proxyrandomize", DEFAULT_PROXYRANDOMIZE));
    if (!proxy.IsValid()) {
        error = strprintf(_("Invalid -%s address or hostname: '%s'"), name, value);
        return std::nullopt;
    }
    return proxy;
}

bool NodeArgsManager::BuildNetOptions(NetOptions& options, std::string& error) const
{
    // sanitize comments per BIP-0014, format user agent and check total size
    std::vector<std::string> uacomments;
    for (const std::string& cmt : m_args.GetArgs("-uacomment")) {
        if (cmt != SanitizeString(cmt, SAFE_CHARS_UA_COMMENT)) {
            error = strprintf(_("User Agent comment (%s) contains unsafe characters."), cmt);
            return false;
        }
        uacomments.push_back(cmt);
    }
    options.sub_version = FormatSubVersion(PACKAGE_NAME, CLIENT_VERSION, uacomments);
    if (options.sub_version.size() > MAX_SUBVERSION_LENGTH) {
        error = strprintf(_("Total length of network version string (%i) exceeds maximum length (%i). Reduce the number or size of uacomments."),
            options.sub_version.size(), MAX_SUBVERSION_LENGTH);
        return false;
    }

    for (const std::string& snet : m_args.GetArgs("-onlynet")) {
        enum Network net = ParseNetwork(snet);
        if (net == NET_UNROUTABLE) {
            error = strprintf(_("Unknown network specified in -onlynet: '%s'"), snet);
            return false;
        }
        options.only_nets.insert(net);
    }

    // Check for host lookup allowed before parsing any network related parameters
    options.name_lookup = m_args.GetBoolArg("-dns", options.name_lookup);

    // -proxy sets a proxy for all outgoing network traffic
    // -noproxy (or -proxy=0) as well as the empty string can be used to not set a proxy, this is the default
    const std::string proxyArg = m_args.GetArg("-proxy", "");
    if (proxyArg != "" && proxyArg != "0") {
        options.proxy = ParseProxy("proxy", proxyArg, options.name_lookup, error);
        if (!options.proxy) return false;
    }

    // -onion can be used to set only a proxy for .onion, or override normal proxy for .onion addresses
    // -noonion (or -onion=0) disables connecting to .onion entirely
    // An empty string is used to not override the onion proxy (in which case it defaults to -proxy set above, or none)
    const std::string onionArg = m_args.GetArg("-onion", "");
    if (onionArg == "0") {
        options.onion_disabled = true;
    } else if (onionArg != "") {
        options.onion_proxy = ParseProxy("onion", onionArg, options.name_lookup, error);
        if (!options.onion_proxy) return false;
    }

    // see NodeArgsManager::InterpretParameters for more information about these
    options.listen = m_args.GetBoolArg("-listen", options.listen);
    options.discover = m_args.GetBoolArg("-discover", options.discover);
    options.relay_txes = !m_args.GetBoolArg("-blocksonly", DEFAULT_BLOCKSONLY);
    options.addrman_test = m_args.GetBoolArg("-addrmantest", options.addrman_test);
    options.peer_bloom_filters = m_args.GetBoolArg("-peerbloomfilters", options.peer_bloom_filters);
    options.upnp = m_args.GetBoolArg("-upnp", options.upnp);
    options.connect_timeout = m_args.GetArg("-timeout", options.connect_timeout);
    if (options.connect_timeout <= 0)
        options.connect_timeout = DEFAULT_CONNECT_TIMEOUT;

    if (!ParseInRange("port", Params().GetDefaultPort(), 1, std::numeric_limits<uint16_t>::max(), options.listen_port, error)) {
        return false;
    }
    for (const std::string& strAddr : m_args.GetArgs("-externalip")) {
        CService addrLocal;
        if (Lookup(strAddr.c_str(), addrLocal, options.listen_port, options.name_lookup) && addrLocal.IsValid()) {
            options.external_ips.push_back(addrLocal);
        } else {
            error = ResolveErrMsg("externalip", strAddr);
            return false;
        }
    }

    options.peerman.ban_score = m_args.GetArg("-banscore", options.peerman.ban_score);
    if (m_args.IsArgSet("-dropmessagestest")) {
        options.peerman.drop_messages_ratio = m_args.GetArg("-dropmessagestest", 0);
    }

    CConnman::Options& connOptions = options.connman;
    connOptions.nSendBufferMaxSize = 1000*m_args.GetArg("-maxsendbuffer", DEFAULT_MAXSENDBUFFER);
    connOptions.nReceiveFloodSize = 1000*m_args.GetArg("-maxreceivebuffer", DEFAULT_MAXRECEIVEBUFFER);
    connOptions.m_added_nodes = m_args.GetArgs("-addnode");
    connOptions.nMaxOutboundTimeframe = MAX_UPLOAD_TIMEFRAME;
    //unlimited unless -maxuploadtarget is set
    connOptions.nMaxOutboundLimit = 0;
    if (m_args.IsArgSet("-maxuploadtarget")) {
        connOptions.nMaxOutboundLimit = m_args.GetArg("-maxuploadtarget", DEFAULT_MAX_UPLOAD_TARGET)*1024*1024;
    }
    connOptions.default_ban_time = m_args.GetArg("-bantime", connOptions.default_ban_time);
    connOptions.dns_seed = m_args.GetBoolArg("-dnsseed", connOptions.dns_seed);
    connOptions.force_dns_seed = m_args.GetBoolArg("-forcednsseed", connOptions.force_dns_seed);

    // An int64_t sum, so -port=65535 leaves no default onion port rather than wrapping to 0.
    const int64_t default_onion_port = int64_t{options.listen_port} + 1;
    const std::string no_default_onion_port = strprintf(_("-port=%u leaves no port for an onion bind at the P2P port + 1. Give the onion bind its own port with -bind=<addr>:<port>=onion."), options.listen_port);
    for (const std::string& strBind : m_args.GetArgs("-bind")) {
        CService addrBind;
        const size_t suffix_pos = strBind.rfind('=');
        if (suffix_pos == std::string::npos) {
            if (!Lookup(strBind.c_str(), addrBind, options.listen_port, false)) {
                error = ResolveErrMsg("bind", strBind);
                return false;
            }
            connOptions.vBinds.push_back(addrBind);
        } else if (strBind.substr(suffix_pos + 1) == "onion") {
            if (!Lookup(strBind.substr(0, suffix_pos).c_str(), addrBind, 0, false)) {
                error = ResolveErrMsg("bind", strBind);
                return false;
            }
            if (addrBind.GetPort() == 0) {
                if (options.listen && default_onion_port > 65535) {
                    error = no_default_onion_port;
                    return false;
                }
                addrBind = CService(addrBind, static_cast<uint16_t>(default_onion_port));
            }
            connOptions.onion_binds.push_back(addrBind);
        } else {
            error = ResolveErrMsg("bind", strBind);
            return false;
        }
    }
    for (const std::string& strBind : m_args.GetArgs("-whitebind")) {
        CService addrBind;
        if (!Lookup(strBind.c_str(), addrBind, 0, false)) {
            error = ResolveErrMsg("whitebind", strBind);
            return false;
        }
        if (addrBind.GetPort() == 0) {
            error = strprintf(_("Need to specify a port with -whitebind: '%s'"), strBind);
            return false;
        }
        connOptions.vWhiteBinds.push_back(addrBind);
    }
    connOptions.bind_on_any = m_args.GetArgs("-bind").empty() && m_args.GetArgs("-whitebind").empty();

    // Tor forwards the onion service to the first onion bind. With no onion bind and no -bind, listen
    // for Tor on loopback at the P2P port + 1, so Tor inbound peers never share a port with clearnet ones.
    const bool listen_onion = m_args.GetBoolArg("-listenonion", DEFAULT_LISTEN_ONION);
    CService onion_service_target;
    bool onion_target_is_clearnet{false};
    if (!connOptions.onion_binds.empty()) {
        onion_service_target = connOptions.onion_binds.front();
    } else if (!connOptions.vBinds.empty()) {
        onion_service_target = connOptions.vBinds.front();
        onion_target_is_clearnet = true;
        if (listen_onion) {
            InitWarning(strprintf(_("No onion bind is given, so the Tor onion service forwards to the clearnet listener %s and its peers are not tagged as Tor. Add -bind=<addr>=onion to listen for them separately."), onion_service_target.ToStringIPPort()));
        }
    } else {
        if (options.listen && default_onion_port > 65535) {
            error = no_default_onion_port;
            return false;
        }
        struct in_addr loopback;
        loopback.s_addr = htonl(INADDR_LOOPBACK);
        onion_service_target = CService(loopback, static_cast<uint16_t>(default_onion_port));
        connOptions.onion_binds.push_back(onion_service_target);
    }
    if (listen_onion) connOptions.onion_service_target = onion_service_target;

    if (options.listen) {
        if (connOptions.vBinds.empty() && !connOptions.bind_on_any) {
            InitWarning(_("Every -bind is an onion bind, so clearnet peers can connect only to a -whitebind. Add -bind=<addr> to listen for them."));
        }
        // On some platforms both binds succeed, and clearnet peers on the shared port are then tagged as Tor.
        for (const CService& onion_bind : connOptions.onion_binds) {
            if (const CService* clearnet_bind = connOptions.FindClearnetBindOnPort(onion_bind)) {
                error = strprintf(_("The onion bind %s shares its port with the clearnet bind %s. Give the onion bind its own port."), onion_bind.ToStringIPPort(), clearnet_bind->ToStringIPPort());
                return false;
            }
        }
    }

    for (const auto& net : m_args.GetArgs("-whitelist")) {
        CSubNet subnet;
        LookupSubNet(net.c_str(), subnet);
        if (!subnet.IsValid()) {
            error = strprintf(_("Invalid netmask specified in -whitelist: '%s'"), net);
            return false;
        }
        connOptions.vWhitelistedRange.push_back(subnet);
    }

    TorControlOptions tor_control;
    tor_control.control = m_args.GetArg("-torcontrol", tor_control.control);
    tor_control.password = m_args.GetArg("-torpassword", tor_control.password);
    tor_control.onion_proxy_given = !onionArg.empty();
    tor_control.service_target = onion_service_target;

    // Tor connects to the node from its own address, so a -whitelist range covering it whitelists Tor
    // peers that arrive on a clearnet port. Refuse when -listenonion forwards to one; otherwise only a
    // Tor service set up by hand in torrc can, so only log it, as a common -whitelist=127.0.0.1 hits this on every start.
    if (options.listen) {
        std::vector<CNetAddr> tor_addrs;
        // The proxies init sets: -proxy for IPv4, and -onion, or else -proxy, for onion addresses.
        if (options.proxy) tor_addrs.push_back(options.proxy->proxy);
        if (options.onion_proxy) {
            tor_addrs.push_back(options.onion_proxy->proxy);
        } else if (options.proxy) {
            tor_addrs.push_back(options.proxy->proxy);
        }
        if (listen_onion) {
            tor_addrs.push_back(LookupNumeric("127.0.0.1"));
            tor_addrs.push_back(LookupNumeric("::1"));
            CService tor_control_addr;
            if (Lookup(tor_control.control.c_str(), tor_control_addr, 9051, options.name_lookup)) {
                tor_addrs.push_back(tor_control_addr);
            }
        }
        for (const CNetAddr& tor_addr : tor_addrs) {
            if (const CSubNet* range = connOptions.FindWhitelistedRange(tor_addr)) {
                if (listen_onion && onion_target_is_clearnet) {
                    error = strprintf(_("-whitelist=%s covers %s, an address Tor inbound peers can connect from, and the onion service forwards to the clearnet listener %s, so they would be whitelisted. Add an onion bind with -bind=<addr>=onion, narrow the range, or use -listenonion=0."), range->ToString(), tor_addr.ToString(), onion_service_target.ToStringIPPort());
                    return false;
                }
                LogPrintf("Warning: -whitelist=%s covers %s, an address Tor inbound peers can connect from. Peers on the onion bind are never whitelisted, so an onion service set up in torrc must forward to the onion bind, not to a clearnet port.\n", range->ToString(), tor_addr.ToString());
                break;
            }
        }
    }

    if (listen_onion) {
        if (connOptions.onion_binds.size() > 1) {
            InitWarning(strprintf(_("More than one onion bind address is provided. Using %s for the automatically created Tor onion service."), onion_service_target.ToStringIPPort()));
        }
        options.tor_control = tor_control;
    }

    connOptions.vSeedNodes = m_args.GetArgs("-seednode");

    // Initiate outbound connections unless connect=0
    connOptions.m_use_addrman_outgoing = !m_args.IsArgSet("-connect");
    if (!connOptions.m_use_addrman_outgoing) {
        const auto connect = m_args.GetArgs("-connect");
        if (connect.size() != 1 || connect[0] != "0") {
            connOptions.m_specified_outgoing = connect;
        }
    }
    return true;
}

std::string NodeArgsManager::ResolveErrMsg(const char* const optname, const std::string& strBind) const
{
    return strprintf(_("Cannot resolve -%s address: '%s'"), optname, strBind);
}

bool NodeArgsManager::BuildRPCOptions(RPCOptions& options, std::string& error) const
{
    options.server = m_args.GetBoolArg("-server", options.server);
    options.rest = m_args.GetBoolArg("-rest", options.rest);
    // The GUI's RPC console runs RPCs without the server.
    options.rpc.deprecated_rpcs = m_args.GetArgs("-deprecatedrpc");
    // The rest only matters, and is only checked, when the server runs.
    if (!options.server) return true;

    if (m_args.GetBoolArg("-rpcssl", false)) {
        error = "SSL mode for RPC (-rpcssl) is no longer supported.";
        return false;
    }
    HTTPServerOptions& http = options.http;
    if (!ParseInRange("rpcport", Params().GetRPCPort(), 1, std::numeric_limits<uint16_t>::max(), http.port, error)) {
        return false;
    }
    for (const std::string& strAllow : m_args.GetArgs("-rpcallowip")) {
        CSubNet subnet;
        LookupSubNet(strAllow.c_str(), subnet);
        if (!subnet.IsValid()) {
            error = strprintf("Invalid -rpcallowip subnet specification: %s. Valid are a single IP (e.g. 1.2.3.4), a network/netmask (e.g. 1.2.3.4/255.255.255.0) or a network/CIDR (e.g. 1.2.3.4/24).", strAllow);
            return false;
        }
        http.allow_subnets.push_back(subnet);
    }
    http.binds = m_args.GetArgs("-rpcbind");
    http.timeout = m_args.GetArg("-rpcservertimeout", http.timeout);
    http.work_queue_depth = m_args.GetArg("-rpcworkqueue", http.work_queue_depth);
    http.threads = m_args.GetArg("-rpcthreads", http.threads);

    HTTPRPCOptions& http_rpc = options.http_rpc;
    http_rpc.user = m_args.GetArg("-rpcuser", "");
    http_rpc.password = m_args.GetArg("-rpcpassword", "");
    http_rpc.auth = m_args.GetArgs("-rpcauth");
    http_rpc.whitelist = m_args.GetArgs("-rpcwhitelist");
    http_rpc.whitelist_default = m_args.GetBoolArg("-rpcwhitelistdefault", m_args.IsArgSet("-rpcwhitelist"));
    return true;
}

CZMQNotificationInterface::Options NodeArgsManager::BuildZMQOptions() const
{
    CZMQNotificationInterface::Options options;
    for (const char* type : {"pubhashblock", "pubhashtx", "pubrawblock", "pubrawtx"}) {
        const std::string arg{std::string{"-zmq"} + type};
        if (m_args.IsArgSet(arg)) options.publish_addresses[type] = m_args.GetArg(arg, "");
    }
    return options;
}

bool NodeArgsManager::ParseWalletFee(const std::string& name, std::optional<CAmount>& fee, std::string& error) const
{
    if (!m_args.IsArgSet("-" + name)) return true;
    CAmount amount = 0;
    if (!ParseMoney(m_args.GetArg("-" + name, ""), amount)) {
        error = AmountErrMsg(name.c_str(), m_args.GetArg("-" + name, ""));
        return false;
    }
    fee = amount;
    return true;
}

bool NodeArgsManager::BuildWalletOptions(WalletOptions& options, std::string& error) const
{
    options.disable_wallet = m_args.GetBoolArg("-disablewallet", options.disable_wallet);
    if (options.disable_wallet) return true;

    options.wallet_files = m_args.GetArgs("-wallet");
    if (m_args.IsArgSet("-walletdir")) {
        options.wallet_dir = m_args.GetArg("-walletdir", "");
    }
    options.salvage_wallet = m_args.GetBoolArg("-salvagewallet", options.salvage_wallet);
    options.zap_wallet_txes = m_args.GetBoolArg("-zapwallettxes", options.zap_wallet_txes);
    options.zap_keep_metadata = m_args.GetArg("-zapwallettxes", "1") != "2";
    if (m_args.IsArgSet("-upgradewallet")) {
        options.upgrade_wallet = m_args.GetBoolArg("-upgradewallet", false);
        options.upgrade_wallet_version = m_args.GetArg("-upgradewallet", 0);
    }
    if (m_args.IsArgSet("-usehd")) {
        options.use_hd = m_args.GetBoolArg("-usehd", true);
    }

    if (!ParseWalletFee("mintxfee", options.min_tx_fee, error)) return false;
    if (options.min_tx_fee && *options.min_tx_fee == 0) {
        error = AmountErrMsg("mintxfee", m_args.GetArg("-mintxfee", ""));
        return false;
    }
    if (!ParseWalletFee("fallbackfee", options.fallback_fee, error)) {
        error = strprintf(_("Invalid amount for -fallbackfee=<amount>: '%s'"), m_args.GetArg("-fallbackfee", ""));
        return false;
    }
    if (!ParseWalletFee("discardfee", options.discard_fee, error)) {
        error = strprintf(_("Invalid amount for -discardfee=<amount>: '%s'"), m_args.GetArg("-discardfee", ""));
        return false;
    }
    if (!ParseWalletFee("paytxfee", options.pay_tx_fee, error)) return false;

    options.confirm_target = m_args.GetArg("-txconfirmtarget", options.confirm_target);
    options.spend_zero_conf_change = m_args.GetBoolArg("-spendzeroconfchange", options.spend_zero_conf_change);
    options.signal_rbf = m_args.GetBoolArg("-walletrbf", options.signal_rbf);
    if (m_args.IsArgSet("-rescan")) {
        options.rescan = m_args.GetBoolArg("-rescan", false);
    }
    options.broadcast = m_args.GetBoolArg("-walletbroadcast", options.broadcast);
    options.keypool_size = m_args.GetArg("-keypool", options.keypool_size);
    options.reject_long_chains = m_args.GetBoolArg("-walletrejectlongchains", options.reject_long_chains);
    options.avoid_partial_spends = m_args.GetBoolArg("-avoidpartialspends", options.avoid_partial_spends);
    options.flush_wallet = m_args.GetBoolArg("-flushwallet", options.flush_wallet);
    options.priv_db = m_args.GetBoolArg("-privdb", options.priv_db);
    options.db_log_size = m_args.GetArg("-dblogsize", options.db_log_size);
    return true;
}

NodeArgsManager::StartupOptions NodeArgsManager::BuildStartupOptions() const
{
    StartupOptions options;
    options.sysperms = m_args.GetBoolArg("-sysperms", options.sysperms);
    options.mock_time = m_args.GetArg("-mocktime", options.mock_time);
    if (m_args.IsArgSet("-datadir") && !fs::path(m_args.GetArg("-datadir", "")).is_absolute()) {
        options.relative_data_dir = m_args.GetArg("-datadir", "");
    }
    options.reindex = m_args.GetBoolArg("-reindex", options.reindex);
    options.txindex = m_args.GetBoolArg("-txindex", options.txindex);
    for (const std::string& file : m_args.GetArgs("-loadblock")) {
        options.load_blocks.push_back(file);
    }
    options.stop_after_block_import = m_args.GetBoolArg("-stopafterblockimport", options.stop_after_block_import);
    options.block_notify = m_args.GetArg("-blocknotify", options.block_notify);
    return options;
}
