// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2019-2021 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <filesystempaths.h>

#include <logging.h>

#include <cstdlib>
#include <cstring>
#include <string>

#ifdef WIN32
#ifdef _MSC_VER
#pragma warning(disable:4786)
#pragma warning(disable:4804)
#pragma warning(disable:4805)
#pragma warning(disable:4717)
#endif

#ifdef _WIN32_WINNT
#undef _WIN32_WINNT
#endif
#define _WIN32_WINNT 0x0501

#ifdef _WIN32_IE
#undef _WIN32_IE
#endif
#define _WIN32_IE 0x0501

#define WIN32_LEAN_AND_MEAN 1
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <shlobj.h>
#endif

fs::path FileSystemPaths::DefaultDataDir()
{
    // Windows < Vista: C:\Documents and Settings\Username\Application Data\Tapyrus
    // Windows >= Vista: C:\Users\Username\AppData\Roaming\Tapyrus
    // Mac: ~/Library/Application Support/Tapyrus
    // Unix: ~/.tapyrus
#ifdef WIN32
    // Windows
    return SpecialFolderPath(CSIDL_APPDATA) / "Tapyrus";
#else
    fs::path pathRet;
    char* pszHome = getenv("HOME");
    if (pszHome == nullptr || strlen(pszHome) == 0)
        pathRet = fs::path("/");
    else
        pathRet = fs::path(pszHome);
#ifdef __APPLE__
    // Mac
    return pathRet / "Library/Application Support/Tapyrus";
#else
    // Unix
    return pathRet / ".tapyrus";
#endif
#endif
}

FileSystemPaths::FileSystemPaths(const Options& options)
    : m_data_dir(options.data_dir),
      m_blocks_dir_base(options.blocks_dir.empty() ? options.data_dir : options.blocks_dir),
      m_blocks_dir_valid(options.blocks_dir.empty() || fs::is_directory(options.blocks_dir)),
      m_pid_file(options.pid_file),
      m_rpc_cookie_file(options.rpc_cookie_file),
      m_debug_log_file(options.debug_log_file),
      m_genesis_network_id(options.genesis_network_id),
      m_wallet_dir(options.wallet_dir)
{
    m_config_file = AbsPathForConfigVal(options.config_file, /*net_specific=*/false);
}

FileSystemPaths::FileSystemPaths(const FileSystemPaths& base, const std::string& net_dir_name)
    : FileSystemPaths(base)
{
    m_net_data_dir = m_data_dir / net_dir_name;
    if (m_blocks_dir_valid) {
        m_blocks_dir = m_blocks_dir_base / net_dir_name / BLOCKS_DIR;
    }
}

void FileSystemPaths::CreateDataDir(const fs::path& dir)
{
    if (fs::create_directories(dir)) {
        // This is the first run, create wallets subdirectory too
        fs::create_directories(dir / WALLETS_DIR);
    }
}

void FileSystemPaths::CreateDirectories() const
{
    CreateDataDir(m_data_dir);
    CreateDataDir(m_net_data_dir);
    if (!m_blocks_dir.empty()) {
        fs::create_directories(m_blocks_dir);
    }
}

fs::path FileSystemPaths::RpcCookieFile(bool temp) const
{
    fs::path file = m_rpc_cookie_file;
    if (temp) {
        file += RPC_COOKIE_TEMP_SUFFIX;
    }
    return AbsPathForConfigVal(file);
}

fs::path FileSystemPaths::WalletDir() const
{
    if (m_wallet_dir) {
        return fs::is_directory(*m_wallet_dir) ? *m_wallet_dir : fs::path();
    }
    return fs::is_directory(WalletsDir()) ? WalletsDir() : m_net_data_dir;
}

fs::path FileSystemPaths::GenesisFile() const
{
    if (m_genesis_network_id) {
        return m_data_dir / (GENESIS_FILE_PREFIX + std::to_string(*m_genesis_network_id));
    }
    return m_data_dir / GENESIS_FILE;
}

#ifdef WIN32
fs::path FileSystemPaths::SpecialFolderPath(int nFolder, bool fCreate)
{
    char pszPath[MAX_PATH] = "";

    if(SHGetSpecialFolderPathA(nullptr, pszPath, nFolder, fCreate))
    {
        return fs::path(pszPath);
    }

    LogPrintf("SHGetSpecialFolderPathA() failed, could not obtain requested path.\n");
    return fs::path("");
}
#endif

fs::path FileSystemPaths::AbsPathForConfigVal(const fs::path& in_path, bool net_specific) const
{
    if (in_path.is_absolute()) {
        return in_path;
    }
    return fs::absolute((net_specific ? m_net_data_dir : m_data_dir) / in_path);
}
