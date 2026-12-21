// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <tapyrus-config.h>

#include <nodeargsmanager.h>

#include <blockfilemanager.h>
#include <blockimporter.h>
#include <cachesettings.h>
#include <chainparams.h>
#include <chainstatemanager.h>
#include <clientversion.h>
#include <connman.h>
#include <consensusconstants.h>
#include <federationparams.h>
#include <filesystempaths.h>
#include <httpserver.h>
#include <httpservermanager.h>
#include <localaddress.h>
#include <logging.h>
#include <miner.h>
#include <net.h>
#include <net_processing.h>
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
#include <wallet/walletoptions.h>

#include <boost/algorithm/string.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

void NodeArgsManager::RegisterOptions()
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
    AddArg("-?", "Print this help message and exit", false, OptionsCategory::OPTIONS);
    AddArg("-version", "Print version and exit", false, OptionsCategory::OPTIONS);
    AddArg("-networkid=<id>", "Network Identifier, an unsigned number representing this tapyrus network. The range is from 1 to 4294967295.", false, OptionsCategory::OPTIONS);
    AddArg("-alertnotify=<cmd>", "Execute command when a relevant alert is received or we see a really long fork (%s in cmd is replaced by message)", false, OptionsCategory::OPTIONS);
    AddArg("-assumevalid=<hex>", "If this block is in the chain assume that it and its ancestors are valid and potentially skip their script verification (0 to verify all, default: 0)", false, OptionsCategory::OPTIONS);
    AddArg("-blocksdir=<dir>", "Specify blocks directory (default: <datadir>/blocks)", false, OptionsCategory::OPTIONS);
    AddArg("-blocknotify=<cmd>", "Execute command when the best block changes (%s in cmd is replaced by block hash)", false, OptionsCategory::OPTIONS);
    AddArg("-blockreconstructionextratxn=<n>", strprintf("Extra transactions to keep in memory for compact block reconstructions (default: %u)", DEFAULT_BLOCK_RECONSTRUCTION_EXTRA_TXN), false, OptionsCategory::OPTIONS);
    AddArg("-blocksonly", strprintf("Whether to operate in a blocks only mode (default: %u)", DEFAULT_BLOCKSONLY), true, OptionsCategory::OPTIONS);
    AddArg("-conf=<file>", strprintf("Specify configuration file. Relative paths will be prefixed by datadir location. (default: %s)", FileSystemPaths::DEFAULT_CONF_FILE), false, OptionsCategory::OPTIONS);
    AddArg("-datadir=<dir>", "Specify data directory", false, OptionsCategory::OPTIONS);
    AddArg("-dbbatchsize", strprintf("Maximum database write batch size in bytes (default: %u)", nDefaultDbBatchSize), true, OptionsCategory::OPTIONS);
    AddArg("-dbcache=<n>", strprintf("Set database cache size in megabytes (%d to %d, default: %d)", nMinDbCache, nMaxDbCache, nDefaultDbCache), false, OptionsCategory::OPTIONS);
    AddArg("-debuglogfile=<file>", strprintf("Specify location of debug log file. Relative paths will be prefixed by a net-specific datadir location. (-nodebuglogfile to disable; default: %s)", FileSystemPaths::DEFAULT_DEBUG_LOG_FILE), false, OptionsCategory::OPTIONS);
    AddArg("-feefilter", strprintf("Tell other nodes to filter invs to us by our mempool min fee (default: %u)", DEFAULT_FEEFILTER), true, OptionsCategory::OPTIONS);
    AddArg("-includeconf=<file>", "Specify additional configuration file, relative to the -datadir path (only useable from configuration file, not command line)", false, OptionsCategory::OPTIONS);
    AddArg("-loadblock=<file>", "Imports blocks from external blk000??.dat file on startup", false, OptionsCategory::OPTIONS);
    AddArg("-maxmempool=<n>", strprintf("Keep the transaction memory pool below <n> megabytes (default: %u)", DEFAULT_MAX_MEMPOOL_SIZE), false, OptionsCategory::OPTIONS);
    AddArg("-maxorphantx=<n>", strprintf("Keep at most <n> unconnectable transactions in memory (default: %u)", DEFAULT_MAX_ORPHAN_TRANSACTIONS), false, OptionsCategory::OPTIONS);
    AddArg("-maxorphantxsize=<n>", strprintf("Maximum size in bytes of an unconnectable transaction kept in memory, capped at -maxstandardtxsize; 0 keeps none (default: %u)", DEFAULT_MAX_ORPHAN_TX_SIZE), false, OptionsCategory::OPTIONS);
    AddArg("-mempoolexpiry=<n>", strprintf("Do not keep transactions in the mempool longer than <n> hours (default: %u)", DEFAULT_MEMPOOL_EXPIRY), false, OptionsCategory::OPTIONS);
    AddArg("-orphanexpiry=<n>", strprintf("Do not keep unconnectable transactions in memory longer than <n> seconds; expired ones are removed in sweeps up to %u seconds apart (at least %u, default: %u)", ORPHAN_TX_EXPIRE_INTERVAL, ORPHAN_TX_EXPIRE_INTERVAL, DEFAULT_ORPHAN_TX_EXPIRE_TIME), false, OptionsCategory::OPTIONS);
    AddArg("-par=<n>", strprintf("Set the number of script verification threads (%u to %d, 0 = auto, <0 = leave that many cores free, default: %d)",
        -GetNumCores(), MAX_SCRIPTCHECK_THREADS, DEFAULT_SCRIPTCHECK_THREADS), false, OptionsCategory::OPTIONS);
    AddArg("-persistmempool", strprintf("Whether to save the mempool on shutdown and load on restart (default: %u)", DEFAULT_PERSIST_MEMPOOL), false, OptionsCategory::OPTIONS);
#ifndef WIN32
    AddArg("-pid=<file>", strprintf("Specify pid file. Relative paths will be prefixed by a net-specific datadir location. (default: %s)", FileSystemPaths::DEFAULT_PID_FILE), false, OptionsCategory::OPTIONS);
#else
    hidden_args.emplace_back("-pid");
#endif
    AddArg("-prune=<n>", strprintf("Reduce storage requirements by enabling pruning (deleting) of old blocks. This allows the pruneblockchain RPC to be called to delete specific blocks, and enables automatic pruning of old blocks if a target size in MiB is provided. This mode is incompatible with -txindex and -rescan. "
            "Warning: Reverting this setting requires re-downloading the entire blockchain. "
            "(default: 0 = disable pruning blocks, 1 = allow manual pruning via RPC, >=%u = automatically prune block files to stay under the specified target size in MiB)", BlockFileManager::MIN_DISK_SPACE_FOR_BLOCK_FILES / 1024 / 1024), false, OptionsCategory::OPTIONS);
    AddArg("-reindex", "Rebuild chain state and block index from the blk*.dat files on disk", false, OptionsCategory::OPTIONS);
    AddArg("-reindex-chainstate", "Rebuild chain state from the currently indexed blocks", false, OptionsCategory::OPTIONS);
    // Deprecated: the xfield changes are rebuilt from the block headers at every start-up.
    hidden_args.emplace_back("-reloadxfield");
#ifndef WIN32
    AddArg("-sysperms", "Create new files with system default permissions, instead of umask 077 (only effective with disabled wallet functionality)", false, OptionsCategory::OPTIONS);
#else
    hidden_args.emplace_back("-sysperms");
