// Copyright (c) 2019-2022 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <txdb.h>
#include <test/test_tapyrus.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(txdb_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(txdb_default_batch_size)
{
    // Port of bitcoin/bitcoin#31645: default raised from 16 MiB to 32 MiB to
    // reduce per-write LevelDB overhead during UTXO flushes in IBD.
    BOOST_CHECK_EQUAL(nDefaultDbBatchSize, int64_t{32} << 20);
}

BOOST_AUTO_TEST_SUITE_END()
