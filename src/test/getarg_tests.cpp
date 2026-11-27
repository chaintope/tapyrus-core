// Copyright (c) 2012-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <util.h>
#include <test/test_tapyrus.h>

#include <string>
#include <vector>

#include <boost/algorithm/string.hpp>
#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(getarg_tests, BasicTestingSetup)

static void ResetArgs(ArgsManager& args, const std::string& strArg)
{
    std::vector<std::string> vecArg;
    if (strArg.size()) {
      boost::split(vecArg, strArg, IsSpace, boost::token_compress_on);
    }

    // Insert dummy executable name:
    vecArg.insert(vecArg.begin(), "testtapyrus");

    // Convert to char*:
    std::vector<const char*> vecChar;
    for (std::string& s : vecArg)
        vecChar.push_back(s.c_str());

    std::string error;
    args.ParseParameters(vecChar.size(), vecChar.data(), error);
}

static void SetupArgs(ArgsManager& argsman, const std::vector<std::string>& args)
{
    argsman.ClearArgs();
    for (const std::string& arg : args) {
        argsman.AddArg(arg, "", false, OptionsCategory::OPTIONS);
    }
}

BOOST_AUTO_TEST_CASE(boolarg)
{
    SetupArgs(m_args, {"-foo"});
    ResetArgs(m_args, "-foo");
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));

    BOOST_CHECK(!m_args.GetBoolArg("-fo", false));
    BOOST_CHECK(m_args.GetBoolArg("-fo", true));

    BOOST_CHECK(!m_args.GetBoolArg("-fooo", false));
    BOOST_CHECK(m_args.GetBoolArg("-fooo", true));

    ResetArgs(m_args, "-foo=0");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

    ResetArgs(m_args, "-foo=1");
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));

    // New 0.6 feature: auto-map -nosomething to !-something:
    ResetArgs(m_args, "-nofoo");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

    ResetArgs(m_args, "-nofoo=1");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

    ResetArgs(m_args, "-foo -nofoo");  // -nofoo should win
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

    ResetArgs(m_args, "-foo=1 -nofoo=1");  // -nofoo should win
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

    ResetArgs(m_args, "-foo=0 -nofoo=0");  // -nofoo=0 should win
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));

    // New 0.6 feature: treat -- same as -:
    ResetArgs(m_args, "--foo=1");
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));

    ResetArgs(m_args, "--nofoo=1");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

}

BOOST_AUTO_TEST_CASE(stringarg)
{
    SetupArgs(m_args, {"-foo", "-bar"});
    ResetArgs(m_args, "");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", ""), "");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", "eleven"), "eleven");

    ResetArgs(m_args, "-foo -bar");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", ""), "");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", "eleven"), "");

    ResetArgs(m_args, "-foo=");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", ""), "");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", "eleven"), "");

    ResetArgs(m_args, "-foo=11");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", ""), "11");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", "eleven"), "11");

    ResetArgs(m_args, "-foo=eleven");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", ""), "eleven");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", "eleven"), "eleven");

}

BOOST_AUTO_TEST_CASE(intarg)
{
    SetupArgs(m_args, {"-foo", "-bar"});
    ResetArgs(m_args, "");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", 11), 11);
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", 0), 0);

    ResetArgs(m_args, "-foo -bar");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", 11), 0);
    BOOST_CHECK_EQUAL(m_args.GetArg("-bar", 11), 0);

    ResetArgs(m_args, "-foo=11 -bar=12");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", 0), 11);
    BOOST_CHECK_EQUAL(m_args.GetArg("-bar", 11), 12);

    ResetArgs(m_args, "-foo=NaN -bar=NotANumber");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", 1), 0);
    BOOST_CHECK_EQUAL(m_args.GetArg("-bar", 11), 0);
}

BOOST_AUTO_TEST_CASE(doubledash)
{
    SetupArgs(m_args, {"-foo", "-bar"});
    ResetArgs(m_args, "--foo");
    BOOST_CHECK_EQUAL(m_args.GetBoolArg("-foo", false), true);

    ResetArgs(m_args, "--foo=verbose --bar=1");
    BOOST_CHECK_EQUAL(m_args.GetArg("-foo", ""), "verbose");
    BOOST_CHECK_EQUAL(m_args.GetArg("-bar", 0), 1);
}

BOOST_AUTO_TEST_CASE(boolargno)
{
    SetupArgs(m_args, {"-foo", "-bar"});
    ResetArgs(m_args, "-nofoo");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));

    ResetArgs(m_args, "-nofoo=1");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));

    ResetArgs(m_args, "-nofoo=0");
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));

    ResetArgs(m_args, "-foo --nofoo"); // --nofoo should win
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));

    ResetArgs(m_args, "-nofoo -foo"); // foo always wins:
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
}

// InterpretBool must accept common boolean word spellings in any case.
// Previously std::from_chars silently returned 0 for non-numeric strings,
// so -persistmempool=true (and similar) were silently treated as false.
BOOST_AUTO_TEST_CASE(boolarg_word_spellings)
{
    SetupArgs(m_args, {"-foo"});

    // True spellings
    for (const std::string& s : {"-foo=true", "-foo=True", "-foo=TRUE",
                                  "-foo=yes",  "-foo=Yes",  "-foo=YES",
                                  "-foo=on",   "-foo=On",   "-foo=ON"}) {
        ResetArgs(m_args, s);
        BOOST_CHECK_MESSAGE(m_args.GetBoolArg("-foo", false), s + " should be true");
        BOOST_CHECK_MESSAGE(m_args.GetBoolArg("-foo", true),  s + " should be true");
    }

    // False spellings
    for (const std::string& s : {"-foo=false", "-foo=False", "-foo=FALSE",
                                  "-foo=no",    "-foo=No",    "-foo=NO",
                                  "-foo=off",   "-foo=Off",   "-foo=OFF"}) {
        ResetArgs(m_args, s);
        BOOST_CHECK_MESSAGE(!m_args.GetBoolArg("-foo", false), s + " should be false");
        BOOST_CHECK_MESSAGE(!m_args.GetBoolArg("-foo", true),  s + " should be false");
    }

    // Numeric values still work
    ResetArgs(m_args, "-foo=1");
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
    ResetArgs(m_args, "-foo=0");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    ResetArgs(m_args, "-foo=42");
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));

    // Unrecognised value is treated as false (with a logged warning)
    ResetArgs(m_args, "-foo=banana");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));

    // -nofoo=true negates correctly: InterpretBool("true")==true, then negated → false
    SetupArgs(m_args, {"-foo", "-bar"});
    ResetArgs(m_args, "-nofoo=true");
    BOOST_CHECK(!m_args.GetBoolArg("-foo", true));
    BOOST_CHECK(!m_args.GetBoolArg("-foo", false));

    ResetArgs(m_args, "-nofoo=false");
    BOOST_CHECK(m_args.GetBoolArg("-foo", false));
    BOOST_CHECK(m_args.GetBoolArg("-foo", true));
}

BOOST_AUTO_TEST_SUITE_END()