#endif
    AddArg("-txindex", strprintf("Maintain a full transaction index, used by the getrawtransaction rpc call (default: %u)", DEFAULT_TXINDEX), false, OptionsCategory::OPTIONS);

    AddArg("-addnode=<ip[:port]>", "Add a node to connect to and attempt to keep the connection open (see the `addnode` RPC command help for more info). Use [host]:port notation for IPv6 (e.g. [2001:db8::1]:8383). This option can be specified multiple times to add multiple nodes.", false, OptionsCategory::CONNECTION);
    AddArg("-banscore=<n>", strprintf("Threshold for disconnecting and discouraging misbehaving peers (default: %u)", DEFAULT_BANSCORE_THRESHOLD), false, OptionsCategory::CONNECTION);
    AddArg("-bantime=<n>", strprintf("Default duration (in seconds) of manually configured bans (default: %u)", DEFAULT_BANTIME), false, OptionsCategory::CONNECTION);
    AddArg("-bind=<addr>[:<port>][=onion]", strprintf("Bind to given address and always listen on it (default: 0.0.0.0). Use [host]:port notation for IPv6. Append =onion to tag any incoming connections to that address and port as incoming Tor connections, which are never whitelisted by -whitelist (default: 127.0.0.1:%u=onion, dev: 127.0.0.1:%u=onion)", defaultChainParams->GetDefaultPort() + 1, devChainParams->GetDefaultPort() + 1), false, OptionsCategory::CONNECTION);
    AddArg("-connect=<ip[:port]>", "Connect only to the specified node; -noconnect disables automatic connections (the rules for this peer are the same as for -addnode). Use [host]:port notation for IPv6 (e.g. [2001:db8::1]:8383). This option can be specified multiple times to connect to multiple nodes.", false, OptionsCategory::CONNECTION);
    AddArg("-discover", "Discover own IP addresses (default: 1 when listening and no -externalip or -proxy)", false, OptionsCategory::CONNECTION);
    AddArg("-dns", strprintf("Allow DNS lookups for -addnode, -seednode and -connect (default: %u)", DEFAULT_NAME_LOOKUP), false, OptionsCategory::CONNECTION);
    AddArg("-dnsseed", "Query for peer addresses via DNS lookup, if low on addresses (default: 1 unless -connect used)", false, OptionsCategory::CONNECTION);
    AddArg("-addseeder=<ip>", "IP address of the dns seeder server to use", false, OptionsCategory::CONNECTION);
    AddArg("-externalip=<ip>", "Specify your own public address. Use bracket notation for IPv6 (e.g. [2001:db8::1])", false, OptionsCategory::CONNECTION);
    AddArg("-forcednsseed", strprintf("Always query for peer addresses via DNS lookup (default: %u)", DEFAULT_FORCEDNSSEED), false, OptionsCategory::CONNECTION);
    AddArg("-listen", "Accept connections from outside (default: 1 if no -proxy or -connect)", false, OptionsCategory::CONNECTION);
    AddArg("-listenonion", strprintf("Automatically create Tor hidden service (default: %d)", DEFAULT_LISTEN_ONION), false, OptionsCategory::CONNECTION);
    AddArg("-maxconnections=<n>", strprintf("Maintain at most <n> connections to peers (default: %u)", DEFAULT_MAX_PEER_CONNECTIONS), false, OptionsCategory::CONNECTION);
    AddArg("-maxreceivebuffer=<n>", strprintf("Maximum per-connection receive buffer, <n>*1000 bytes (default: %u)", DEFAULT_MAXRECEIVEBUFFER), false, OptionsCategory::CONNECTION);
    AddArg("-maxsendbuffer=<n>", strprintf("Maximum per-connection send buffer, <n>*1000 bytes (default: %u)", DEFAULT_MAXSENDBUFFER), false, OptionsCategory::CONNECTION);
    AddArg("-maxuploadtarget=<n>", strprintf("Tries to keep outbound traffic under the given target (in MiB per 24h), 0 = no limit (default: %d)", DEFAULT_MAX_UPLOAD_TARGET), false, OptionsCategory::CONNECTION);
    AddArg("-onion=<ip:port>", "Use separate SOCKS5 proxy to reach peers via Tor hidden services, set -noonion to disable (default: -proxy)", false, OptionsCategory::CONNECTION);
    AddArg("-onlynet=<net>", "Make outgoing connections only through network <net> (ipv4, ipv6 or onion). Incoming connections are not affected by this option. This option can be specified multiple times to allow multiple networks.", false, OptionsCategory::CONNECTION);
    AddArg("-peerbloomfilters", strprintf("Support filtering of blocks and transaction with bloom filters (default: %u)", DEFAULT_PEERBLOOMFILTERS), false, OptionsCategory::CONNECTION);
    AddArg("-port=<port>", strprintf("Listen for connections on <port> (default: %u)", defaultChainParams->GetDefaultPort()), false, OptionsCategory::CONNECTION);
    AddArg("-proxy=<ip:port>", "Connect through SOCKS5 proxy, set -noproxy to disable (default: disabled)", false, OptionsCategory::CONNECTION);
    AddArg("-proxyrandomize", strprintf("Randomize credentials for every proxy connection. This enables Tor stream isolation (default: %u)", DEFAULT_PROXYRANDOMIZE), false, OptionsCategory::CONNECTION);
    AddArg("-seednode=<ip>", "Connect to a node to retrieve peer addresses, and disconnect. This option can be specified multiple times to connect to multiple nodes.", false, OptionsCategory::CONNECTION);
    AddArg("-timeout=<n>", strprintf("Specify connection timeout in milliseconds (minimum: 1, default: %d)", DEFAULT_CONNECT_TIMEOUT), false, OptionsCategory::CONNECTION);
    AddArg("-torcontrol=<ip>:<port>", strprintf("Tor control port to use if onion listening enabled (default: %s)", DEFAULT_TOR_CONTROL), false, OptionsCategory::CONNECTION);
    AddArg("-torpassword=<pass>", "Tor control port password (default: empty)", false, OptionsCategory::CONNECTION, /*sensitive=*/true);
#if USE_UPNP
    AddArg("-upnp", strprintf("Use UPnP to map the listening port (default: %u)", DEFAULT_UPNP), false, OptionsCategory::CONNECTION);
#else
    hidden_args.emplace_back("-upnp");
#endif
    AddArg("-whitebind=<addr>", "Bind to given address and whitelist peers connecting to it. Use [host]:port notation for IPv6", false, OptionsCategory::CONNECTION);
    AddArg("-whitelist=<IP address or network>", "Whitelist peers connecting from the given IP address (e.g. 1.2.3.4 or 2001:db8::1) or CIDR notated network (e.g. 1.2.3.0/24 or 2001:db8::/32). Can be specified multiple times."
        " Whitelisted peers cannot be DoS banned and their transactions are always relayed, even if they are already in the mempool, useful e.g. for a gateway."
        " Peers connecting to an onion bind (-bind=...=onion) are never whitelisted by this option, as their address is the Tor daemon's.", false, OptionsCategory::CONNECTION);

#if ENABLE_ZMQ
    AddArg("-zmqpubhashblock=<address>", "Enable publish hash block in <address> (e.g. tcp://127.0.0.1:28332 or tcp://[::1]:28332)", false, OptionsCategory::ZMQ);
    AddArg("-zmqpubhashtx=<address>", "Enable publish hash transaction in <address> (e.g. tcp://127.0.0.1:28333 or tcp://[::1]:28333)", false, OptionsCategory::ZMQ);
    AddArg("-zmqpubrawblock=<address>", "Enable publish raw block in <address> (e.g. tcp://127.0.0.1:28334 or tcp://[::1]:28334)", false, OptionsCategory::ZMQ);
    AddArg("-zmqpubrawtx=<address>", "Enable publish raw transaction in <address> (e.g. tcp://127.0.0.1:28335 or tcp://[::1]:28335)", false, OptionsCategory::ZMQ);
#else
    hidden_args.emplace_back("-zmqpubhashblock=<address>");
    hidden_args.emplace_back("-zmqpubhashtx=<address>");
    hidden_args.emplace_back("-zmqpubrawblock=<address>");
    hidden_args.emplace_back("-zmqpubrawtx=<address>");
