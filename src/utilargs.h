// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2018 The Bitcoin Core developers
// Copyright (c) 2018-2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

/**
 * Command-line and config-file argument parsing shared by every executable.
 */
#ifndef TAPYRUS_UTILARGS_H
#define TAPYRUS_UTILARGS_H

#include <fs.h>
#include <sync.h>
#include <tapyrusmodes.h>

#include <istream>
#include <map>
#include <set>
#include <stdexcept>
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

class FileSystemPaths;

inline bool IsSwitchChar(char c)
{
#ifdef WIN32
    return c == '-' || c == '/';
#else
    return c == '-';
#endif
}

enum class OptionsCategory {
    OPTIONS,
    CONNECTION,
    WALLET,
    WALLET_DEBUG_TEST,
    ZMQ,
    DEBUG_TEST,
    CHAINPARAMS,
    NODE_RELAY,
    BLOCK_CREATION,
    RPC,
    GUI,
    COMMANDS,
    REGISTER_COMMANDS,
    GENESIS,

    HIDDEN // Always the last option to avoid printing these in the help
};

/** A component's options could not be read from the arguments; init reports it and shuts down. */
class OptionsError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

class ArgsManager
{
protected:
    friend class ArgsManagerHelper;

    struct Arg
    {
        std::string m_help_param;
        std::string m_help_text;
        bool m_debug_only;
        bool m_sensitive; //!< Value is secret (such as a password) and is not logged.

        Arg(std::string help_param, std::string help_text, bool debug_only, bool sensitive) : m_help_param(std::move(help_param)), m_help_text(std::move(help_text)), m_debug_only(debug_only), m_sensitive(sensitive) {};
    };

    mutable RecursiveMutex cs_args;
    std::map<std::string, std::vector<std::string>> m_override_args;
    std::map<std::string, std::vector<std::string>> m_config_args;
    std::string m_network;
    std::set<std::string> m_network_only_args;
    std::map<OptionsCategory, std::map<std::string, Arg>> m_available_args;

    /** The registered argument for a "-name" or "-section.name" key, or nullptr if unknown. */
    const Arg* FindArg(const std::string& key) const;
    void LogArgsPrefix(const std::string& prefix, const std::map<std::string, std::vector<std::string>>& args) const;

    bool ReadConfigStream(std::istream& stream, std::string& error, bool ignore_invalid_keys = false);

public:
    ArgsManager();

    /**
     * Select the network in use
     */
    void SelectConfigNetwork(const std::string& network);

    bool ParseParameters(int argc, const char* const argv[], std::string& error);
    bool ReadConfigFiles(std::string& error, bool ignore_invalid_keys = false);

    /**
     * Log warnings for options in m_section_only_args when
     * they are specified in the default section but not overridden
     * on the command line or in a network-specific section in the
     * config file.
     */
    void WarnForSectionOnlyArgs();

    /**
     * Return a vector of strings of the given argument
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @return command-line arguments
     */
    std::vector<std::string> GetArgs(const std::string& strArg) const;

    /**
     * Return true if the given argument has been manually set
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @return true if the argument has been set
     */
    bool IsArgSet(const std::string& strArg) const;

    /**
     * Return true if the argument was originally passed as a negated option,
     * i.e. -nofoo.
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @return true if the argument was passed negated
     */
    bool IsArgNegated(const std::string& strArg) const;

    /**
     * Return string argument or default value
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @param strDefault (e.g. "1")
     * @return command-line argument or default value
     */
    std::string GetArg(const std::string& strArg, const std::string& strDefault) const;

    /**
     * Return integer argument or default value
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @param nDefault (e.g. 1)
     * @return command-line argument (0 if invalid number) or default value
     */
    int64_t GetArg(const std::string& strArg, int64_t nDefault) const;

    /**
     * Return whether an integer argument is within the expected range
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @param min (e.g. 1)
     * @param max (e.g. 4294967295)
     * @param nDefault (e.g. 0)
     * @param value return value assigned to this arg
     * @return true if the value is in range. false otherwise(even when not found)
     */
    bool IsGetArgInRange(const std::string& strArg, const int64_t min, const int64_t max, const int64_t nDefault, int64_t& value) const;

    /**
     * Return boolean argument or default value
     *
     * @param strArg Argument to get (e.g. "-foo")
     * @param fDefault (true or false)
     * @return command-line argument or default value
     */
    bool GetBoolArg(const std::string& strArg, bool fDefault) const;

    /**
     * Set an argument if it doesn't already have a value
     *
     * @param strArg Argument to set (e.g. "-foo")
     * @param strValue Value (e.g. "1")
     * @return true if argument gets set, false if it already had a value
     */
    bool SoftSetArg(const std::string& strArg, const std::string& strValue);

    /**
     * Set a boolean argument if it doesn't already have a value
     *
     * @param strArg Argument to set (e.g. "-foo")
     * @param fValue Value (e.g. false)
     * @return true if argument gets set, false if it already had a value
     */
    bool SoftSetBoolArg(const std::string& strArg, bool fValue);

    // Forces an arg setting. Called by SoftSetArg() if the arg hasn't already
    // been set. Also called directly in testing.
    void ForceSetArg(const std::string& strArg, const std::string& strValue);

    /**
     * Looks for -dev and returns the appropriate chain name.
     * @return TAPYRUS_OP_MODE::PROD by default; TAPYRUS_OP_MODE::DEV id -dev was given;
     */
    TAPYRUS_OP_MODE GetChainMode() const;

    /**
     * Reads -networkid, or the mode's default network id.
     * @return false, with error set, when it is outside 1 to 4294967295.
     */
    bool GetNetworkId(TAPYRUS_OP_MODE mode, uint32_t& network_id, std::string& error) const;

    //! -datadir made absolute, or the platform default; empty when -datadir is not a directory.
    fs::path GetDataDirBase() const;

    //! The paths -datadir, -blocksdir, -conf, -pid and -rpccookiefile name, outside any network's directory.
    FileSystemPaths BuildFileSystemPaths() const;

    /**
     * Add argument. A sensitive argument's value (such as a password) is never logged.
     */
    void AddArg(const std::string& name, const std::string& help, const bool debug_only, const OptionsCategory& cat, const bool sensitive = false);

    /**
     * Log the config file options and the command line arguments, useful for
     * troubleshooting. Sensitive values are logged as ****.
     */
    void LogArgs() const;

    /**
     * Add many hidden arguments
     */
    void AddHiddenArgs(const std::vector<std::string>& args);

    /**
     * Clear available arguments
     */
    void ClearArgs() { LOCK(cs_args); m_available_args.clear(); }

    /**
     * Get the help string
     */
    std::string GetHelpMessage() const;

    /**
     * Check whether we know of this arg
     */
    bool IsArgKnown(const std::string& key) const;

    /**
     * Clear test arguments
     */
    void ClearOverrideArgs() { LOCK(cs_args); m_override_args.clear(); }
};

/**
 * @return true if help has been requested via a command-line arg
 */
bool HelpRequested(const ArgsManager& args);

/**
 * Format a string to be used as group of options in help messages
 *
 * @param message Group name (e.g. "RPC server options:")
 * @return the formatted string
 */
std::string HelpMessageGroup(const std::string& message);

/**
 * Format a string to be used as option description in help messages
 *
 * @param option Option message (e.g. "-rpcuser=<user>")
 * @param message Option description (e.g. "Username for JSON-RPC connections")
 * @return the formatted string
 */
std::string HelpMessageOpt(const std::string& option, const std::string& message);

#endif // TAPYRUS_UTILARGS_H
