#include "native_runtime.h"

#include <charconv>
#include <chrono>
#include <iomanip>
#include <iostream>

#ifdef PROLOG_STANDALONE
#include <filesystem>
#endif

namespace {
void run(native::Context& context, native::Entry entry, native::Word selector,
         std::vector<int>& answers) {
    answers.clear();
    const native::Context::Scope query(context);
    const auto output = context.fresh();
    auto answer = [&] {
        answers.push_back(native::integer(context.root(output)));
        return false;
    };
    entry(context, {selector, output}, native::Continuation::from(answer));
    if (context.raised()) throw std::runtime_error("uncaught Prolog exception");
}

void benchmark(native::Context& context, const char* predicate, const char* name, int iterations) {
    std::vector<int> answers;
    const auto entry = native::entry(predicate);
    const auto selector = native::constant(name);
    run(context, entry, selector, answers);
    std::cout << "answers," << name;
    for (const int answer : answers) {
        std::cout << ',' << answer;
    }
    std::cout << '\n';
    for (int sample = 1; sample <= 7; ++sample) {
        int check = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < iterations; ++i) {
            run(context, entry, selector, answers);
            for (const int answer : answers) {
                check = static_cast<int>((check * std::int64_t{33} + answer + 1) % 1000003);
                if (check < 0) check += 1000003;
            }
        }
        const std::chrono::duration<double, std::milli> elapsed =
            std::chrono::steady_clock::now() - start;
        std::cout << "result," << name << ',' << sample << ',' << iterations << ','
                  << std::fixed << std::setprecision(6) << elapsed.count() << ',' << check << '\n';
    }
}

int repl(native::Context& context) {
    for (std::string line;;) {
        std::cout << "?- " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        if (line == "halt." || line == "halt") break;
        try { context.query(line); }
        catch (const std::exception& error) { std::cerr << "ERROR: " << error.what() << '\n'; }
    }
    return 0;
}

#ifdef PROLOG_STANDALONE
#ifndef CUTE_PROLOG_VERSION
#define CUTE_PROLOG_VERSION "dev"
#endif

void help() {
    std::cout << "Usage: cutepl [FILE ...] [--query GOAL]\n"
                 "       cutepl --load FILE [--load FILE ...] [--query GOAL]\n"
                 "       cutepl --help | --version\n\n"
                 "Load Prolog files, then run a goal or enter the interactive prompt.\n"
                 "  -s, --load FILE   Load a source file before running a query\n"
                 "  -q, --query GOAL  Print solutions and exit with 1 on failure\n"
                 "  --profile FILE   Save predicate timings and counters as CSV\n"
                 "  --                 Treat remaining arguments as paths\n";
}

bool looks_like_file(std::string_view value) {
    return value.ends_with(".pl") || value.ends_with(".prolog");
}

int standalone(native::Context& context, int argc, char** argv) {
    std::vector<std::string_view> files;
    std::optional<std::string_view> goal;
    std::optional<std::string_view> profile;
    bool paths_only = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (paths_only || !arg.starts_with('-')) files.push_back(arg);
        else if (arg == "--") paths_only = true;
        else if (arg == "--repl") continue;
        else if (arg == "--load" || arg == "-s") {
            if (++i == argc) throw std::runtime_error(std::string(arg) + " needs a file");
            files.emplace_back(argv[i]);
        } else if (arg == "--query" || arg == "-q") {
            if (++i == argc || goal) throw std::runtime_error("expected exactly one goal after --query");
            goal = argv[i];
        } else if (arg == "--profile") {
            if (++i == argc || profile) throw std::runtime_error("expected exactly one filename after --profile");
            profile = argv[i];
        } else throw std::runtime_error("unknown option: " + std::string(arg));
    }
    const auto load = [&] {
        native::load(context);
#ifdef CUTE_PROLOG_GRAPHICS
        native::register_graphics(context);
#endif
        for (const auto file : files) {
            if (!context.load_file(file)) return 1;
        }
        return 0;
    };
    const auto query = [&] { return goal ? (context.query(*goal) ? 0 : 1) : repl(context); };
    if (!profile) return load() ? 1 : query();

    std::ofstream report(std::filesystem::path(std::u8string(profile->begin(), profile->end())));
    if (!report) throw std::runtime_error("cannot open profile file: " + std::string(*profile));
    context.enable_profile();
    const auto timed = [](std::uint64_t& ns, auto action) {
        const auto start = std::chrono::steady_clock::now();
        const auto record = [&] {
            ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count());
        };
        try {
            const int status = action();
            record();
            return status;
        } catch (...) {
            record();
            throw;
        }
    };
    int status;
    try {
        status = timed(context.profile_load_ns, load);
        if (status == 0) status = timed(context.profile_query_ns, query);
    } catch (...) {
        context.write_profile(report);
        throw;
    }
    context.write_profile(report);
    report.close();
    if (!report) throw std::runtime_error("cannot write profile file: " + std::string(*profile));
    return status;
}
#endif
}

