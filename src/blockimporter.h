// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_BLOCKIMPORTER_H
#define TAPYRUS_BLOCKIMPORTER_H

#include <fs.h>
#include <policy/policysettings.h>

#include <atomic>
#include <vector>

class BlockFileManager;
class ChainNotifications;
class ChainstateManager;

/**
 * Brings the chain up to date with the blocks on disk at start-up: reindexes
 * the block files when the chain is reindexing, imports bootstrap.dat and the
 * -loadblock files, connects the best chain, and then loads the mempool.
 * ChainServicesManager runs it on its import thread.
 */
class BlockImporter
{
public:
    //! Default for -stopafterblockimport.
    static constexpr bool DEFAULT_STOP_AFTER_IMPORT{false};

    struct Options {
        //! -loadblock: block files imported after the reindex.
        std::vector<fs::path> load_blocks;
        //! -stopafterblockimport: request a shutdown once the blocks are imported.
        bool stop_after_import{DEFAULT_STOP_AFTER_IMPORT};
        //! -persistmempool: load the saved mempool once the blocks are imported.
        bool persist_mempool{DEFAULT_PERSIST_MEMPOOL};
        //! Imported when it exists, then renamed to bootstrap_old_file.
        fs::path bootstrap_file;
        fs::path bootstrap_old_file;
    };

    /** Builds the options from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
    class OptionsBuilder
    {
    public:
        virtual Options BuildBlockImportOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    //! Requests a shutdown through notifications when the import fails or -stopafterblockimport is set.
    BlockImporter(const OptionsBuilder& builder, ChainstateManager& chainman, ChainNotifications& notifications);
    BlockImporter(const BlockImporter&) = delete;
    BlockImporter& operator=(const BlockImporter&) = delete;

    //! Runs the import on the calling thread.
    //! @return true when the import ran to its end and the node goes on; false when it was interrupted, failed
    //! or -stopafterblockimport ends the node.
    bool Import();
    //! Set once the mempool was loaded, or loading was skipped, with no shutdown requested; until then it is not saved.
    bool IsMempoolLoaded() const { return m_mempool_loaded; }

private:
    //! Marks the block files as importing while it exists.
    class ImportingNow
    {
    public:
        explicit ImportingNow(BlockFileManager& block_files);
        ~ImportingNow();
        ImportingNow(const ImportingNow&) = delete;
        ImportingNow& operator=(const ImportingNow&) = delete;

    private:
        BlockFileManager& m_block_files;
    };

    //! Whether a shutdown was requested; logs it, so the import can stop where it is.
    bool Interrupted() const;

    const Options m_options;
    ChainstateManager& m_chainman;
    ChainNotifications& m_notifications;
    std::atomic<bool> m_mempool_loaded{false};
};

#endif // TAPYRUS_BLOCKIMPORTER_H
