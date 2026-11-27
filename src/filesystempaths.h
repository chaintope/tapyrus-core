// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_FILESYSTEMPATHS_H
#define TAPYRUS_FILESYSTEMPATHS_H

#include <fs.h>

#include <optional>
#include <stdint.h>
#include <string>

/**
 * Where the node keeps its files. Each executable has its ArgsManager build
 * one once the config file is read; the federation params keep a copy
 * completed with the network's directory, so every path below the data
 * directory is the same for the whole process.
 */
class FileSystemPaths
{
public:
    static constexpr const char* DEFAULT_CONF_FILE = "tapyrus.conf";
    static constexpr const char* DEFAULT_PID_FILE = "tapyrus.pid";
    static constexpr const char* DEFAULT_RPC_COOKIE_FILE = ".cookie";
    static constexpr const char* DEFAULT_DEBUG_LOG_FILE = "debug.log";

    struct Options {
        //! Empty when -datadir is not a directory.
        fs::path data_dir;
        //! Empty for block files in the data directory.
        fs::path blocks_dir;
        //! Relative to data_dir unless absolute.
        fs::path config_file;
        //! Relative to the network's directory unless absolute.
        fs::path pid_file;
        //! Relative to the network's directory unless absolute.
        fs::path rpc_cookie_file;
        //! Relative to the network's directory unless absolute.
        fs::path debug_log_file;
        //! -networkid when it is set, which names the genesis file after it.
        std::optional<int64_t> genesis_network_id;
        //! -walletdir when it is set.
        std::optional<fs::path> wallet_dir;
    };

    //! The platform's default data directory, which may not exist yet.
    static fs::path DefaultDataDir();
#ifdef WIN32
    static fs::path SpecialFolderPath(int nFolder, bool fCreate = true);
#endif
    //! Creates dir, with a wallets directory inside when dir is new.
    static void CreateDataDir(const fs::path& dir);

    //! No paths, for tools that never touch the data directory.
    FileSystemPaths() = default;
    //! The paths outside any network's directory.
    explicit FileSystemPaths(const Options& options);
    //! base, with the network's directories below its data and blocks directories.
    FileSystemPaths(const FileSystemPaths& base, const std::string& net_dir_name);

    //! Creates the data, network and blocks directories, with a wallets directory in each new data directory.
    void CreateDirectories() const;

    //! The data directory shared by every network.
    const fs::path& DataDir() const { return m_data_dir; }
    //! This network's directory inside the data directory.
    const fs::path& NetDataDir() const { return m_net_data_dir; }
    //! This network's block files; empty when -blocksdir is not a directory.
    const fs::path& BlocksDir() const { return m_blocks_dir; }
    const fs::path& ConfigFile() const { return m_config_file; }
    fs::path PidFile() const { return AbsPathForConfigVal(m_pid_file); }
    fs::path RpcCookieFile(bool temp = false) const;
    fs::path DebugLogFile() const { return AbsPathForConfigVal(m_debug_log_file); }
    //! genesis.dat, or genesis.<networkid> when -networkid is set, in the shared data directory.
    fs::path GenesisFile() const;

    //! The lock file this network's directory holds while a node uses it.
    fs::path LockFile() const { return m_net_data_dir / LOCK_FILE; }
    //! This network's wallets directory, which the wallet uses when it exists.
    fs::path WalletsDir() const { return m_net_data_dir / WALLETS_DIR; }
    /**
     * Where the wallets are: -walletdir, or else the wallets directory if it exists, or else the network's
     * directory. Empty, deliberately invalid, when -walletdir is not a directory.
     */
    fs::path WalletDir() const;
    fs::path MempoolFile() const { return m_net_data_dir / MEMPOOL_FILE; }
    //! Where a new mempool file is written before it replaces the old one.
    fs::path MempoolTempFile() const { return m_net_data_dir / MEMPOOL_TEMP_FILE; }
    fs::path PeersFile() const { return m_net_data_dir / PEERS_FILE; }
    fs::path BanlistFile() const { return m_net_data_dir / BANLIST_FILE; }
    fs::path FeeEstimatesFile() const { return m_net_data_dir / FEE_ESTIMATES_FILE; }
    fs::path BootstrapFile() const { return m_net_data_dir / BOOTSTRAP_FILE; }
    //! Where a bootstrap file is moved once it is imported.
    fs::path BootstrapOldFile() const { return m_net_data_dir / BOOTSTRAP_OLD_FILE; }
    fs::path OnionPrivateKeyFile() const { return m_net_data_dir / ONION_PRIVATE_KEY_FILE; }
    fs::path GuiSettingsBackupFile() const { return m_net_data_dir / GUI_SETTINGS_BACKUP_FILE; }
    fs::path ChainstateDir() const { return m_net_data_dir / CHAINSTATE_DIR; }
    //! The block index stays in the network's directory even with -blocksdir.
    fs::path BlockIndexDir() const { return m_net_data_dir / BLOCKS_DIR / BLOCK_INDEX_DIR; }
    fs::path TxIndexDir() const { return m_net_data_dir / INDEXES_DIR / TXINDEX_DIR; }

    //! path, or path below the network's (or, without net_specific, the shared) data directory when it is relative.
    fs::path AbsPathForConfigVal(const fs::path& path, bool net_specific = true) const;

private:
    static constexpr const char* GENESIS_FILE = "genesis.dat";
    //! genesis.<networkid> names the genesis file of a network set with -networkid.
    static constexpr const char* GENESIS_FILE_PREFIX = "genesis.";
    static constexpr const char* RPC_COOKIE_TEMP_SUFFIX = ".tmp";
    static constexpr const char* LOCK_FILE = ".lock";
    static constexpr const char* WALLETS_DIR = "wallets";
    static constexpr const char* MEMPOOL_FILE = "mempool.dat";
    static constexpr const char* MEMPOOL_TEMP_FILE = "mempool.dat.new";
    static constexpr const char* PEERS_FILE = "peers.dat";
    static constexpr const char* BANLIST_FILE = "banlist.dat";
    static constexpr const char* FEE_ESTIMATES_FILE = "fee_estimates.dat";
    static constexpr const char* BOOTSTRAP_FILE = "bootstrap.dat";
    static constexpr const char* BOOTSTRAP_OLD_FILE = "bootstrap.dat.old";
    static constexpr const char* ONION_PRIVATE_KEY_FILE = "onion_v3_private_key";
    static constexpr const char* GUI_SETTINGS_BACKUP_FILE = "guisettings.ini.bak";
    static constexpr const char* CHAINSTATE_DIR = "chainstate";
    static constexpr const char* BLOCKS_DIR = "blocks";
    static constexpr const char* BLOCK_INDEX_DIR = "index";
    static constexpr const char* INDEXES_DIR = "indexes";
    static constexpr const char* TXINDEX_DIR = "txindex";

    fs::path m_data_dir;
    //! -blocksdir made absolute, or the data directory.
    fs::path m_blocks_dir_base;
    bool m_blocks_dir_valid{true};
    fs::path m_config_file;
    fs::path m_pid_file;
    fs::path m_rpc_cookie_file;
    fs::path m_debug_log_file;
    std::optional<int64_t> m_genesis_network_id;
    std::optional<fs::path> m_wallet_dir;
    fs::path m_net_data_dir;
    fs::path m_blocks_dir;
};

#endif // TAPYRUS_FILESYSTEMPATHS_H
