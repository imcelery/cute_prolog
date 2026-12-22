#include "compiled_queries.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using logic::Engine;
using logic::Program;

void load(Program& program, const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot read " + path.string());
    }
    std::ostringstream text;
    text << input.rdbuf();
    program.load(text.str());
}

void verify_engine() {
    Program program;
    program.load(R"(
        check(order, X) :- ordered(tag, X).
        ordered(_, 1).
        ordered(tag, 2).
        ordered(other, 9).
        ordered(_, 2).
        ordered(other, 10).

        check(small_index, X) :- small_choice(tag, X).
        check(small_miss, X) :- small_choice(unknown, X).
        small_choice(_, 1).
        small_choice(tag, 2).
        small_choice(other, 3).

        check(rollback, X) :- candidate(X), =(pair(Y, Y), pair(X, 7)), =(Y, 7).
        candidate(9).
        candidate(7).
        candidate(7).

        check(head, X) :- trial(pair(X, 7)).
        trial(pair(9, 8)).
        trial(pair(2, 7)).

        check(fresh, X) :- shared(pair(a, a)), shared(pair(b, b)), =(X, 5).
        shared(pair(Y, Y)).
        check(anonymous, X) :- anonymous(pair(1, 2)), =(X, 3).
        anonymous(pair(_, _)).

        check(cycle, 3) :- =(X, f(X)), =(Y, f(Y)), =(X, Y).
        check(cycle, 9) :- =(X, f(X)), =(Y, f(g(Y))), =(X, Y).
        check(empty, 1) :- fail.
        check(arity, 1) :- =(f(1), f(1, 2)).
        check(alias, X) :- =(X, Y), =(Y, Z), =(Z, 4), true.
        tail([_|T], T).
    )");
    const auto list_query = program.parse_query("tail([3,5], Tail), Tail = [Q].");
    program.index();
    const std::pair<std::string_view, std::vector<int>> cases[]{
        {"order", {1, 2, 2}}, {"small_index", {1, 2}}, {"small_miss", {1}},
        {"rollback", {7, 7}}, {"head", {2}}, {"fresh", {5}},
        {"anonymous", {3}}, {"cycle", {3}}, {"empty", {}}, {"arity", {}}, {"alias", {4}}
    };
    for (const bool indexed : {true, false}) {
        Engine engine(program, indexed);
        std::vector<int> answers;
        for (const auto& [name, expected] : cases) {
            engine.query("check", name, answers);
            if (answers != expected) {
                throw std::runtime_error("engine check failed: " + std::string(name));
            }
        }
        std::ostringstream result;
        engine.query(list_query, result);
        if (result.str() != "Tail = .(5, []), Q = 5\n") {
            throw std::runtime_error("engine check failed: parsed query with a list");
        }
    }
}

template <typename RunQuery>
void benchmark(const RunQuery& query, std::string_view name, int iterations) {
    std::vector<int> answers;
    query(answers);
    std::cout << "answers," << name;
    for (int answer : answers) {
        std::cout << ',' << answer;
    }
    std::cout << '\n';
    for (int sample = 1; sample <= 7; ++sample) {
        int check = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < iterations; ++i) {
            query(answers);
            for (int answer : answers) {
                check = (check * 33 + answer + 1) % 1000003;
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
    if (argc != 4 && argc != 5) {
        std::cerr << "usage: recursive-bench RULES DATA compiled|indexed|scan|general [CASE_OR_QUERY]\n";
        return 1;
    }
    const std::string_view mode = argv[3];
    if (mode != "compiled" && mode != "indexed" && mode != "scan" && mode != "general") {
        std::cerr << "unknown execution mode\n";
        return 1;
    }
    try {
        verify_engine();
        Program program;
        load(program, argv[1]);
        load(program, argv[2]);
        if (mode == "general") {
            load(program, std::filesystem::path(argv[1]).parent_path() / "general-rules.pl");
        }
        program.index();
        Engine engine(program, mode != "scan");
        auto compiled = mode == "compiled" ? logic::CompiledQueries::compile(program) : std::nullopt;
        const auto query_case = [&](std::string_view name, std::vector<int>& answers) {
            if (!compiled || !compiled->query(name, answers)) {
                engine.query("recursive_case", name, answers);
            }
        };
        if (argc == 5) {
            const std::string_view goal = argv[4];
            if (goal == "graph" || goal == "reverse" || goal == "reverse_full" || goal == "pick") {
                std::vector<int> answers;
                query_case(goal, answers);
                for (const int value : answers) {
                    std::cout << "X = " << value << '\n';
                }
                if (answers.empty()) {
                    std::cout << "false\n";
                }
            } else {
                engine.query(program.parse_query(goal), std::cout);
            }
            return 0;
        }
        if (mode == "compiled") {
            std::cout << (compiled ? "plan,compiled\n" : "plan,interpreted\n");
        }
        const auto run = [&](std::string_view predicate, std::string_view name, int repetitions) {
            const auto prepared = engine.prepare_integer_query(predicate, name);
            benchmark([&](std::vector<int>& answers) {
                if (!compiled || !compiled->query(name, answers)) {
                    engine.query(prepared, answers);
                }
            }, name, repetitions);
        };
        run("recursive_case", "graph", 120);
        run("recursive_case", "reverse", 2000);
        run("recursive_case", "pick", 1500);
        run("recursive_case", "reverse_full", 2000);
        if (mode == "general") {
            run("general_case", "unify", 3000);
            run("general_case", "rollback", 1500);
            run("general_case", "join", 500);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
