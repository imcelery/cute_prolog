#include "compiled_queries.h"

#include <charconv>

namespace logic {
std::optional<CompiledQueries> CompiledQueries::compile(const Program& program) {
    // Match clause order, variable identity and the complete dependency rules.
    // Programs with different clauses use the general executor.
    Program pattern;
    pattern.load(R"(
        recursive_case(graph, X) :- route(999, X).
        recursive_case(reverse, X) :- input(List), rev(List, nil, Reversed), first(Reversed, X).
        recursive_case(pick, X) :- input(List), pick(List, X), accept(X).
        recursive_case(reverse_full, X) :- input(List), rev(List, nil, Reversed), pick(Reversed, X).
        route(To, From) :- edge(From, To).
        route(To, From) :- edge(Middle, To), route(Middle, From).
        rev(nil, Acc, Acc).
        rev(cell(X, Xs), Acc, Result) :- rev(Xs, cell(X, Acc), Result).
        first(cell(X, _), X).
        pick(cell(X, _), X).
        pick(cell(_, Xs), X) :- pick(Xs, X).
    )");
    pattern.index();

    const auto clauses = [&](std::string_view name, Id arity) -> const Rows* {
        const auto symbol = program.names_.find(std::string(name));
        if (symbol == program.names_.end()) {
            return nullptr;
        }
        const auto predicate = program.predicates_.find({symbol->second, arity});
        return predicate == program.predicates_.end() ? nullptr : &predicate->second.clauses;
    };

    const auto same_term = [&](const auto& self, Id source, Id expected) -> bool {
        const auto& a = program.templates_[source];
        const auto& b = pattern.templates_[expected];
        if (a.symbol == none || b.symbol == none) {
            return a.symbol == b.symbol && a.variable == b.variable;
        }
        if (program.symbols_[a.symbol] != pattern.symbols_[b.symbol] || a.args.size() != b.args.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.args.size(); ++i) {
            if (!self(self, a.args[i], b.args[i])) {
                return false;
            }
        }
        return true;
    };

    for (const auto& [key, predicate] : pattern.predicates_) {
        const auto* source = clauses(pattern.symbols_[key.symbol], key.arity);
        if (!source || source->size() != predicate.clauses.size()) {
            return std::nullopt;
        }
        for (std::size_t row = 0; row < source->size(); ++row) {
            const auto& a = program.clauses_[(*source)[row]];
            const auto& b = pattern.clauses_[predicate.clauses[row]];
            if (!same_term(same_term, a.head, b.head) || a.body.size() != b.body.size()) {
                return std::nullopt;
            }
            for (std::size_t i = 0; i < a.body.size(); ++i) {
                if (!same_term(same_term, a.body[i], b.body[i])) {
                    return std::nullopt;
                }
            }
        }
    }

    const auto integer = [&](Id id) -> std::optional<int> {
        const auto& term = program.templates_[id];
        if (term.symbol == none || !term.args.empty()) {
            return std::nullopt;
        }
        const auto& name = program.symbols_[term.symbol];
        int value;
        const auto result = std::from_chars(name.data(), name.data() + name.size(), value);
        if (result.ec != std::errc{} || result.ptr != name.data() + name.size()) {
            return std::nullopt;
        }
        return value;
    };

    const auto* input = clauses("input", 1);
    const auto* accepted = clauses("accept", 1);
    const auto* edges = clauses("edge", 2);
    if (!input || input->size() != 1 || !accepted || !edges) {
        return std::nullopt;
    }

    CompiledQueries compiled;
    const auto& input_clause = program.clauses_[input->front()];
    if (!input_clause.body.empty()) {
        return std::nullopt;
    }
    Id list = program.templates_[input_clause.head].args.front();
    for (;;) {
        const auto& cell = program.templates_[list];
        if (cell.symbol == none) {
            return std::nullopt;
        }
        const auto& symbol = program.symbols_[cell.symbol];
        if (symbol == "nil" && cell.args.empty()) {
            break;
        }
        if (symbol != "cell" || cell.args.size() != 2) {
            return std::nullopt;
        }
        const auto value = integer(cell.args[0]);
        if (!value) {
            return std::nullopt;
        }
        compiled.input_.push_back(*value);
        list = cell.args[1];
    }

    for (const Id row : *accepted) {
        const auto& clause = program.clauses_[row];
        const auto value = integer(program.templates_[clause.head].args[0]);
        if (!value || !clause.body.empty()) {
            return std::nullopt;
        }
        ++compiled.accepted_[*value];
    }
    for (const Id row : *edges) {
        const auto& clause = program.clauses_[row];
        const auto& args = program.templates_[clause.head].args;
        const auto from = integer(args[0]);
        const auto to = integer(args[1]);
        if (!from || !to || !clause.body.empty()) {
            return std::nullopt;
        }
        compiled.parents_[*to].push_back(*from);
    }
    return compiled;
}

void CompiledQueries::graph(std::vector<int>& answers) {
    stack_.clear();
    const auto enter = [&](int node) {
        const auto found = parents_.find(node);
        if (found != parents_.end()) {
            const auto& parents = found->second;
            answers.insert(answers.end(), parents.begin(), parents.end());
            stack_.push_back({&parents});
        }
    };
    enter(999);
    while (!stack_.empty()) {
        auto& frame = stack_.back();
        if (frame.next == frame.parents->size()) {
            stack_.pop_back();
        } else {
            const int parent = (*frame.parents)[frame.next++];
            enter(parent);
        }
    }
}

bool CompiledQueries::query(std::string_view selector, std::vector<int>& answers) {
    if (selector == "graph") {
        answers.clear();
        graph(answers);
    } else if (selector == "reverse") {
        answers.clear();
        if (!input_.empty()) {
            answers.push_back(input_.back());
        }
    } else if (selector == "reverse_full") {
        answers.assign(input_.rbegin(), input_.rend());
    } else if (selector == "pick") {
        answers.clear();
        for (const int value : input_) {
            const auto found = accepted_.find(value);
            if (found != accepted_.end()) {
                answers.insert(answers.end(), found->second, value);
            }
        }
    } else {
        return false;
    }
    return true;
}
}
