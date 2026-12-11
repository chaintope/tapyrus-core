// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <nodeargsmanager.h>
#include <noui.h>
#include <test/test_tapyrus.h>
#include <ui_interface.h>

#include <boost/signals2/connection.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace {
/** Records the start-up warnings; noui would print them to the console. */
class WarningsTestingSetup : public BasicTestingSetup
{
public:
    WarningsTestingSetup() { noui_test_redirect(); }
    ~WarningsTestingSetup() { noui_reconnect(); }

    //! How many warnings mentioning text were shown.
    size_t Shown(const std::string& text) const
    {
        return std::count_if(m_shown.begin(), m_shown.end(), [&](const std::string& message) { return message.find(text) != std::string::npos; });
    }

    std::vector<std::string> m_shown;
    const boost::signals2::scoped_connection m_box{uiInterface.ThreadSafeMessageBox.connect(
        [this](const std::string& message, const std::string&, unsigned int) { m_shown.push_back(message); return false; })};
};

const std::string NO_ONION_BIND{"No onion bind is given"};
} // namespace

BOOST_FIXTURE_TEST_SUITE(nodeargsmanager_tests, WarningsTestingSetup)

BOOST_AUTO_TEST_CASE(options_built_twice_warn_once)
{
    // A clearnet -bind and no onion bind: the Tor onion service forwards to the clearnet listener.
    NodeArgsManager args;
    args.ForceSetArg("-bind", "127.0.0.1:18444");
    args.BuildConnmanOptions();
    args.BuildConnmanOptions();
    BOOST_CHECK_EQUAL(Shown(NO_ONION_BIND), 1U);
}

BOOST_AUTO_TEST_CASE(each_arguments_manager_warns_for_itself)
{
    NodeArgsManager first;
    first.ForceSetArg("-bind", "127.0.0.1:18444");
    first.BuildConnmanOptions();
    NodeArgsManager second;
    second.ForceSetArg("-bind", "127.0.0.1:18444");
    second.BuildConnmanOptions();
    BOOST_CHECK_EQUAL(Shown(NO_ONION_BIND), 2U);
}

BOOST_AUTO_TEST_CASE(options_without_a_warning_show_none)
{
    NodeArgsManager args;
    args.ForceSetArg("-bind", "127.0.0.1:18444=onion");
    args.BuildConnmanOptions();
    BOOST_CHECK_EQUAL(Shown(NO_ONION_BIND), 0U);
}

BOOST_AUTO_TEST_SUITE_END()
