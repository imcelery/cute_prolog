#pragma once

#include "prolog_operators.h"
#include "prolog_text.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace logic {
using Id = std::uint32_t;
inline constexpr Id none = static_cast<Id>(-1);

struct Key {
    Id symbol;
    Id arity;
    bool operator==(const Key&) const = default;
};

struct KeyHash {
    std::size_t operator()(Key key) const noexcept {
        return std::hash<std::uint64_t>{}((std::uint64_t{key.symbol} << 32) | key.arity);
    }
};

struct TemplateTerm {
    Id symbol;
    Id variable;
    std::vector<Id> args;
};

struct Clause {
    Id head;
    std::vector<Id> body;
    Id variables;
    Id module = none;
};

struct ModuleItems {
    std::vector<Key> predicates;
    std::vector<prolog::OperatorSpec> operators;
};

struct ModuleImport {
    Id owner;
    std::string source;
    Id provider;
    std::optional<ModuleItems> requested;
    bool reexport;
};

struct NumberLiteral { bool floating; double value; };
struct OperatorDeclaration { Id module; Id name; int priority; prolog::Fixity fixity; };
struct Initializer { Id module; Id goal; Id variables; };

using Rows = std::vector<Id>;

struct Column {
    std::unordered_map<Key, Rows, KeyHash> rows;
    Rows variable;
};

struct Predicate {
    Rows clauses;
    std::vector<Column> columns;
    Id small_column = none;
    std::vector<std::pair<Key, Rows>> small_keys;
};

struct Query {
    std::vector<Id> goals;
    std::vector<std::pair<Id, std::string>> names;
    Id variables = 0;
};

class Program {
public:
    void load(std::string_view text, std::string_view source = {});
    void import_loader(std::function<void(std::string_view, std::string_view)> loader) { import_loader_ = std::move(loader); }
    void index();
    Query parse_query(std::string_view text);

private:
    friend class Parser;
    friend class Engine;
    friend class CompiledQueries;
    friend class NativeCompiler;

    Id intern(std::string_view name);
    Id intern_number(std::string_view text, NumberLiteral literal);
    Id scoped(Id module, Id name);
    Id imported_module(std::string_view reference, std::string_view origin = {}) const;
    std::unordered_map<std::string, Id> names_;
    std::vector<std::string> symbols_;
    std::unordered_map<std::string, Id> number_names_;
    std::unordered_map<Id, NumberLiteral> numbers_;
    std::unordered_map<Id, prolog::OperatorTable> operator_tables_;
    std::vector<OperatorDeclaration> operator_declarations_;
    std::vector<Initializer> initializers_;
    prolog::DoubleQuotes double_quotes_ = prolog::DoubleQuotes::codes;
    prolog::Unknown unknown_ = prolog::Unknown::error;
    prolog::LexicalFlags lexical_;
    std::vector<TemplateTerm> templates_;
    std::vector<Clause> clauses_;
    std::unordered_map<Key, Predicate, KeyHash> predicates_;
    std::vector<Key> dynamic_;
    std::unordered_map<Id, std::vector<Key>> exports_;
    std::unordered_map<Id, std::vector<prolog::OperatorSpec>> operator_exports_;
    std::unordered_map<std::string, Id> module_files_;
    std::unordered_map<std::string, Id> module_paths_;
    std::function<void(std::string_view, std::string_view)> import_loader_;
    std::unordered_map<Id, std::pair<Id, Id>> qualified_;
    std::vector<ModuleImport> imports_;
};

class Engine {
public:
    struct IntegerQuery {
        Id predicate;
        Id selector;
        const Predicate* dispatch;
    };

    explicit Engine(const Program& program, bool indexed = true);
    // Enumerate p(+atom, -integer), preserving order and duplicates.
    IntegerQuery prepare_integer_query(std::string_view predicate, std::string_view selector) const;
    void query(IntegerQuery query, std::vector<int>& answers);
    void query(std::string_view predicate, std::string_view selector, std::vector<int>& answers);
    void query(const Query& query, std::ostream& output);

private:
    struct Term {
        Id symbol;
        Id arity;
        Id args;
        Id binding;
    };
    struct CallTarget {
        Id symbol;
        Id arity;
        const Predicate* predicate;
    };
    struct Goal { Id args; Id next; const CallTarget* target; };
    struct Mark { std::size_t terms, args, goals, trail; };
    struct Choice { Mark mark; Id goal; const Rows* rows; std::size_t offset; };
    enum class Unification { done, compound, failure };

    Id node(Id symbol, Id arity = 0);
    Id allocate_args(Id arity);
    const Predicate* resolve(Id symbol, Id arity) const;
    Id instantiate(Id source);
    Id root(Id id) const;
    Unification unify_pair(Id& left, Id& right);
    bool unify(Id left, Id right);
    bool match_head(Id target, Id pattern);
    const Rows* candidates(const Goal& goal) const;
    Mark mark() const;
    void restore(Mark mark);
    bool advance(Choice& choice, Id& next);
    int integer(Id term) const;
    Id push_goal(Goal goal);
    Id prepend(Id source, Id next, const CallTarget& target);
    void reset();
    void solve(Id goal, const std::function<void()>& answer);
    std::string render(Id term, Rows& active, Rows& cycles) const;

    const Program& program_;
    bool indexed_;
    Id equals_;
    Id true_;
    Id fail_;
    Mark permanent_{};
    std::size_t trail_limit_ = 0;
    std::vector<Id> ground_;
    std::vector<CallTarget> body_targets_;
    std::vector<Term> terms_;
    std::vector<Id> args_;
    std::vector<Goal> goals_;
    std::vector<Id> trail_;
    std::vector<Id> variables_;
    std::vector<std::pair<Id, Id>> equations_;
    std::vector<std::pair<Id, Id>> compared_;
    std::vector<Choice> choices_;
};
}
