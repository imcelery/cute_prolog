#include "native_runtime.h"

#include <charconv>
#include <chrono>
#include <iomanip>
#include <iostream>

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
}

int main(int argc, char** argv) {
    const bool suite = argc >= 5 && std::string_view(argv[1]) == "--bench" && (argc - 3) % 2 == 0;
    const bool interactive =
#ifdef PROLOG_STANDALONE
        argc == 1 ||
#endif
        (argc == 2 && std::string_view(argv[1]) == "--repl");
    if (argc != 1 && argc != 3 && !suite && !interactive) {
        std::cerr << "usage: native-bench [PREDICATE SELECTOR | --bench PREDICATE SELECTOR COUNT ... | --query GOAL | --repl]\n";
        return 1;
    }
    try {
        std::ios::sync_with_stdio(false);
        std::cin.tie(nullptr);
        native::Context context;
        native::load(context);
        if (interactive) {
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
        if (argc == 3 && std::string_view(argv[1]) == "--query") return context.query(argv[2]) ? 0 : 1;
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
    } catch (const native::Halt& halt) {
        return halt.status;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