#endif

    AddArg("-checkblocks=<n>", strprintf("How many blocks to check at startup (default: %u, 0 = all)", DEFAULT_CHECKBLOCKS), true, OptionsCategory::DEBUG_TEST);
    AddArg("-checklevel=<n>", strprintf("How thorough the block verification of -checkblocks is (0-4, default: %u)", DEFAULT_CHECKLEVEL), true, OptionsCategory::DEBUG_TEST);
    AddArg("-checkblockindex", strprintf("Do a full consistency check for mapBlockIndex, setBlockIndexCandidates, the active chain and mapBlocksUnlinked occasionally. (default: %u)", defaultChainParams->DefaultConsistencyChecks()), true, OptionsCategory::DEBUG_TEST);
    AddArg("-checkmempool=<n>", strprintf("Run checks every <n> transactions (default: %u)", defaultChainParams->DefaultConsistencyChecks()), true, OptionsCategory::DEBUG_TEST);
    AddArg("-checkpoints", strprintf("Disable expensive verification for known chain history (default: %u)", DEFAULT_CHECKPOINTS_ENABLED), true, OptionsCategory::DEBUG_TEST);
    AddArg("-deprecatedrpc=<method>", "Allows deprecated RPC method(s) to be used", true, OptionsCategory::DEBUG_TEST);
    AddArg("-dropmessagestest=<n>", "Randomly drop 1 of every <n> network messages", true, OptionsCategory::DEBUG_TEST);
    AddArg("-stopafterblockimport", strprintf("Stop running after importing blocks from disk (default: %u)", BlockImporter::DEFAULT_STOP_AFTER_IMPORT), true, OptionsCategory::DEBUG_TEST);
    AddArg("-stopatheight", strprintf("Stop running after reaching the given height in the main chain (default: %u)", DEFAULT_STOPATHEIGHT), true, OptionsCategory::DEBUG_TEST);
    AddArg("-limitancestorcount=<n>", strprintf("Do not accept transactions if number of in-mempool ancestors is <n> or more (default: %u)", DEFAULT_ANCESTOR_LIMIT), true, OptionsCategory::DEBUG_TEST);
    AddArg("-limitancestorsize=<n>", strprintf("Do not accept transactions whose size with all in-mempool ancestors exceeds <n> kilobytes (default: %u)", DEFAULT_ANCESTOR_SIZE_LIMIT), true, OptionsCategory::DEBUG_TEST);
    AddArg("-limitdescendantcount=<n>", strprintf("Do not accept transactions if any ancestor would have <n> or more in-mempool descendants (default: %u)", DEFAULT_DESCENDANT_LIMIT), true, OptionsCategory::DEBUG_TEST);
    AddArg("-limitdescendantsize=<n>", strprintf("Do not accept transactions if any ancestor would have more than <n> kilobytes of in-mempool descendants (default: %u).", DEFAULT_DESCENDANT_SIZE_LIMIT), true, OptionsCategory::DEBUG_TEST);
    AddArg("-addrmantest", "Allows to test address relay on localhost", true, OptionsCategory::DEBUG_TEST);
    AddArg("-debug=<category>", "Output debugging information (default: -nodebug, supplying <category> is optional). "
        "If <category> is not supplied or if <category> = 1, output all debugging information. <category> can be: " + ListLogCategories() + ".", false, OptionsCategory::DEBUG_TEST);
    AddArg("-debugexclude=<category>", strprintf("Exclude debugging information for a category. Can be used in conjunction with -debug=1 to output debug logs for all categories except one or more specified categories."), false, OptionsCategory::DEBUG_TEST);
    AddArg("-help-debug", "Show all debugging options (usage: --help -help-debug)", false, OptionsCategory::DEBUG_TEST);
    AddArg("-logips", strprintf("Include IP addresses in debug output (default: %u)", DEFAULT_LOGIPS), false, OptionsCategory::DEBUG_TEST);
    AddArg("-loglevel=<level>|<category>:<level>", strprintf("Set the global or per-category severity level for logging categories enabled with the -debug configuration option or the logging RPC. Possible values are %s (default=%s). The following levels are always logged: error, warning, info. If <category>:<level> is supplied, the setting will override the global one and may be specified multiple times to set multiple category-specific levels. <category> can be: %s.", BCLog::Logger::LogLevelsString(), BCLog::Logger::LogLevelToStr(BCLog::DEFAULT_LOG_LEVEL), ListLogCategories()), true, OptionsCategory::DEBUG_TEST);
    AddArg("-loglevelalways", strprintf("Always prepend a category and level (default: %u)", DEFAULT_LOGLEVELALWAYS), false, OptionsCategory::DEBUG_TEST);
    AddArg("-logratelimit", strprintf("Apply rate limiting to unconditional logging to mitigate disk-filling attacks (default: %u)", BCLog::DEFAULT_LOGRATELIMIT), false, OptionsCategory::DEBUG_TEST);
    AddArg("-logsourcelocations", strprintf("Prepend debug output with name of the originating source location (source file, line number and function name) (default: %u)", DEFAULT_LOGSOURCELOCATIONS), false, OptionsCategory::DEBUG_TEST);
    AddArg("-logthreadnames", strprintf("Prepend debug output with name of the originating thread (default: %u)", DEFAULT_LOGTHREADNAMES), false, OptionsCategory::DEBUG_TEST);
    AddArg("-logtimestamps", strprintf("Prepend debug output with timestamp (default: %u)", DEFAULT_LOGTIMESTAMPS), false, OptionsCategory::DEBUG_TEST);
    AddArg("-logtimemicros", strprintf("Add microsecond precision to debug timestamps (default: %u)", DEFAULT_LOGTIMEMICROS), true, OptionsCategory::DEBUG_TEST);
    AddArg("-mocktime=<n>", "Replace actual time with <n> seconds since epoch (default: 0)", true, OptionsCategory::DEBUG_TEST);
    AddArg("-maxsigcachesize=<n>", strprintf("Limit sum of signature cache and script execution cache sizes to <n> MiB (default: %u)", DEFAULT_MAX_SIG_CACHE_SIZE), true, OptionsCategory::DEBUG_TEST);
    AddArg("-maxtipage=<n>", strprintf("Maximum tip age in seconds to consider node in initial block download (default: %u)", DEFAULT_MAX_TIP_AGE), true, OptionsCategory::DEBUG_TEST);
    AddArg("-printpriority", strprintf("Log transaction fee per kB when mining blocks (default: %u)", DEFAULT_PRINTPRIORITY), true, OptionsCategory::DEBUG_TEST);
    AddArg("-printtoconsole", "Send trace/debug info to console (default: 1 when no -daemon. To disable logging to file, set -nodebuglogfile)", false, OptionsCategory::DEBUG_TEST);
    AddArg("-shrinkdebugfile", "Shrink debug.log file on client startup (default: 1 when no -debug)", false, OptionsCategory::DEBUG_TEST);
    AddArg("-uacomment=<cmt>", "Append comment to the user agent string", false, OptionsCategory::DEBUG_TEST);

    SetupFederationParamsOptions(*this);

    AddArg("-incrementalrelayfee=<amt>", strprintf("Fee rate (in %s/kB) used to define cost of relay, used for mempool limiting and BIP 125 replacement. (default: %s)", CURRENCY_UNIT, FormatMoney(DEFAULT_INCREMENTAL_RELAY_FEE)), true, OptionsCategory::NODE_RELAY);
    AddArg("-dustrelayfee=<amt>", strprintf("Fee rate (in %s/kB) used to defined dust, the value of an output such that it will cost more than its value in fees at this fee rate to spend it. (default: %s)", CURRENCY_UNIT, FormatMoney(DUST_RELAY_TX_FEE)), true, OptionsCategory::NODE_RELAY);
    AddArg("-bytespersigop", strprintf("Equivalent bytes per sigop in transactions for relay and mining (default: %u)", DEFAULT_BYTES_PER_SIGOP), false, OptionsCategory::NODE_RELAY);
    AddArg("-datacarrier", strprintf("Relay and mine data carrier transactions (default: %u)", DEFAULT_ACCEPT_DATACARRIER), false, OptionsCategory::NODE_RELAY);
    AddArg("-datacarriersize", strprintf("Maximum size of data in data carrier transactions we relay and mine (default: %u)", MAX_OP_RETURN_RELAY), false, OptionsCategory::NODE_RELAY);
    AddArg("-datacarriermultiple", strprintf("Allow more than one OP_RETURN and data in a data carrier transactions. (default: false)"), false, OptionsCategory::NODE_RELAY);
    AddArg("-mempoolreplacement", strprintf("Enable transaction replacement in the memory pool (default: %u)", DEFAULT_ENABLE_REPLACEMENT), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxreplacementcandidates=<n>", strprintf("Do not accept a replacement that would evict more than <n> mempool transactions (default: %u)", DEFAULT_MAX_REPLACEMENT_CANDIDATES), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxstandardtxsize=<n>", strprintf("Maximum size in bytes of transactions we relay and mine, capped at the block size limit (default: %u)", DEFAULT_MAX_STANDARD_TX_SIZE), false, OptionsCategory::NODE_RELAY);
    AddArg("-minstandardtxsize=<n>", strprintf("Minimum size in bytes of transactions we relay and mine; must not exceed -maxstandardtxsize capped at the block size limit (default: %u)", DEFAULT_MIN_STANDARD_TX_SIZE), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxscriptsigsize=<n>", strprintf("Maximum size in bytes of a scriptSig in transactions we relay and mine (default: %u)", DEFAULT_MAX_SCRIPTSIG_SIZE), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxbaremultisigkeys=<n>", strprintf("Maximum number of keys in a bare multisig output we relay and mine (1 to %d, default: %u)", ConsensusConstants::MAX_PUBKEYS_PER_MULTISIG, DEFAULT_MAX_BAREMULTISIG_KEYS), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxp2shsigops=<n>", strprintf("Maximum number of signature operations in a P2SH redeem script we relay and mine (default: %u)", DEFAULT_MAX_P2SH_SIGOPS), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxpackagecount=<n>", strprintf("Maximum number of transactions in a package (default: %u)", DEFAULT_MAX_PACKAGE_COUNT), false, OptionsCategory::NODE_RELAY);
    AddArg("-maxtxfee=<amt>", strprintf("Maximum total fees (in %s) of a single transaction: those the wallet creates, and those sendrawtransaction, testmempoolaccept and submitpackage accept unless allowhighfees is set (default: %s)",
        CURRENCY_UNIT, FormatMoney(DEFAULT_TRANSACTION_MAXFEE)), false, OptionsCategory::DEBUG_TEST);
    AddArg("-minrelaytxfee=<amt>", strprintf("Fees (in %s/kB) smaller than this are considered zero fee for relaying, mining and transaction creation (default: %s)",
        CURRENCY_UNIT, FormatMoney(DEFAULT_MIN_RELAY_TX_FEE)), false, OptionsCategory::NODE_RELAY);
    AddArg("-whitelistforcerelay", strprintf("Force relay of transactions from whitelisted peers even if they violate local relay policy (default: %d)", DEFAULT_WHITELISTFORCERELAY), false, OptionsCategory::NODE_RELAY);
    AddArg("-whitelistrelay", strprintf("Accept relayed transactions received from whitelisted peers even when not relaying transactions (default: %d)", DEFAULT_WHITELISTRELAY), false, OptionsCategory::NODE_RELAY);


    AddArg("-blockmintxfee=<amt>", strprintf("Set lowest fee rate (in %s/kB) for transactions to be included in block creation. (default: %s)", CURRENCY_UNIT, FormatMoney(DEFAULT_BLOCK_MIN_TX_FEE)), false, OptionsCategory::BLOCK_CREATION);
    AddArg("-blockfeatures=<n>", "Override block features to test forking scenarios", true, OptionsCategory::BLOCK_CREATION);
    AddArg("-blockmaxsize=<n>", strprintf("Set maximum block size in bytes (default: %d)", DEFAULT_BLOCK_MAX_SIZE), false, OptionsCategory::BLOCK_CREATION);

    AddArg("-rest", strprintf("Accept public REST requests (default: %u)", HTTPServerManager::DEFAULT_REST_ENABLE), false, OptionsCategory::RPC);
    AddArg("-rpcallowip=<ip>", "Allow JSON-RPC connections from specified source. Valid for <ip> are a single IP (e.g. 1.2.3.4 or 2001:db8::1), a network/netmask (e.g. 1.2.3.4/255.255.255.0) or a network/CIDR (e.g. 1.2.3.4/24 or 2001:db8::/32). This option can be specified multiple times", false, OptionsCategory::RPC);
    AddArg("-rpcauth=<userpw>", "Username and hashed password for JSON-RPC connections. The field <userpw> comes in the format: <USERNAME>:<SALT>$<HASH>. A canonical python script is included in share/rpcauth. The client then connects normally using the rpcuser=<USERNAME>/rpcpassword=<PASSWORD> pair of arguments. This option can be specified multiple times", false, OptionsCategory::RPC, /*sensitive=*/true);
    AddArg("-rpcbind=<addr>[:port]", "Bind to given address to listen for JSON-RPC connections. This option is ignored unless -rpcallowip is also passed. Port is optional and overrides -rpcport. Use [host]:port notation for IPv6. This option can be specified multiple times (default: 127.0.0.1 and ::1 i.e., localhost, or if -rpcallowip has been specified, 0.0.0.0 and :: i.e., all addresses)", false, OptionsCategory::RPC, /*sensitive=*/true);
    AddArg("-rpccookiefile=<loc>", "Location of the auth cookie. Relative paths will be prefixed by a net-specific datadir location. (default: data dir)", false, OptionsCategory::RPC);
    AddArg("-rpcpassword=<pw>", "Password for JSON-RPC connections", false, OptionsCategory::RPC, /*sensitive=*/true);
    AddArg("-rpcport=<port>", strprintf("Listen for JSON-RPC connections on <port> (default: %u)", defaultChainParams->GetRPCPort()), false, OptionsCategory::RPC);
    AddArg("-rpcservertimeout=<n>", strprintf("Timeout during HTTP requests (default: %d)", DEFAULT_HTTP_SERVER_TIMEOUT), true, OptionsCategory::RPC);
    AddArg("-rpcthreads=<n>", strprintf("Set the number of threads to service RPC calls (default: %d)", DEFAULT_HTTP_THREADS), false, OptionsCategory::RPC);
    AddArg("-rpcuser=<user>", "Username for JSON-RPC connections", false, OptionsCategory::RPC, /*sensitive=*/true);
    AddArg("-rpcwhitelist=<whitelist>", "Set a whitelist to filter incoming RPC calls for a specific user. The field <whitelist> comes in the format: <USERNAME>:<rpc 1>,<rpc 2>,...,<rpc n>. If multiple whitelists are set for a given user, they are set-intersected. See -rpcwhitelistdefault documentation for information on default whitelist behavior.", false, OptionsCategory::RPC);
    AddArg("-rpcwhitelistdefault", "Sets default behavior for rpc whitelisting. Unless rpcwhitelistdefault is set to 0, if any -rpcwhitelist is set, the rpc server acts as if all rpc users are subject to empty-unless-otherwise-specified whitelists. If rpcwhitelistdefault is set to 1 and no -rpcwhitelist is set, rpc server acts as if all rpc users are subject to empty whitelists.", false, OptionsCategory::RPC);
    AddArg("-rpcworkqueue=<n>", strprintf("Set the depth of the work queue to service RPC calls (default: %d)", DEFAULT_HTTP_WORKQUEUE), true, OptionsCategory::RPC);
    AddArg("-server", "Accept command line and JSON-RPC commands", false, OptionsCategory::RPC);


