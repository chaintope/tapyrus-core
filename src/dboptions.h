// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef TAPYRUS_DBOPTIONS_H
#define TAPYRUS_DBOPTIONS_H

#include <cstddef>
#include <cstdint>

//! -dbbatchsize default (bytes)
static const int64_t nDefaultDbBatchSize = 32 << 20;

/** What every database is opened with; NodeArgsManager reads it once at start-up. */
struct DBOptions {
    //! -forcecompactdb: compact the whole database when it is opened.
    bool force_compact{false};
};

/** How the coins database writes its changes; NodeArgsManager reads it once at start-up. */
struct CoinsViewOptions {
    //! -dbbatchsize: bytes written per batch when flushing the coins cache.
    uint64_t batch_write_bytes{nDefaultDbBatchSize};
    //! -dbcrashratio: for testing, exit after one partial batch in this many; 0 never.
    int32_t simulate_crash_ratio{0};
};

#endif // TAPYRUS_DBOPTIONS_H
