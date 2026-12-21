// Copyright (c) 2015-2018 The Bitcoin Core developers
// Copyright (c) 2019-2020 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>

#include <crypto/sha256.h>
#include <eccverifyhandle.h>
#include <federationparams.h>
#include <genesisfile.h>
#include <key.h>
#include <policy/policysettings.h>
#include <utilstrencodings.h>
#include <validation.h>
#include <streams.h>
#include <bench/benchoptionsbuilder.h>
#include <utilargs.h>

#include <memory>

static const int64_t DEFAULT_BENCH_EVALUATIONS = 5;
static const char* DEFAULT_BENCH_FILTER = ".*";
static const char* DEFAULT_BENCH_SCALING = "1.0";
static const char* DEFAULT_BENCH_PRINTER = "console";
static const char* DEFAULT_PLOT_PLOTLYURL = "https://cdn.plot.ly/plotly-latest.min.js";
static const int64_t DEFAULT_PLOT_WIDTH = 1024;
static const int64_t DEFAULT_PLOT_HEIGHT = 768;

static void SetupBenchArgs(ArgsManager& args)
{
    args.AddArg("-?", "Print this help message and exit", false, OptionsCategory::OPTIONS);
    args.AddArg("-list", "List benchmarks without executing them. Can be combined with -scaling and -filter", false, OptionsCategory::OPTIONS);
    args.AddArg("-evals=<n>", strprintf("Number of measurement evaluations to perform. (default: %u)", DEFAULT_BENCH_EVALUATIONS), false, OptionsCategory::OPTIONS);
    args.AddArg("-filter=<regex>", strprintf("Regular expression filter to select benchmark by name (default: %s)", DEFAULT_BENCH_FILTER), false, OptionsCategory::OPTIONS);
    args.AddArg("-scaling=<n>", strprintf("Scaling factor for benchmark's runtime (default: %u)", DEFAULT_BENCH_SCALING), false, OptionsCategory::OPTIONS);
    args.AddArg("-printer=(console|plot)", strprintf("Choose printer format. console: print data to console. plot: Print results as HTML graph (default: %s)", DEFAULT_BENCH_PRINTER), false, OptionsCategory::OPTIONS);
    args.AddArg("-plot-plotlyurl=<uri>", strprintf("URL to use for plotly.js (default: %s)", DEFAULT_PLOT_PLOTLYURL), false, OptionsCategory::OPTIONS);
    args.AddArg("-plot-width=<x>", strprintf("Plot width in pixel (default: %u)", DEFAULT_PLOT_WIDTH), false, OptionsCategory::OPTIONS);
    args.AddArg("-plot-height=<x>", strprintf("Plot height in pixel (default: %u)", DEFAULT_PLOT_HEIGHT), false, OptionsCategory::OPTIONS);

    // Hidden
    args.AddArg("-h", "", false, OptionsCategory::HIDDEN);
    args.AddArg("-help", "", false, OptionsCategory::HIDDEN);
}

static fs::path SetDataDir(ArgsManager& args)
{
    fs::path ret = fs::temp_directory_path() / "bench_tapyrus" / "lock_path";
    fs::create_directories(ret);
    args.ForceSetArg("-datadir", ret.string());
    return ret;
}

int main(int argc, char** argv)
{
    ArgsManager args;
    SetupBenchArgs(args);
    std::string error;
    if (!args.ParseParameters(argc, argv, error)) {
        fprintf(stderr, "Error parsing command line arguments: %s\n", error.c_str());
        return EXIT_FAILURE;
    }

    if (HelpRequested(args)) {
        std::cout << args.GetHelpMessage();

        return EXIT_SUCCESS;
    }

    // Set the datadir after parsing the bench options
    const fs::path bench_datadir{SetDataDir(args)};

    ECCVerifyHandle globalVerifyHandle;
    SHA256AutoDetect();
    RandomInit();
    ECC_Start();
    SetupEnvironment();
    args.SelectConfigNetwork(TAPYRUS_MODES::GetChainName(TAPYRUS_OP_MODE::PROD));
    SelectFederationParams(TAPYRUS_OP_MODE::PROD, TAPYRUS_MODES::GetDefaultNetworkId(TAPYRUS_OP_MODE::PROD), {}, args.BuildFileSystemPaths());
    FederationParams().Paths().CreateDirectories();
    writeTestGenesisBlockToFile(FederationParams().Paths().GenesisFile());
    const PolicySettings policy{BenchOptionsBuilder{}};
    g_policy_settings = &policy;

    const int64_t evaluations = args.GetArg("-evals", DEFAULT_BENCH_EVALUATIONS);
    const std::string regex_filter = args.GetArg("-filter", DEFAULT_BENCH_FILTER);
    const std::string scaling_str = args.GetArg("-scaling", DEFAULT_BENCH_SCALING);
    const bool is_list_only = args.GetBoolArg("-list", false);

    double scaling_factor;
    if (!ParseDouble(scaling_str, &scaling_factor)) {
        fprintf(stderr, "Error parsing scaling factor as double: %s\n", scaling_str.c_str());
        return EXIT_FAILURE;
    }

    std::unique_ptr<benchmark::Printer> printer(new benchmark::ConsolePrinter());
    const std::string printer_arg = args.GetArg("-printer", DEFAULT_BENCH_PRINTER);
    if ("plot" == printer_arg) {
        printer.reset(new benchmark::PlotlyPrinter(
            args.GetArg("-plot-plotlyurl", DEFAULT_PLOT_PLOTLYURL),
            args.GetArg("-plot-width", DEFAULT_PLOT_WIDTH),
            args.GetArg("-plot-height", DEFAULT_PLOT_HEIGHT)));
    }

    benchmark::BenchRunner::RunAll(*printer, evaluations, scaling_factor, regex_filter, is_list_only);

    fs::remove_all(bench_datadir);

    ECC_Stop();

    return EXIT_SUCCESS;
}