#ifdef DEBUG
    AddArg("-acceptnonstdtxn", "Relay and mine \"non-standard\" transactions (dev only; default: false)", true, OptionsCategory::NODE_RELAY);
#endif

#if HAVE_DECL_DAEMON
    AddArg("-daemon", "Run in the background as a daemon and accept commands", false, OptionsCategory::OPTIONS);
#else
    hidden_args.emplace_back("-daemon");
#endif

    // Add the hidden options
    AddHiddenArgs(hidden_args);
}

bool NodeArgsManager::SelectNetwork(std::string& error)
{
    return SelectNetworkFromArgs(*this, error);
}

CFeeRate NodeArgsManager::ParseFeeRate(const std::string& name, CAmount default_fee) const
{
    if (!IsArgSet("-" + name)) return CFeeRate(default_fee);
    CAmount n = 0;
    if (!ParseMoney(GetArg("-" + name, ""), n)) throw OptionsError(AmountErrMsg(name.c_str(), GetArg("-" + name, "")));
    return CFeeRate(n);
}

CFeeRate NodeArgsManager::ParseMinRelayTxFee(const CFeeRate& incremental_relay_fee) const
{
    // High fee check is done when the wallet is created
    if (IsArgSet("-minrelaytxfee")) return ParseFeeRate("minrelaytxfee", DEFAULT_MIN_RELAY_TX_FEE);
    const CFeeRate min_relay_tx_fee(DEFAULT_MIN_RELAY_TX_FEE);
    if (incremental_relay_fee > min_relay_tx_fee) {
        // Allow only setting incrementalRelayFee to control both
        LogOnce(strprintf("Increasing minrelaytxfee to %s to match incrementalrelayfee", incremental_relay_fee.ToString()));
        return incremental_relay_fee;
    }
    return min_relay_tx_fee;
}

CAmount NodeArgsManager::ParseMaxTxFee(const CFeeRate& min_relay_tx_fee) const
{
    if (!IsArgSet("-maxtxfee")) return DEFAULT_TRANSACTION_MAXFEE;
    CAmount max_tx_fee = 0;
    if (!ParseMoney(GetArg("-maxtxfee", ""), max_tx_fee)) throw OptionsError(AmountErrMsg("maxtxfee", GetArg("-maxtxfee", "")));
    // A lower limit would leave transactions stuck below the relay fee.
    if (CFeeRate(max_tx_fee, 1000) < min_relay_tx_fee) {
        throw OptionsError(strprintf(_("Invalid amount for -maxtxfee=<amount>: '%s' (must be at least the minrelay fee of %s to prevent stuck transactions)"),
                                     GetArg("-maxtxfee", ""), min_relay_tx_fee.ToString()));
    }
    return max_tx_fee;
}

uint32_t NodeArgsManager::ParseMaxDatacarrierBytes() const
{
    const int64_t nArg = GetArg("-datacarriersize", MAX_OP_RETURN_RELAY);
    if (nArg < 0) throw OptionsError(_("-datacarriersize cannot be configured with a negative value."));
    if (nArg > std::numeric_limits<uint32_t>::max()) throw OptionsError(_("-datacarriersize must be less than 4294967296."));
    return static_cast<uint32_t>(nArg);
}

bool NodeArgsManager::ParseAcceptNonStdTxn() const
{
#ifdef DEBUG
    const bool accept_non_std_txn = GetBoolArg("-acceptnonstdtxn", false);
    if (GetChainMode() == TAPYRUS_OP_MODE::PROD && accept_non_std_txn) {
        throw OptionsError(strprintf("acceptnonstdtxn is not supported for %s chain", TAPYRUS_MODES::GetChainName(TAPYRUS_OP_MODE::PROD)));
    }
    return accept_non_std_txn;
#else
    return false;
#endif
}

bool NodeArgsManager::ParseEnableReplacement() const
{
    bool enableReplacement = GetBoolArg("-mempoolreplacement", DEFAULT_ENABLE_REPLACEMENT);
    if (!enableReplacement && IsArgSet("-mempoolreplacement")) {
        // Minimal effort at forwards compatibility
        std::string strReplacementModeList = GetArg("-mempoolreplacement", "");  // default is impossible
        std::vector<std::string> vstrReplacementModes;
        boost::split(vstrReplacementModes, strReplacementModeList, boost::is_any_of(","));
        enableReplacement = (std::find(vstrReplacementModes.begin(), vstrReplacementModes.end(), "fee") != vstrReplacementModes.end());
    }
    return enableReplacement;
}

template <typename T>
T NodeArgsManager::ParseInRange(const std::string& name, int64_t default_value, int64_t min, int64_t max) const
{
    const int64_t arg = GetArg("-" + name, default_value);
    if (arg < min || arg > max) throw OptionsError(strprintf("-%s value %d is out of range [%d, %d]", name, arg, min, max));
    return static_cast<T>(arg);
}

PolicySettings::Options NodeArgsManager::BuildPolicyOptions() const
{
    constexpr int64_t UINT32_LIMIT{std::numeric_limits<uint32_t>::max()};
    PolicySettings::Options options;
    options.incrementalRelayFee = ParseFeeRate("incrementalrelayfee", DEFAULT_INCREMENTAL_RELAY_FEE);
    options.minRelayTxFee = ParseMinRelayTxFee(options.incrementalRelayFee);
    // Feerate used to define dust. Shouldn't be changed lightly as old
    // implementations may inadvertently create non-standard transactions
    options.dustRelayFee = ParseFeeRate("dustrelayfee", DUST_RELAY_TX_FEE);
    options.blockMinTxFee = ParseFeeRate("blockmintxfee", DEFAULT_BLOCK_MIN_TX_FEE);
    options.maxTxFee = ParseMaxTxFee(options.minRelayTxFee);
    options.bytesPerSigOp = ParseInRange<uint32_t>("bytespersigop", DEFAULT_BYTES_PER_SIGOP, 1, UINT32_LIMIT);
    options.maxDatacarrierBytes = ParseMaxDatacarrierBytes();
    options.acceptNonStdTxn = ParseAcceptNonStdTxn();
    options.maxOrphanTxSize = ParseInRange<uint32_t>("maxorphantxsize", DEFAULT_MAX_ORPHAN_TX_SIZE, 0, UINT32_LIMIT);
    options.maxStandardTxSize = ParseInRange<uint32_t>("maxstandardtxsize", DEFAULT_MAX_STANDARD_TX_SIZE, 1, UINT32_LIMIT);
    options.minStandardTxSize = ParseInRange<uint32_t>("minstandardtxsize", DEFAULT_MIN_STANDARD_TX_SIZE, 0, options.maxStandardTxSize);
    options.maxScriptSigSize = ParseInRange<uint32_t>("maxscriptsigsize", DEFAULT_MAX_SCRIPTSIG_SIZE, 0, UINT32_LIMIT);
    options.maxBareMultisigKeys = ParseInRange<uint32_t>("maxbaremultisigkeys", DEFAULT_MAX_BAREMULTISIG_KEYS, 1, ConsensusConstants::MAX_PUBKEYS_PER_MULTISIG);
    options.maxP2shSigOps = ParseInRange<uint32_t>("maxp2shsigops", DEFAULT_MAX_P2SH_SIGOPS, 0, UINT32_LIMIT);
    options.maxReplacementCandidates = ParseInRange<uint32_t>("maxreplacementcandidates", DEFAULT_MAX_REPLACEMENT_CANDIDATES, 0, UINT32_LIMIT);
    options.orphanExpiry = ParseInRange<int64_t>("orphanexpiry", DEFAULT_ORPHAN_TX_EXPIRE_TIME, ORPHAN_TX_EXPIRE_INTERVAL, UINT32_LIMIT);
    options.maxPackageCount = ParseInRange<uint32_t>("maxpackagecount", DEFAULT_MAX_PACKAGE_COUNT, 1, UINT32_LIMIT);
    options.acceptDatacarrier = GetBoolArg("-datacarrier", options.acceptDatacarrier);
    options.acceptMultipleDatacarrier = GetBoolArg("-datacarriermultiple", options.acceptMultipleDatacarrier);
    options.enableReplacement = ParseEnableReplacement();
    options.persistMempool = GetBoolArg("-persistmempool", options.persistMempool);
    options.ancestorLimit = GetArg("-limitancestorcount", DEFAULT_ANCESTOR_LIMIT);
    options.ancestorSizeLimit = GetArg("-limitancestorsize", DEFAULT_ANCESTOR_SIZE_LIMIT) * 1000;
    options.descendantLimit = GetArg("-limitdescendantcount", DEFAULT_DESCENDANT_LIMIT);
    options.descendantSizeLimit = GetArg("-limitdescendantsize", DEFAULT_DESCENDANT_SIZE_LIMIT) * 1000;
    options.maxOrphanTx = static_cast<uint32_t>(std::max<int64_t>(0, GetArg("-maxorphantx", DEFAULT_MAX_ORPHAN_TRANSACTIONS)));
    options.blockReconstructionExtraTxn = GetArg("-blockreconstructionextratxn", options.blockReconstructionExtraTxn);
    options.feeFilter = GetBoolArg("-feefilter", options.feeFilter);
    options.whitelistRelay = GetBoolArg("-whitelistrelay", options.whitelistRelay);
    options.whitelistForceRelay = GetBoolArg("-whitelistforcerelay", options.whitelistForceRelay);
    options.blockMaxSize = static_cast<uint32_t>(GetArg("-blockmaxsize", DEFAULT_BLOCK_MAX_SIZE));
    // -dev only: lets tests mine blocks with other features to test forking scenarios
    if (GetChainMode() == TAPYRUS_OP_MODE::DEV) {
        options.blockFeatures = static_cast<int32_t>(GetArg("-blockfeatures", ConsensusConstants::TAPYRUS_BLOCK_FEATURES));
    }
    options.printPriority = GetBoolArg("-printpriority", options.printPriority);
    return options;
}