static int run_cli(int argc, char** argv) {
    const bool suite = argc >= 5 && std::string_view(argv[1]) == "--bench" && (argc - 3) % 2 == 0;
#ifdef PROLOG_STANDALONE
    const auto first = argc > 1 ? std::string_view(argv[1]) : std::string_view{};
    if (argc == 2 && (first == "--help" || first == "-h")) {
        help();
        return 0;
    }
    if (argc == 2 && first == "--version") {
        std::cout << "CUTE Prolog " CUTE_PROLOG_VERSION "\n";
        return 0;
    }
    const bool legacy = argc == 3 && !first.starts_with('-') && !std::string_view(argv[2]).starts_with('-') &&
                        !looks_like_file(first) && !looks_like_file(argv[2]);
#else
    const bool interactive = argc == 2 && std::string_view(argv[1]) == "--repl";
    if (argc != 1 && argc != 3 && !suite && !interactive) {
        std::cerr << "usage: native-bench [PREDICATE SELECTOR | --bench PREDICATE SELECTOR COUNT ... | --query GOAL | --repl]\n";
        return 1;
    }
#endif
    try {
        std::ios::sync_with_stdio(false);
        std::cin.tie(nullptr);
        native::Context context;
#ifdef PROLOG_STANDALONE
        if (!suite && !legacy) return standalone(context, argc, argv);
#endif
        native::load(context);
#ifndef PROLOG_STANDALONE
        if (interactive) return repl(context);
        if (argc == 3 && std::string_view(argv[1]) == "--query") return context.query(argv[2]) ? 0 : 1;
#endif
        if (suite) {
            for (int i = 3; i < argc; i += 2) {
                const std::string_view text = argv[i + 1];
                int count;
                const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), count);
                if (error != std::errc{} || end != text.data() + text.size() || count <= 0) {
                    throw std::runtime_error("expected a positive benchmark iteration count");
                }
                benchmark(context, argv[2], argv[i], count);
            }
            return 0;
        }
        if (argc == 3) {
            std::vector<int> answers;
            run(context, native::entry(argv[1]), native::constant(argv[2]), answers);
            for (const int answer : answers) {
                std::cout << answer << '\n';
            }
            return 0;
        }
        benchmark(context, "recursive_case", "graph", 120);
        benchmark(context, "recursive_case", "reverse", 2000);
        benchmark(context, "recursive_case", "pick", 1500);
        benchmark(context, "recursive_case", "reverse_full", 2000);
        benchmark(context, "general_case", "unify", 3000);
        benchmark(context, "general_case", "rollback", 1500);
        benchmark(context, "general_case", "join", 500);
        return 0;
    } catch (const native::Halt& halt) {
        return halt.status;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#if defined(PROLOG_STANDALONE) && defined(_MSC_VER)
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        const auto text = std::filesystem::path(argv[i]).u8string();
        arguments.emplace_back(text.begin(), text.end());
    }
    std::vector<char*> pointers;
    pointers.reserve(arguments.size() + 1);
    for (auto& argument : arguments) pointers.push_back(argument.data());
    pointers.push_back(nullptr);
    return run_cli(argc, pointers.data());
}
#else
int main(int argc, char** argv) { return run_cli(argc, argv); }
#endif
