#include "fact_table.h"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <regex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
using Fact = FactTable::Fact;
using Query = FactTable::Query;
using Clock = std::chrono::steady_clock;

struct Tables {
    FactTable first;
    FactTable second;
};

Tables read_facts(const char* path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot open facts file");
    }

    const std::regex syntax(R"((first_key|second_key)\((-?[0-9]+),(-?[0-9]+)\)\.)");
    std::vector<Fact> first;
    std::vector<Fact> second;
    for (std::string line; std::getline(input, line);) {
        std::smatch fact;
        if (!std::regex_match(line, fact, syntax)) {
            throw std::runtime_error("unexpected fact: " + line);
        }
        auto& table = fact[1] == "first_key" ? first : second;
        table.push_back({std::stoi(fact[2]), std::stoi(fact[3])});
    }
    if (!input.eof() || first.size() != 1024 || second.size() != 1024) {
        throw std::runtime_error("expected 1024 facts per predicate");
    }
    return {FactTable(std::move(first)), FactTable(std::move(second))};
}

void check_indexes() {
    const std::vector<Fact> facts{{5, 0}, {-2, 0}, {5, 0}, {5, 8}, {-2, 8}, {7, 9}};
    const FactTable table(facts);
    const auto check = [&](const Query& query, const std::vector<Fact>& expected) {
        for (const bool indexed : {false, true}) {
            const auto* first = table.first(query, indexed);
            if (table.all(query, indexed) != expected ||
                (expected.empty() ? first != nullptr : !first || *first != expected.front())) {
                throw std::runtime_error("fact lookup disagrees with expected answers");
            }
        }
    };
    check({}, facts);
    check({5, std::nullopt}, {{5, 0}, {5, 0}, {5, 8}});
    check({std::nullopt, 0}, {{5, 0}, {-2, 0}, {5, 0}});
    check({-2, 8}, {{-2, 8}});
    check({5, 0}, {{5, 0}, {5, 0}});
    check({3, 0}, {});
    check({-2, 3}, {});
    check({-2, 9}, {});
}

enum class Lookup { first, second, missing };

std::int64_t lookup(const FactTable& table, Lookup mode, int iterations, bool indexed) {
    std::int64_t sum = 0;
    for (int n = iterations; n > 0; --n) {
        const int key = 1 + n % 1024;
        if (mode == Lookup::second) {
            const auto* fact = table.first({std::nullopt, key}, indexed);
            if (!fact) {
                throw std::runtime_error("missing second key");
            }
            sum += (*fact)[0];
        } else {
            const bool missing = mode == Lookup::missing;
            const auto* fact = table.first({key + (missing ? 1024 : 0), std::nullopt},
                                           indexed);
            if ((fact == nullptr) != missing) {
                throw std::runtime_error("unexpected result for first key");
            }
            if (fact) {
                sum += (*fact)[1];
            }
        }
    }
    return sum;
}

int arithmetic(int iterations) {
    int sum = 0;
    for (int n = iterations; n > 0; --n) {
        sum = (sum * 33 + n) % 65521;
    }
    return sum;
}

// Preorder representation of a ground term or a pattern with one variable.
// Matching a functor token checks its symbol and, by construction, its arity.
enum class TokenKind { integer, pair, node, value, variable };

struct Token {
    TokenKind kind;
    int value = 0;
    bool operator==(const Token&) const = default;
};

__declspec(noinline) std::optional<int> match(std::span<const Token> term,
                                             std::span<const Token> pattern) {
    if (term.size() != pattern.size()) {
        return std::nullopt;
    }
    std::optional<int> binding;
    for (std::size_t i = 0; i < term.size(); ++i) {
        if (pattern[i].kind == TokenKind::variable) {
            if (term[i].kind != TokenKind::integer || (binding && term[i].value != *binding)) {
                return std::nullopt;
            }
            binding = term[i].value;
        } else if (term[i] != pattern[i]) {
            return std::nullopt;
        }
    }
    return binding;
}

std::int64_t unify(int iterations, bool nested) {
    using enum TokenKind;
    const Token nested_term[]{{pair}, {node}, {integer, 7}, {integer, 11},
                              {node}, {integer, 13}, {integer, 17}};
    const Token nested_pattern[]{{pair}, {node}, {variable}, {integer, 11},
                                 {node}, {integer, 13}, {integer, 17}};
    const Token simple_term[]{{value}, {integer, 7}};
    const Token simple_pattern[]{{value}, {variable}};
    const auto term = nested ? std::span<const Token>(nested_term) : simple_term;
    const auto pattern = nested ? std::span<const Token>(nested_pattern) : simple_pattern;
    std::int64_t sum = 0;
    for (int i = 0; i < iterations; ++i) {
        const auto bound = match(term, pattern);
        if (!bound) {
            throw std::runtime_error("term match failed");
        }
        sum += *bound;
    }
    return sum;
}

class Answers {
public:
    explicit Answers(int count) : remaining_(count) {}

    __declspec(noinline) std::optional<int> next() {
        if (remaining_ == 0) {
            return std::nullopt;
        }
        return remaining_--;
    }

private:
    int remaining_;
};

int backtrack(int iterations) {
    Answers answers(iterations);
    int count = 0;
    int last = 0;
    while (const auto answer = answers.next()) {
        last = *answer;
        ++count;
    }
    if (count != iterations || last != 1) {
        throw std::runtime_error("generator returned unexpected answers");
    }
    return count;
}

template <typename Work>
void samples(std::string_view name, int iterations, Work work) {
    for (int sample = 1; sample <= 7; ++sample) {
        const auto start = Clock::now();
        const auto check = work(iterations);
        const auto stop = Clock::now();
        const std::chrono::duration<double, std::milli> elapsed = stop - start;
        std::cout << "result," << name << ',' << sample << ',' << iterations << ','
                  << std::fixed << std::setprecision(6) << elapsed.count() << ',';
        if (name == "backtrack") {
            std::cout << "done\n";
        } else {
            std::cout << check << '\n';
        }
    }
}
}

int main(int argc, char** argv) {
    if (argc != 3 || (std::string_view(argv[2]) != "indexed" &&
                      std::string_view(argv[2]) != "scan")) {
        std::cerr << "usage: cpp-bench FACTS [indexed|scan]\n";
        return 1;
    }
    try {
        const bool indexed = std::string_view(argv[2]) == "indexed";
        check_indexes();
        const auto tables = read_facts(argv[1]);
        samples("index_first", 500000,
                [&](int n) { return lookup(tables.first, Lookup::first, n, indexed); });
        samples("index_second", 50000,
                [&](int n) { return lookup(tables.second, Lookup::second, n, indexed); });
        samples("index_missing", 500000,
                [&](int n) { return lookup(tables.first, Lookup::missing, n, indexed); });
        if (indexed) {
            samples("arithmetic", 5000000, arithmetic);
            samples("unify", 5000000, [](int n) { return unify(n, true); });
            samples("unify_control", 5000000, [](int n) { return unify(n, false); });
            samples("backtrack", 5000000, backtrack);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