CacheSettings::Options NodeArgsManager::BuildCacheOptions() const
{
    CacheSettings::Options options;
    options.dbCacheMiB = GetArg("-dbcache", options.dbCacheMiB);
    options.txIndex = GetBoolArg("-txindex", options.txIndex);
    options.maxSigCacheMiB = GetArg("-maxsigcachesize", options.maxSigCacheMiB);
    return options;
}

int32_t NodeArgsManager::ParseScriptCheckThreads() const
{
    // -par=0 means autodetect, but nScriptCheckThreads==0 means no concurrency
    int64_t threads = GetArg("-par", DEFAULT_SCRIPTCHECK_THREADS);
    if (threads <= 0)
        threads += GetNumCores();
    if (threads <= 1)
        threads = 0;
    else if (threads > MAX_SCRIPTCHECK_THREADS)
        threads = MAX_SCRIPTCHECK_THREADS;
    return static_cast<int32_t>(threads);
}

ChainstateManager::Options NodeArgsManager::BuildChainstateOptions() const
{
    ChainstateManager::Options options;
    options.fReindexChainState = GetBoolArg("-reindex-chainstate", options.fReindexChainState);
    options.fCheckBlockIndex = GetBoolArg("-checkblockindex", Params().DefaultConsistencyChecks());
    options.fCheckpointsEnabled = GetBoolArg("-checkpoints", options.fCheckpointsEnabled);
    options.hashAssumeValid = uint256S(GetArg("-assumevalid", ""));
    options.nMaxTipAge = GetArg("-maxtipage", options.nMaxTipAge);
    options.nScriptCheckThreads = ParseScriptCheckThreads();
    options.reindex = GetBoolArg("-reindex", options.reindex);
    const CacheSettings cache(*this);
    options.nCoinCacheUsage = cache.nCoinCacheUsage;
    options.block_tree_db_cache = cache.nBlockTreeDBCache;
    options.coin_db_cache = cache.nCoinDBCache;
    options.validation_cache_bytes = cache.nValidationCacheBytes;
    options.nStopAtHeight = GetArg("-stopatheight", options.nStopAtHeight);
    options.nCheckBlocks = GetArg("-checkblocks", options.nCheckBlocks);
    options.nCheckLevel = GetArg("-checklevel", options.nCheckLevel);
    options.db_options.force_compact = GetBoolArg("-forcecompactdb", options.db_options.force_compact);
    options.coins_view_options.batch_write_bytes = GetArg("-dbbatchsize", options.coins_view_options.batch_write_bytes);
    options.coins_view_options.simulate_crash_ratio = GetArg("-dbcrashratio", options.coins_view_options.simulate_crash_ratio);
    return options;
}

uint64_t NodeArgsManager::ParsePruneTarget() const
{
    // block pruning; get the amount of disk space (in MiB) to allot for block & undo files
    const int64_t nPruneArg = GetArg("-prune", 0);
    if (nPruneArg < 0) throw OptionsError(_("Prune cannot be configured with a negative value."));
    if (nPruneArg == 1) {  // manual pruning: -prune=1
        LogOnce("Block pruning enabled.  Use RPC call pruneblockchain(height) to manually prune block and undo files.");
        return std::numeric_limits<uint64_t>::max();
    }
    const uint64_t prune_target = static_cast<uint64_t>(nPruneArg) * 1024 * 1024;
    if (prune_target) {
        if (prune_target < BlockFileManager::MIN_DISK_SPACE_FOR_BLOCK_FILES) {
            throw OptionsError(strprintf(_("Prune configured below the minimum of %d MiB.  Please use a higher number."), BlockFileManager::MIN_DISK_SPACE_FOR_BLOCK_FILES / 1024 / 1024));
        }
        LogOnce(strprintf("Prune configured to target %uMiB on disk for block and undo files.", prune_target / 1024 / 1024));
    }
    return prune_target;
}

BlockFileManager::Options NodeArgsManager::BuildBlockFileOptions() const
{
    BlockFileManager::Options options;
    options.nPruneTarget = ParsePruneTarget();
    options.fPruneMode = options.nPruneTarget != 0;
    options.nPruneAfterHeight = Params().PruneAfterHeight();
    options.blocksDir = FederationParams().Paths().BlocksDir();
    options.dataDir = FederationParams().Paths().NetDataDir();
    return options;
}

CTxMemPool::Options NodeArgsManager::BuildMempoolOptions() const
{
    CTxMemPool::Options options;
    options.check_ratio = std::min<int32_t>(std::max<int32_t>(GetArg("-checkmempool", Params().DefaultConsistencyChecks() ? 1 : 0), 0), 1000000);
    options.expiry = GetArg("-mempoolexpiry", DEFAULT_MEMPOOL_EXPIRY) * 60 * 60;
    const int64_t nMempoolSizeMax = GetArg("-maxmempool", DEFAULT_MAX_MEMPOOL_SIZE) * 1000000;
    const int64_t nMempoolSizeMin = GetArg("-limitdescendantsize", DEFAULT_DESCENDANT_SIZE_LIMIT) * 1000 * 40;
    if (nMempoolSizeMax < 0 || nMempoolSizeMax < nMempoolSizeMin) {
        throw OptionsError(strprintf(_("-maxmempool must be at least %d MB"), std::ceil(nMempoolSizeMin / 1000000.0)));
    }
    options.max_size = nMempoolSizeMax;
    return options;
}

void NodeArgsManager::InterpretParameters()
{
    // The config file and command-line arguments, before parameter interaction adds its own
    LogArgs();

    // when specifying an explicit binding address, you want to listen on it
    // even when -connect or -proxy is specified
    if (IsArgSet("-bind")) {
        if (SoftSetBoolArg("-listen", true))
            LogInfo("%s: parameter interaction: -bind set -> setting -listen=1\n", __func__);
    }
    if (IsArgSet("-whitebind")) {
        if (SoftSetBoolArg("-listen", true))
            LogInfo("%s: parameter interaction: -whitebind set -> setting -listen=1\n", __func__);
    }

    if (IsArgSet("-connect")) {
        // when only connecting to trusted nodes, do not seed via DNS, or listen by default
        if (SoftSetBoolArg("-dnsseed", false))
            LogInfo("%s: parameter interaction: -connect set -> setting -dnsseed=0\n", __func__);
        if (SoftSetBoolArg("-listen", false))
            LogInfo("%s: parameter interaction: -connect set -> setting -listen=0\n", __func__);
    }

    if (IsArgSet("-proxy")) {
        // to protect privacy, do not listen by default if a default proxy server is specified
        if (SoftSetBoolArg("-listen", false))
            LogInfo("%s: parameter interaction: -proxy set -> setting -listen=0\n", __func__);
        // to protect privacy, do not use UPNP when a proxy is set. The user may still specify -listen=1
        // to listen locally, so don't rely on this happening through -listen below.
        if (SoftSetBoolArg("-upnp", false))
            LogInfo("%s: parameter interaction: -proxy set -> setting -upnp=0\n", __func__);
        // to protect privacy, do not discover addresses by default
        if (SoftSetBoolArg("-discover", false))
            LogInfo("%s: parameter interaction: -proxy set -> setting -discover=0\n", __func__);
    }

    if (!GetBoolArg("-listen", DEFAULT_LISTEN)) {
        // do not map ports or try to retrieve public IP when not listening (pointless)
        if (SoftSetBoolArg("-upnp", false))
            LogInfo("%s: parameter interaction: -listen=0 -> setting -upnp=0\n", __func__);
        if (SoftSetBoolArg("-discover", false))
            LogInfo("%s: parameter interaction: -listen=0 -> setting -discover=0\n", __func__);
        if (SoftSetBoolArg("-listenonion", false))
            LogInfo("%s: parameter interaction: -listen=0 -> setting -listenonion=0\n", __func__);
    }

    if (IsArgSet("-externalip")) {
        // if an explicit public IP is specified, do not try to find others
        if (SoftSetBoolArg("-discover", false))
            LogInfo("%s: parameter interaction: -externalip set -> setting -discover=0\n", __func__);
    }

    // disable whitelistrelay in blocksonly mode
    if (GetBoolArg("-blocksonly", DEFAULT_BLOCKSONLY)) {
        if (SoftSetBoolArg("-whitelistrelay", false))
            LogInfo("%s: parameter interaction: -blocksonly=1 -> setting -whitelistrelay=0\n", __func__);
    }

    // Forcing relay from whitelisted hosts implies we will accept relays from them in the first place.
    if (GetBoolArg("-whitelistforcerelay", DEFAULT_WHITELISTFORCERELAY)) {
        if (SoftSetBoolArg("-whitelistrelay", true))
            LogInfo("%s: parameter interaction: -whitelistforcerelay=1 -> setting -whitelistrelay=1\n", __func__);
    }

#if ENABLE_WALLET
    if (GetBoolArg("-disablewallet", DEFAULT_DISABLE_WALLET)) {
        for (const std::string& wallet : GetArgs("-wallet")) {
            LogInfo("%s: parameter interaction: -disablewallet -> ignoring -wallet=%s\n", __func__, wallet);
        }
    } else {
        // With no -wallet, the default wallet loads.
        SoftSetArg("-wallet", "");

        if (GetBoolArg("-blocksonly", DEFAULT_BLOCKSONLY) && SoftSetBoolArg("-walletbroadcast", false)) {
            LogInfo("%s: parameter interaction: -blocksonly=1 -> setting -walletbroadcast=0\n", __func__);
        }
        // Rewrite just private keys: rescan to find transactions
        if (GetBoolArg("-salvagewallet", false) && SoftSetBoolArg("-rescan", true)) {
            LogInfo("%s: parameter interaction: -salvagewallet=1 -> setting -rescan=1\n", __func__);
        }
        if (GetBoolArg("-zapwallettxes", false)) {
            // -zapwallettxes implies dropping the mempool on startup
            if (SoftSetBoolArg("-persistmempool", false)) {
                LogInfo("%s: parameter interaction: -zapwallettxes enabled -> setting -persistmempool=0\n", __func__);
            }
            // -zapwallettxes implies a rescan
            if (SoftSetBoolArg("-rescan", true)) {
                LogInfo("%s: parameter interaction: -zapwallettxes enabled -> setting -rescan=1\n", __func__);
            }
        }
    }
#endif

    // Warn if network-specific options (-addnode, -connect, etc) are
    // specified in default section of config file, but not overridden
    // on the command line or in this network's section of the config file.
    WarnForSectionOnlyArgs();
}

bool NodeArgsManager::CheckPaths(std::string& error) const
{
#if ENABLE_WALLET
    // The wallets start only after the node, so a bad -walletdir is reported here, before anything starts.
    if (!IsWalletDisabled() && IsArgSet("-walletdir")) {
        const fs::path wallet_dir = GetArg("-walletdir", "");
        if (!fs::exists(wallet_dir)) {
            error = strprintf(_("Specified -walletdir \"%s\" does not exist"), wallet_dir.string());
            return false;
        }
        if (!fs::is_directory(wallet_dir)) {
            error = strprintf(_("Specified -walletdir \"%s\" is not a directory"), wallet_dir.string());
            return false;
        }
        if (!wallet_dir.is_absolute()) {
            error = strprintf(_("Specified -walletdir \"%s\" is a relative path"), wallet_dir.string());
            return false;
        }
    }
#endif
    return true;
}

bool NodeArgsManager::CheckParameters(std::string& error) const
{
    if (!fs::is_directory(FederationParams().Paths().BlocksDir())) {
        error = strprintf(_("Specified blocks directory \"%s\" does not exist."), GetArg("-blocksdir", "").c_str());
        return false;
    }

    // if using block pruning, then disallow txindex
    if (GetArg("-prune", 0)) {
        if (GetBoolArg("-txindex", DEFAULT_TXINDEX)) {
            error = _("Prune mode is incompatible with -txindex.");
            return false;
        }
    }

    // -bind and -whitebind can't be set when not listening
    const size_t nUserBind = GetArgs("-bind").size() + GetArgs("-whitebind").size();
    if (nUserBind != 0 && !GetBoolArg("-listen", DEFAULT_LISTEN)) {
        error = "Cannot set -bind or -whitebind together with -listen=0";
        return false;
    }

    // Check for -debugnet
    if (GetBoolArg("-debugnet", false))
        InitWarning(_("Unsupported argument -debugnet ignored, use -debug=net."));
    // Check for -socks - as this is a privacy risk to continue, exit here
    if (IsArgSet("-socks")) {
        error = _("Unsupported argument -socks found. Setting SOCKS version isn't possible anymore, only SOCKS5 proxies are supported.");
        return false;
    }
    // Check for -tor - as this is a privacy risk to continue, exit here
    if (GetBoolArg("-tor", false)) {
        error = _("Unsupported argument -tor found, use -onion.");
        return false;
    }

    if (GetBoolArg("-benchmark", false))
        InitWarning(_("Unsupported argument -benchmark ignored, use -debug=bench."));

    if (GetBoolArg("-whitelistalwaysrelay", false))
        InitWarning(_("Unsupported argument -whitelistalwaysrelay ignored, use -whitelistrelay and/or -whitelistforcerelay."));

    if (IsArgSet("-blockminsize"))
        InitWarning(_("Unsupported argument -blockminsize ignored."));

    if (GetBoolArg("-reloadxfield", false))
        InitWarning(_("Deprecated argument -reloadxfield ignored: the xfield changes are rebuilt from the block headers at every start-up."));

    if (!GetBoolArg("-dnsseed", true) && IsArgSet("-addseeder")) {
        error = "DNS seeding is disabled. But DNS seeders are configured in -addseeder.";
        return false;
    }

#if ENABLE_WALLET
    if (!GetBoolArg("-disablewallet", DEFAULT_DISABLE_WALLET)) {
        const bool is_multiwallet = GetArgs("-wallet").size() > 1;
        for (const char* single_wallet_option : {"-salvagewallet", "-zapwallettxes", "-upgradewallet"}) {
            if (is_multiwallet && GetBoolArg(single_wallet_option, false)) {
                error = strprintf("%s is only allowed with a single wallet file", single_wallet_option);
                return false;
            }
        }
        if (GetBoolArg("-sysperms", false)) {
            error = "-sysperms is not allowed in combination with enabled wallet functionality";
            return false;
        }
        if (GetArg("-prune", 0) && GetBoolArg("-rescan", false)) {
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
    options.print_to_file = !IsArgNegated("-debuglogfile");
    if (IsArgSet("-shrinkdebugfile")) {
        options.shrink_debug_file = GetBoolArg("-shrinkdebugfile", false);
    }
    options.print_to_console = GetBoolArg("-printtoconsole", !GetBoolArg("-daemon", false));
    options.log_timestamps = GetBoolArg("-logtimestamps", options.log_timestamps);
    options.log_time_micros = GetBoolArg("-logtimemicros", options.log_time_micros);
    options.log_threadnames = GetBoolArg("-logthreadnames", options.log_threadnames);
    options.log_sourcelocations = GetBoolArg("-logsourcelocations", options.log_sourcelocations);
    options.always_print_category_level = GetBoolArg("-loglevelalways", options.always_print_category_level);
    options.log_ips = GetBoolArg("-logips", options.log_ips);
    options.rate_limit = GetBoolArg("-logratelimit", options.rate_limit);
    if (IsArgSet("-debug")) {
        options.debug_categories = GetArgs("-debug");
    }
    options.excluded_categories = GetArgs("-debugexclude");
    options.log_levels = GetArgs("-loglevel");
    return options;
}

NotificationHub::Options NodeArgsManager::BuildNotificationOptions() const
{
    NotificationHub::Options options;
    options.alert_notify = GetArg("-alertnotify", options.alert_notify);
    options.wallet_notify = GetArg("-walletnotify", options.wallet_notify);
    return options;
}

NodeArgsManager::ConnectionLimits NodeArgsManager::BuildConnectionLimits() const
{
    ConnectionLimits limits;
    limits.user_max_connections = GetArg("-maxconnections", DEFAULT_MAX_PEER_CONNECTIONS);
    // Make sure enough file descriptors are available
    const int32_t nBind = static_cast<int32_t>(std::max<uint64_t>(GetArgs("-bind").size() + GetArgs("-whitebind").size(), 1));
    // Trim requested connection counts, to fit into system limitations
    // <int> in std::min<int>(...) to work around FreeBSD compilation issue described in #2695
    const int32_t max_connections = std::max(std::min<int>(std::max(limits.user_max_connections, 0), FD_SETSIZE - nBind - MIN_CORE_FILEDESCRIPTORS - MAX_ADDNODE_CONNECTIONS), 0);
    limits.available_fds = RaiseFileDescriptorLimit(max_connections + MIN_CORE_FILEDESCRIPTORS + MAX_ADDNODE_CONNECTIONS);
    if (limits.available_fds < MIN_CORE_FILEDESCRIPTORS) throw OptionsError(_("Not enough file descriptors available."));
    limits.max_connections = std::min(limits.available_fds - MIN_CORE_FILEDESCRIPTORS - MAX_ADDNODE_CONNECTIONS, max_connections);
    return limits;
}

std::optional<proxyType> NodeArgsManager::ParseProxy(const std::string& name, const std::string& value, bool name_lookup, std::string& error) const
{
    CService proxyAddr;
    if (!Lookup(value.c_str(), proxyAddr, 9050, name_lookup)) {
        error = strprintf(_("Invalid -%s address or hostname: '%s'"), name, value);
        return std::nullopt;
    }
    proxyType proxy(proxyAddr, GetBoolArg("-proxyrandomize", DEFAULT_PROXYRANDOMIZE));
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
    for (const std::string& cmt : GetArgs("-uacomment")) {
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

    for (const std::string& snet : GetArgs("-onlynet")) {
        const enum Network net = ParseNetwork(snet);
        if (net == NET_UNROUTABLE) {
            error = strprintf(_("Unknown network specified in -onlynet: '%s'"), snet);
            return false;
        }
        options.only_nets.insert(net);
    }

    // Check for host lookup allowed before parsing any network related parameters
    options.name_lookup = GetBoolArg("-dns", options.name_lookup);

    // -proxy sets a proxy for all outgoing network traffic
    // -noproxy (or -proxy=0) as well as the empty string can be used to not set a proxy, this is the default
    const std::string proxyArg = GetArg("-proxy", "");
    if (proxyArg != "" && proxyArg != "0") {
        options.proxy = ParseProxy("proxy", proxyArg, options.name_lookup, error);
        if (!options.proxy) return false;
    }

    // -onion can be used to set only a proxy for .onion, or override normal proxy for .onion addresses
    // -noonion (or -onion=0) disables connecting to .onion entirely
    // An empty string is used to not override the onion proxy (in which case it defaults to -proxy set above, or none)
    const std::string onionArg = GetArg("-onion", "");
    if (onionArg == "0") {
        options.onion_disabled = true;
    } else if (onionArg != "") {
        options.onion_proxy = ParseProxy("onion", onionArg, options.name_lookup, error);
        if (!options.onion_proxy) return false;
    }

    // see NodeArgsManager::InterpretParameters for more information about these
    options.listen = GetBoolArg("-listen", options.listen);
    options.discover = GetBoolArg("-discover", options.discover);
    options.relay_txes = !GetBoolArg("-blocksonly", DEFAULT_BLOCKSONLY);
    options.addrman_test = GetBoolArg("-addrmantest", options.addrman_test);
    options.connect_timeout = GetArg("-timeout", options.connect_timeout);
    if (options.connect_timeout <= 0)
        options.connect_timeout = DEFAULT_CONNECT_TIMEOUT;

    options.listen_port = ParseInRange<uint16_t>("port", Params().GetDefaultPort(), 1, std::numeric_limits<uint16_t>::max());
    for (const std::string& strAddr : GetArgs("-externalip")) {
        CService addrLocal;
        if (Lookup(strAddr.c_str(), addrLocal, options.listen_port, options.name_lookup) && addrLocal.IsValid()) {
            options.external_ips.push_back(addrLocal);
        } else {
            error = ResolveErrMsg("externalip", strAddr);
            return false;
        }
    }

    return true;
}

CConnman::Options NodeArgsManager::BuildConnmanOptions() const
{
    CConnman::Options options;
    options.nLocalServices = LocalServices();
    options.nMaxConnections = BuildConnectionLimits().max_connections;
    options.nMaxOutbound = std::min(MAX_OUTBOUND_CONNECTIONS, options.nMaxConnections);
    options.nMaxAddnode = MAX_ADDNODE_CONNECTIONS;
    options.nMaxFeeler = 1;
    options.nSendBufferMaxSize = 1000 * GetArg("-maxsendbuffer", DEFAULT_MAXSENDBUFFER);
    options.nReceiveFloodSize = 1000 * GetArg("-maxreceivebuffer", DEFAULT_MAXRECEIVEBUFFER);
    options.nMaxOutboundTimeframe = MAX_UPLOAD_TIMEFRAME;
    // unlimited unless -maxuploadtarget is set
    options.nMaxOutboundLimit = IsArgSet("-maxuploadtarget") ? GetArg("-maxuploadtarget", DEFAULT_MAX_UPLOAD_TARGET) * 1024 * 1024 : 0;
    options.vSeedNodes = GetArgs("-seednode");
    // Initiate outbound connections unless connect=0
    options.m_use_addrman_outgoing = !IsArgSet("-connect");
    options.m_added_nodes = GetArgs("-addnode");
    options.default_ban_time = GetArg("-bantime", options.default_ban_time);
    options.dns_seed = GetBoolArg("-dnsseed", options.dns_seed);
    options.force_dns_seed = GetBoolArg("-forcednsseed", options.force_dns_seed);
    options.upnp = GetBoolArg("-upnp", DEFAULT_UPNP);
    if (!options.m_use_addrman_outgoing) {
        const std::vector<std::string> connect = GetArgs("-connect");
        if (connect.size() != 1 || connect[0] != "0") options.m_specified_outgoing = connect;
    }

    const bool listen = GetBoolArg("-listen", DEFAULT_LISTEN);
    const bool name_lookup = GetBoolArg("-dns", DEFAULT_NAME_LOOKUP);
    const uint16_t listen_port = ParseInRange<uint16_t>("port", Params().GetDefaultPort(), 1, std::numeric_limits<uint16_t>::max());

    // An int64_t sum, so -port=65535 leaves no default onion port rather than wrapping to 0.
    const int64_t default_onion_port = int64_t{listen_port} + 1;
    const std::string no_default_onion_port = strprintf(_("-port=%u leaves no port for an onion bind at the P2P port + 1. Give the onion bind its own port with -bind=<addr>:<port>=onion."), listen_port);
    for (const std::string& strBind : GetArgs("-bind")) {
        CService addrBind;
        const size_t suffix_pos = strBind.rfind('=');
        if (suffix_pos == std::string::npos) {
            if (!Lookup(strBind.c_str(), addrBind, listen_port, false)) throw OptionsError(ResolveErrMsg("bind", strBind));
            options.vBinds.push_back(addrBind);
        } else if (strBind.substr(suffix_pos + 1) == "onion") {
            if (!Lookup(strBind.substr(0, suffix_pos).c_str(), addrBind, 0, false)) throw OptionsError(ResolveErrMsg("bind", strBind));
            if (addrBind.GetPort() == 0) {
                if (listen && default_onion_port > 65535) throw OptionsError(no_default_onion_port);
                addrBind = CService(addrBind, static_cast<uint16_t>(default_onion_port));
            }
            options.onion_binds.push_back(addrBind);
        } else {
            throw OptionsError(ResolveErrMsg("bind", strBind));
        }
    }
    for (const std::string& strBind : GetArgs("-whitebind")) {
        CService addrBind;
        if (!Lookup(strBind.c_str(), addrBind, 0, false)) throw OptionsError(ResolveErrMsg("whitebind", strBind));
        if (addrBind.GetPort() == 0) throw OptionsError(strprintf(_("Need to specify a port with -whitebind: '%s'"), strBind));
        options.vWhiteBinds.push_back(addrBind);
    }
    options.bind_on_any = GetArgs("-bind").empty() && GetArgs("-whitebind").empty();

    // Tor forwards the onion service to the first onion bind. With no onion bind and no -bind, listen
    // for Tor on loopback at the P2P port + 1, so Tor inbound peers never share a port with clearnet ones.
    const bool listen_onion = GetBoolArg("-listenonion", DEFAULT_LISTEN_ONION);
    CService service_target;
    bool target_is_clearnet{false};
    if (!options.onion_binds.empty()) {
        service_target = options.onion_binds.front();
    } else if (!options.vBinds.empty()) {
        service_target = options.vBinds.front();
        target_is_clearnet = true;
        if (listen_onion) {
            WarnOnce(strprintf(_("No onion bind is given, so the Tor onion service forwards to the clearnet listener %s and its peers are not tagged as Tor. Add -bind=<addr>=onion to listen for them separately."), service_target.ToStringIPPort()));
        }
    } else {
        if (listen && default_onion_port > 65535) throw OptionsError(no_default_onion_port);
        struct in_addr loopback;
        loopback.s_addr = htonl(INADDR_LOOPBACK);
        service_target = CService(loopback, static_cast<uint16_t>(default_onion_port));
        options.onion_binds.push_back(service_target);
    }
    if (listen_onion) options.onion_service_target = service_target;

    if (listen) {
        if (options.vBinds.empty() && !options.bind_on_any) {
            WarnOnce(_("Every -bind is an onion bind, so clearnet peers can connect only to a -whitebind. Add -bind=<addr> to listen for them."));
        }
        // On some platforms both binds succeed, and clearnet peers on the shared port are then tagged as Tor.
        for (const CService& onion_bind : options.onion_binds) {
            if (const CService* clearnet_bind = options.FindClearnetBindOnPort(onion_bind)) {
                throw OptionsError(strprintf(_("The onion bind %s shares its port with the clearnet bind %s. Give the onion bind its own port."), onion_bind.ToStringIPPort(), clearnet_bind->ToStringIPPort()));
            }
        }
    }

    for (const auto& net : GetArgs("-whitelist")) {
        CSubNet subnet;
        LookupSubNet(net.c_str(), subnet);
        if (!subnet.IsValid()) throw OptionsError(strprintf(_("Invalid netmask specified in -whitelist: '%s'"), net));
        options.vWhitelistedRange.push_back(subnet);
    }

    TorControlOptions tor;
    tor.control = GetArg("-torcontrol", tor.control);
    tor.password = GetArg("-torpassword", tor.password);
    tor.onion_proxy_given = !GetArg("-onion", "").empty();
    tor.service_target = service_target;

    // Tor connects to the node from its own address, so a -whitelist range covering it whitelists Tor
    // peers that arrive on a clearnet port. Refuse when -listenonion forwards to one; otherwise only a
    // Tor service set up by hand in torrc can, so only log it, as a common -whitelist=127.0.0.1 hits this on every start.
    if (listen) {
        std::vector<CNetAddr> tor_addrs{ProxyAddresses(name_lookup)};
        if (listen_onion) {
            tor_addrs.push_back(LookupNumeric("127.0.0.1"));
            tor_addrs.push_back(LookupNumeric("::1"));
            CService tor_control_addr;
            if (Lookup(tor.control.c_str(), tor_control_addr, 9051, name_lookup)) {
                tor_addrs.push_back(tor_control_addr);
            }
        }
        for (const CNetAddr& tor_addr : tor_addrs) {
            if (const CSubNet* range = options.FindWhitelistedRange(tor_addr)) {
                if (listen_onion && target_is_clearnet) {
                    throw OptionsError(strprintf(_("-whitelist=%s covers %s, an address Tor inbound peers can connect from, and the onion service forwards to the clearnet listener %s, so they would be whitelisted. Add an onion bind with -bind=<addr>=onion, narrow the range, or use -listenonion=0."), range->ToString(), tor_addr.ToString(), service_target.ToStringIPPort()));
                }
                LogOnce(strprintf("Warning: -whitelist=%s covers %s, an address Tor inbound peers can connect from. Peers on the onion bind are never whitelisted, so an onion service set up in torrc must forward to the onion bind, not to a clearnet port.", range->ToString(), tor_addr.ToString()));
                break;
            }
        }
    }

    if (listen_onion) {
        if (options.onion_binds.size() > 1) {
            WarnOnce(strprintf(_("More than one onion bind address is provided. Using %s for the automatically created Tor onion service."), service_target.ToStringIPPort()));
        }
        options.tor_control = tor;
    }
    return options;
}

PeerManager::Options NodeArgsManager::BuildPeerManagerOptions() const
{
    PeerManager::Options options;
    options.ban_score = GetArg("-banscore", options.ban_score);
    if (IsArgSet("-dropmessagestest")) {
        options.drop_messages_ratio = GetArg("-dropmessagestest", 0);
    }
    return options;
}

ServiceFlags NodeArgsManager::LocalServices() const
{
    ServiceFlags services{ServiceFlags(NODE_NETWORK | NODE_NETWORK_LIMITED)};
    if (GetBoolArg("-peerbloomfilters", DEFAULT_PEERBLOOMFILTERS)) services = ServiceFlags(services | NODE_BLOOM);
    // A pruning node cannot serve the whole chain; the blockstore itself is pruned at step 10.
    if (GetArg("-prune", 0) != 0) {
        LogOnce("Unsetting NODE_NETWORK on prune mode");
        services = ServiceFlags(services & ~NODE_NETWORK);
    }
    return services;
}

std::vector<CNetAddr> NodeArgsManager::ProxyAddresses(bool name_lookup) const
{
    std::string error;
    std::optional<proxyType> proxy;
    const std::string proxy_arg = GetArg("-proxy", "");
    if (proxy_arg != "" && proxy_arg != "0") {
        proxy = ParseProxy("proxy", proxy_arg, name_lookup, error);
        if (!proxy) throw OptionsError(error);
    }
    std::optional<proxyType> onion_proxy;
    const std::string onion_arg = GetArg("-onion", "");
    if (onion_arg != "" && onion_arg != "0") {
        onion_proxy = ParseProxy("onion", onion_arg, name_lookup, error);
        if (!onion_proxy) throw OptionsError(error);
    }
    std::vector<CNetAddr> addrs;
    if (proxy) addrs.push_back(proxy->proxy);
    if (onion_proxy) {
        addrs.push_back(onion_proxy->proxy);
    } else if (proxy) {
        addrs.push_back(proxy->proxy);
    }
    return addrs;
}

std::string NodeArgsManager::ResolveErrMsg(const char* const optname, const std::string& strBind) const
{
    return strprintf(_("Cannot resolve -%s address: '%s'"), optname, strBind);
}

NodeArgsManager::RPCOptions NodeArgsManager::BuildRPCOptions() const
{
    RPCOptions options;
    options.server = GetBoolArg("-server", options.server);
    // The GUI's RPC console runs RPCs without the server.
    options.rpc.deprecated_rpcs = GetArgs("-deprecatedrpc");
    return options;
}

HTTPServerManager::Options NodeArgsManager::BuildHTTPServerOptions() const
{
    if (GetBoolArg("-rpcssl", false)) throw OptionsError("SSL mode for RPC (-rpcssl) is no longer supported.");
    HTTPServerManager::Options options;
    options.rest = GetBoolArg("-rest", options.rest);

    HTTPServerOptions& http = options.http;
    http.port = ParseInRange<uint16_t>("rpcport", Params().GetRPCPort(), 1, std::numeric_limits<uint16_t>::max());
    for (const std::string& strAllow : GetArgs("-rpcallowip")) {
        CSubNet subnet;
        LookupSubNet(strAllow.c_str(), subnet);
        if (!subnet.IsValid()) {
            throw OptionsError(strprintf("Invalid -rpcallowip subnet specification: %s. Valid are a single IP (e.g. 1.2.3.4), a network/netmask (e.g. 1.2.3.4/255.255.255.0) or a network/CIDR (e.g. 1.2.3.4/24).", strAllow));
        }
        http.allow_subnets.push_back(subnet);
    }
    http.binds = GetArgs("-rpcbind");
    http.timeout = GetArg("-rpcservertimeout", http.timeout);
    http.work_queue_depth = GetArg("-rpcworkqueue", http.work_queue_depth);
    http.threads = GetArg("-rpcthreads", http.threads);

    HTTPRPCOptions& http_rpc = options.http_rpc;
    http_rpc.user = GetArg("-rpcuser", "");
    http_rpc.password = GetArg("-rpcpassword", "");
    http_rpc.auth = GetArgs("-rpcauth");
    http_rpc.whitelist = GetArgs("-rpcwhitelist");
    http_rpc.whitelist_default = GetBoolArg("-rpcwhitelistdefault", IsArgSet("-rpcwhitelist"));
    return options;
}

CZMQNotificationInterface::Options NodeArgsManager::BuildZMQOptions() const
{
    CZMQNotificationInterface::Options options;
    for (const char* type : {"pubhashblock", "pubhashtx", "pubrawblock", "pubrawtx"}) {
        const std::string arg{std::string{"-zmq"} + type};
        if (IsArgSet(arg)) options.publish_addresses[type] = GetArg(arg, "");
    }
    return options;
}

bool NodeArgsManager::FirstTime(const std::string& message) const
{
    std::lock_guard<std::mutex> lock(m_shown_mutex);
    return m_shown.insert(message).second;
}

void NodeArgsManager::WarnOnce(const std::string& message) const
{
    if (FirstTime(message)) InitWarning(message);
}

void NodeArgsManager::LogOnce(const std::string& message) const
{
    if (FirstTime(message)) LogInfo("%s\n", message);
}

bool NodeArgsManager::ParseWalletFee(const std::string& name, std::optional<CAmount>& fee) const
{
    if (!IsArgSet("-" + name)) return true;
    CAmount amount = 0;
    if (!ParseMoney(GetArg("-" + name, ""), amount)) return false;
    fee = amount;
    return true;
}

bool NodeArgsManager::IsWalletDisabled() const
{
    return GetBoolArg("-disablewallet", DEFAULT_DISABLE_WALLET);
}

WalletOptions NodeArgsManager::BuildWalletOptions() const
{
    WalletOptions options;
    options.wallet_files = GetArgs("-wallet");
    options.salvage_wallet = GetBoolArg("-salvagewallet", options.salvage_wallet);
    options.zap_wallet_txes = GetBoolArg("-zapwallettxes", options.zap_wallet_txes);
    options.zap_keep_metadata = GetArg("-zapwallettxes", "1") != "2";
    if (IsArgSet("-upgradewallet")) {
        options.upgrade_wallet = GetBoolArg("-upgradewallet", false);
        options.upgrade_wallet_version = GetArg("-upgradewallet", 0);
    }
    if (IsArgSet("-usehd")) {
        options.use_hd = GetBoolArg("-usehd", true);
    }

    // Messages are translated only on failure: a static test wallet's options are built before the translation signal exists.
    if (!ParseWalletFee("mintxfee", options.min_tx_fee) || (options.min_tx_fee && *options.min_tx_fee == 0)) {
        throw OptionsError(AmountErrMsg("mintxfee", GetArg("-mintxfee", "")));
    }
    if (!ParseWalletFee("fallbackfee", options.fallback_fee)) {
        throw OptionsError(strprintf(_("Invalid amount for -fallbackfee=<amount>: '%s'"), GetArg("-fallbackfee", "")));
    }
    if (!ParseWalletFee("discardfee", options.discard_fee)) {
        throw OptionsError(strprintf(_("Invalid amount for -discardfee=<amount>: '%s'"), GetArg("-discardfee", "")));
    }
    if (!ParseWalletFee("paytxfee", options.pay_tx_fee)) {
        throw OptionsError(AmountErrMsg("paytxfee", GetArg("-paytxfee", "")));
    }

    options.confirm_target = GetArg("-txconfirmtarget", options.confirm_target);
    options.spend_zero_conf_change = GetBoolArg("-spendzeroconfchange", options.spend_zero_conf_change);
    options.signal_rbf = GetBoolArg("-walletrbf", options.signal_rbf);
    if (IsArgSet("-rescan")) {
        options.rescan = GetBoolArg("-rescan", false);
    }
    options.broadcast = GetBoolArg("-walletbroadcast", options.broadcast);
    options.keypool_size = GetArg("-keypool", options.keypool_size);
    options.reject_long_chains = GetBoolArg("-walletrejectlongchains", options.reject_long_chains);
    options.avoid_partial_spends = GetBoolArg("-avoidpartialspends", options.avoid_partial_spends);
    options.flush_wallet = GetBoolArg("-flushwallet", options.flush_wallet);
    options.priv_db = GetBoolArg("-privdb", options.priv_db);
    options.db_log_size = GetArg("-dblogsize", options.db_log_size);
    return options;
}

NodeArgsManager::StartupOptions NodeArgsManager::BuildStartupOptions() const
{
    StartupOptions options;
    options.sysperms = GetBoolArg("-sysperms", options.sysperms);
    options.mock_time = GetArg("-mocktime", options.mock_time);
    if (IsArgSet("-datadir") && !fs::path(GetArg("-datadir", "")).is_absolute()) {
        options.relative_data_dir = GetArg("-datadir", "");
    }
    options.txindex = GetBoolArg("-txindex", options.txindex);
    options.block_notify = GetArg("-blocknotify", options.block_notify);
    return options;
}

BlockImporter::Options NodeArgsManager::BuildBlockImportOptions() const
{
    BlockImporter::Options options;
    for (const std::string& file : GetArgs("-loadblock")) {
        options.load_blocks.emplace_back(file);
    }
    options.stop_after_import = GetBoolArg("-stopafterblockimport", options.stop_after_import);
    options.persist_mempool = GetBoolArg("-persistmempool", options.persist_mempool);
    options.bootstrap_file = FederationParams().Paths().BootstrapFile();
    options.bootstrap_old_file = FederationParams().Paths().BootstrapOldFile();
    return options;
}

ChainServicesManager::Options NodeArgsManager::BuildChainServicesOptions() const
{
    ChainServicesManager::Options options;
    options.txindex = GetBoolArg("-txindex", options.txindex);
    options.txindex_cache_size = static_cast<uint64_t>(CacheSettings(*this).nTxIndexCache);
    return options;
}
