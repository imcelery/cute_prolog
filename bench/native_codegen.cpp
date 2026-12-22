#include "logic.h"
#include "native_lists.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <unordered_set>
#include <sstream>
#include <stdexcept>

namespace logic {
namespace {
std::string number(std::size_t n) { return std::to_string(n); }
std::string var(Id id) { return "v" + number(id); }
std::string array(Id arity) { return "std::array<Word, " + number(arity) + ">"; }

std::string cpp_string(std::string_view text) {
    std::string result = "\"";
    for (const char ch : text) {
        if (ch == '\n') result += "\\n";
        else if (ch == '\r') result += "\\r";
        else if (ch == '\t') result += "\\t";
        else {
            if (ch == '\\' || ch == '"') result += '\\';
            result += ch;
        }
    }
    return result + '"';
}

using DispatchName = std::pair<std::string_view, std::string_view>;

constexpr DispatchName arithmetic_ops[]{
    {"+", "add"}, {"-", "sub"}, {"*", "mul"}, {"//", "quot"}, {"div", "floor_div"},
    {"mod", "mod"}, {"rem", "rem"}, {"abs", "absolute"}, {"/", "divide"},
    {"**", "power"}, {"^", "integral_power"}, {"float", "to_float"}, {"floor", "floor"},
    {"ceiling", "ceiling"}, {"truncate", "truncate"}, {"round", "round"},
    {"float_integer_part", "integer_part"}, {"float_fractional_part", "fractional_part"},
    {"sqrt", "square_root"}, {"sin", "sine"}, {"cos", "cosine"}, {"atan", "arctangent"},
    {"exp", "exponential"}, {"log", "logarithm"}, {"sign", "sign"},
    {"min", "minimum"}, {"max", "maximum"}, {"/\\", "bit_and"}, {"\\/", "bit_or"},
    {"xor", "bit_xor"}, {"\\", "bit_not"}, {"<<", "shift_left"}, {">>", "shift_right"}
};

constexpr DispatchName goal_ops[]{
    {",", "conjunction"}, {":-", "rule"}, {"!", "cut"}, {"true", "truth"}, {"fail", "fail"},
    {"=", "unify"}, {"\\=", "not_unifiable"}, {"\\+", "negation"}, {"once", "once"},
    {"findall", "findall"}, {"copy_term", "copy_term"}, {"float", "is_float"}, {"number", "is_number"},
    {"atom", "is_atom"}, {"atomic", "is_atomic"}, {"compound", "is_compound"}, {"callable", "is_callable"},
    {"acyclic_term", "acyclic"}, {"==", "identical"}, {"\\==", "not_identical"}, {"@<", "term_less"},
    {"@=<", "term_less_equal"}, {"@>", "term_greater"}, {"@>=", "term_greater_equal"}, {"=..", "univ"},
    {"^", "existential"}, {"unify_with_occurs_check", "occurs_check"}, {"bagof", "bagof"}, {"setof", "setof"},
    {"functor", "functor"}, {"arg", "arg"}, {"nonvar", "nonvar"}, {"ground", "ground"},
    {"term_variables", "term_variables"}, {"compare", "compare"}, {"op", "op"}, {"current_op", "current_op"},
    {"is", "evaluate"}, {"<", "less"}, {"=<", "less_equal"}, {">", "greater"}, {">=", "greater_equal"},
    {"=:=", "equal"}, {"=\\=", "unequal"}, {";", "disjunction"}, {"->", "if_then"},
    {"call", "meta_call"}, {"catch", "catch_goal"}, {"throw", "raise"}, {"phrase", "phrase"},
    {"{}", "braces"}, {":", "qualify"}, {"var", "is_variable"}, {"integer", "is_integer"},
    {"nl", "newline"}, {"flush_output", "flush"}, {"open", "open_stream"}, {"close", "close_stream"},
    {"set_input", "set_input"}, {"set_output", "set_output"}, {"current_input", "current_input"},
    {"current_output", "current_output"}, {"write", "write"}, {"writeq", "writeq"}, {"put_code", "put_code"},
    {"get_code", "get_code"}, {"peek_code", "peek_code"}, {"read", "read"}, {"asserta", "asserta"},
    {"assertz", "assertz"}, {"retract", "retract"}, {"retractall", "retractall"},
    {"atom_length", "atom_length"}, {"atom_concat", "atom_concat"}, {"sub_atom", "sub_atom"},
    {"atom_chars", "atom_chars"}, {"atom_codes", "atom_codes"}, {"char_code", "char_code"},
    {"number_chars", "number_chars"}, {"number_codes", "number_codes"},
    {"stream_property", "stream_property"}, {"set_stream_position", "set_stream_position"},
    {"at_end_of_stream", "at_end_of_stream"}, {"get_byte", "get_byte"}, {"peek_byte", "peek_byte"},
    {"put_byte", "put_byte"}, {"get_char", "get_char"}, {"peek_char", "peek_char"}, {"put_char", "put_char"},
    {"clause", "clause"}, {"abolish", "abolish"}, {"current_predicate", "current_predicate"}, {"consult", "consult"},
    {"read_term", "read_term_options"}, {"write_term", "write_term_options"}, {"write_canonical", "write_canonical"},
    {"sort", "sort"}, {"keysort", "keysort"}, {"repeat", "repeat"}, {"halt", "halt"},
    {"set_prolog_flag", "set_flag"}, {"current_prolog_flag", "current_flag"},
    {"char_conversion", "char_conversion"}, {"current_char_conversion", "current_char_conversion"},
    {"use_module", "use_module"}, {"ensure_loaded", "ensure_loaded"}, {"reexport", "reexport"}
};

std::string dispatch_name(std::span<const DispatchName> table, std::string_view symbol) {
    const auto entry = std::find_if(table.begin(), table.end(), [&](const auto& pair) { return pair.first == symbol; });
    return entry == table.end() ? std::string{} : std::string(entry->second);
}

std::string arithmetic_op(std::string_view symbol) { return dispatch_name(arithmetic_ops, symbol); }
bool binary_arithmetic(std::string_view symbol) {
    return symbol == "+" || symbol == "-" || symbol == "*" || symbol == "//" || symbol == "div" ||
           symbol == "mod" || symbol == "rem" || symbol == "/" || symbol == "**" || symbol == "^" ||
           symbol == "min" || symbol == "max" || symbol == "/\\" || symbol == "\\/" ||
           symbol == "xor" || symbol == "<<" || symbol == ">>";
}

bool unary_arithmetic(std::string_view symbol) {
    return symbol == "+" || symbol == "-" || (!binary_arithmetic(symbol) && !arithmetic_op(symbol).empty());
}

bool comparison(std::string_view symbol) {
    return symbol == "=:=" || symbol == "=\\=" || symbol == "=<" || symbol == ">=" ||
           symbol == "<" || symbol == ">";
}

bool control_goal(std::string_view symbol, Id arity) {
    if ((arity == 0 && (symbol == "at_end_of_stream" || symbol == "repeat" || symbol == "halt")) ||
        (arity == 1 && (symbol == "at_end_of_stream" || symbol == "abolish" || symbol == "current_predicate" ||
                        symbol == "consult" || symbol == "write_canonical" || symbol == "halt" ||
                        symbol == "use_module" || symbol == "ensure_loaded" || symbol == "reexport")) ||
        (arity == 2 && (symbol == "atom_length" || symbol == "atom_chars" || symbol == "atom_codes" ||
                        symbol == "char_code" || symbol == "number_chars" || symbol == "number_codes" ||
                        symbol == "stream_property" || symbol == "set_stream_position" || symbol == "close" ||
                        symbol == "clause" || symbol == "sort" || symbol == "keysort" || symbol == "write_canonical" ||
                        symbol == "set_prolog_flag" || symbol == "current_prolog_flag" || symbol == "char_conversion" ||
                        symbol == "current_char_conversion" || symbol == "use_module" || symbol == "reexport")) ||
        ((arity == 2 || arity == 3) && (symbol == "read_term" || symbol == "write_term")) ||
        ((arity == 1 || arity == 2) && (symbol == "get_byte" || symbol == "peek_byte" || symbol == "put_byte" ||
                                        symbol == "get_char" || symbol == "peek_char" || symbol == "put_char")) ||
        (arity == 3 && symbol == "atom_concat") || (arity == 4 && symbol == "open") ||
        (arity == 5 && symbol == "sub_atom")) return true;
    return (arity == 2 && (symbol == "," || symbol == ";" || symbol == "->" || symbol == ":")) ||
           (arity > 0 && symbol == "call") ||
           (arity == 1 && (symbol == "throw" || symbol == "close" || symbol == "set_input" ||
                           symbol == "set_output" || symbol == "current_input" || symbol == "current_output" ||
                           symbol == "nl" || symbol == "flush_output" || symbol == "\\+" || symbol == "once" ||
                           symbol == "float" || symbol == "number" || symbol == "atom" || symbol == "atomic" ||
                           symbol == "compound" || symbol == "callable" || symbol == "nonvar" || symbol == "ground" ||
                           symbol == "acyclic_term" || symbol == "read")) ||
           (arity == 2 && (symbol == "read" || symbol == "write" || symbol == "writeq" ||
                           symbol == "get_code" || symbol == "peek_code" || symbol == "put_code" ||
                           symbol == "phrase" || symbol == "\\=" || symbol == "copy_term" || symbol == "==" ||
                           symbol == "\\==" || symbol == "@<" || symbol == "@=<" || symbol == "@>" ||
                           symbol == "@>=" || symbol == "=.." || symbol == "term_variables" ||
                           symbol == "unify_with_occurs_check")) ||
           (arity == 3 && (symbol == "catch" || symbol == "open" || symbol == "phrase" || symbol == "findall" ||
                           symbol == "bagof" || symbol == "setof" || symbol == "functor" || symbol == "arg" ||
                           symbol == "compare" || symbol == "op" || symbol == "current_op"));
}

std::string read(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot read " + path.string());
    }
    std::ostringstream stream;
    stream << input.rdbuf();
    return stream.str();
}
}

class NativeCompiler {
public:
    NativeCompiler(Program& program, std::ostream& output) : program_(program), out_(output) {}
    void generate();

private:
    struct Definition { Key key; Key logical; Id module; const Rows* clauses; bool ground_facts; bool table; bool dynamic; };
    enum class Tail { none, generic, ground_first };

    Key key(Id source) const;
    std::string name(Key key, bool ground_first = false) const;
    std::string value(Id source, bool in_body) const;
    std::string constant_value(Id symbol) const;
    std::string expression(Id source) const;
    std::optional<std::string> inline_test(Id source) const;
    std::string arguments(Id source, bool ground_first = false) const;
    std::string body_value(const Rows& body) const;
    std::string signature(const Definition& definition, bool ground_first) const;
    std::optional<Key> resolve(Key callable, Id module) const;
    void resolve_modules();
    void emit_named_call(Id call, Key target, const Rows& goals, std::size_t pos, int indent,
                         std::vector<bool> known, bool has_cut, const std::vector<bool>& direct, Tail tail);
    std::string module_arg(Id module) const { return module == none ? "user_module" : number(module); }
    void collect_ground();
    void count_variables(Id source, Rows& counts) const;
    bool known_ground(Id source, const std::vector<bool>& known) const;
    void mark_ground(Id source, std::vector<bool>& known) const;
    bool deterministic_builtin(Id goal) const;
    bool transparent_cut(Id goal) const;
    std::vector<bool> arithmetic_locals(const Clause& clause, Rows seen) const;
    void emit_match(Id source, std::string_view target, const Rows& uses, int indent,
                    bool ground = false, bool rooted = false);
    void emit_body(const Rows& goals, std::size_t pos, int indent, std::vector<bool> known,
                   bool has_cut, const std::vector<bool>& direct, Tail tail = Tail::none);
    void emit_call(const Rows& goals, std::size_t pos, int indent, std::vector<bool> known,
                   bool has_cut, const std::vector<bool>& direct, const std::string& call, std::string_view suffix);
    void emit_definition(const Definition& definition, bool ground_first);
    void emit_load();
    void emit_interface();
    void line(int indent, const std::string& code) { out_ << std::string(indent * 4, ' ') << code << '\n'; }

    Program& program_;
    std::ostream& out_;
    std::vector<std::string> ground_;
    std::vector<Id> ground_initializers_;
    std::vector<Definition> definitions_;
    std::unordered_map<Key, std::size_t, KeyHash> symbols_;
    std::unordered_map<Id, std::unordered_map<Key, Key, KeyHash>> visible_;
    std::size_t temporary_ = 0;
    Id module_ = none;
};

Key NativeCompiler::key(Id source) const {
    const auto& term = program_.templates_[source];
    return {term.symbol, static_cast<Id>(term.args.size())};
}

std::optional<Key> NativeCompiler::resolve(Key callable, Id module) const {
    if (const auto scope = visible_.find(module); scope != visible_.end()) {
        if (const auto target = scope->second.find(callable); target != scope->second.end()) {
            return target->second;
        }
    }
    return std::nullopt;
}

void NativeCompiler::resolve_modules() {
    visible_.try_emplace(none);
    for (const auto& [module, exports] : program_.exports_) visible_.try_emplace(module);
    for (const auto& definition : definitions_) visible_[definition.module].emplace(definition.logical, definition.key);
    for (auto& import : program_.imports_) {
        if (import.provider == none) import.provider = program_.imported_module(import.source);
        if (import.provider == none) throw std::runtime_error("module source was not supplied: " + import.source);
    }
    bool changed;
    do {
        changed = false;
        for (const auto& import : program_.imports_) {
            const auto published = program_.exports_.at(import.provider);
            const auto& requested = import.requested ? import.requested->predicates : published;
            for (const auto key : requested) {
                if (std::find(published.begin(), published.end(), key) == published.end()) continue;
                const auto target = resolve(key, import.provider);
                if (!target) continue;
                const auto [it, inserted] = visible_[import.owner].try_emplace(key, *target);
                if (!inserted && it->second != *target) throw std::runtime_error("conflicting module import");
                changed |= inserted;
                if (import.reexport) {
                    auto& exports = program_.exports_.at(import.owner);
                    if (std::find(exports.begin(), exports.end(), key) == exports.end()) {
                        exports.push_back(key);
                        changed = true;
                    }
                }
            }
        }
    } while (changed);
    for (const auto& import : program_.imports_) {
        if (!import.requested) continue;
        const auto& exports = program_.exports_.at(import.provider);
        for (const auto key : import.requested->predicates) {
            if (std::find(exports.begin(), exports.end(), key) == exports.end()) {
                throw std::runtime_error("imported predicate is not exported by " + import.source);
            }
        }
    }
    for (const auto& [module, exports] : program_.exports_) {
        for (const auto exported : exports) {
            if (!resolve(exported, module)) throw std::runtime_error("undefined exported predicate");
        }
    }
    const Id lists = program_.names_.at("native_lists");
    for (auto& [module, scope] : visible_) {
        for (const auto key : program_.exports_.at(lists)) scope.try_emplace(key, *resolve(key, lists));
    }
}

std::string NativeCompiler::name(Key key, bool ground_first) const {
    const auto id = symbols_.at(key);
    return "p" + number(id) +
           (ground_first && key.arity && !definitions_[id].table && !definitions_[id].dynamic ? "_g" : "");
}

std::string NativeCompiler::constant_value(Id symbol) const {
    if (const auto literal = program_.numbers_.find(symbol); literal != program_.numbers_.end()) {
        if (literal->second.floating) return "rt.float_literals[" + number(symbol) + "]";
        return "integer_word(static_cast<int>(" + std::to_string(static_cast<int>(literal->second.value)) + "LL))";
    }
    return "atom(" + number(symbol) + ")";
}

std::string NativeCompiler::expression(Id source) const {
    const auto& term = program_.templates_[source];
    if (term.symbol != none) {
        const auto& symbol = program_.symbols_[term.symbol];
        if (term.args.empty()) {
            if (program_.numbers_.contains(term.symbol)) return constant_value(term.symbol);
        } else {
            const auto operation = arithmetic_op(symbol);
            if (term.args.size() == 1 && unary_arithmetic(symbol)) {
                const auto arg = expression(term.args.front());
                if (symbol == "+") return arg;
                return "rt.unary_number(Arithmetic::" + operation + ", " + arg + ")";
            } else if (term.args.size() == 2 && binary_arithmetic(symbol)) {
                return "rt.calculate_number(Arithmetic::" + operation + ", " + expression(term.args[0]) +
                       ", " + expression(term.args[1]) + ")";
            }
        }
    }
    return "rt.evaluate(" + value(source, true) + ")";
}

std::optional<std::string> NativeCompiler::inline_test(Id source) const {
    const auto& term = program_.templates_[source];
    if (term.symbol == none || term.args.size() != 2) return std::nullopt;
    const auto& symbol = program_.symbols_[term.symbol];
    const auto left = term.args[0];
    const auto right = term.args[1];
    if (symbol == ",") {
        const auto first = inline_test(left);
        const auto second = inline_test(right);
        if (first && second) return "(" + *first + " && " + *second + ")";
    } else if (symbol == "=") {
        return "rt.unify(" + value(left, true) + ", " + value(right, true) + ")";
    } else if (symbol == "is") {
        return "rt.unify(" + value(left, true) + ", " + expression(right) + ")";
    } else if (comparison(symbol)) {
        const std::string op = symbol == "=:=" ? "==" : symbol == "=\\=" ? "!=" : symbol == "=<" ? "<=" : symbol;
        return "(rt.numeric_value(" + expression(left) + ") " + op + " rt.numeric_value(" + expression(right) + "))";
    }
    return std::nullopt;
}

std::string NativeCompiler::value(Id source, bool in_body) const {
    const auto& term = program_.templates_[source];
    if (!ground_[source].empty()) {
        return ground_[source];
    }
    if (term.symbol == none) {
        return in_body ? var(term.variable) : "rt.ensure(" + var(term.variable) + ")";
    }
    std::string code = "rt.make(" + number(term.symbol);
    for (const Id child : term.args) {
        code += ", " + value(child, in_body);
    }
    return code + ")";
}

std::string NativeCompiler::arguments(Id source, bool ground_first) const {
    const auto& term = program_.templates_[source];
    std::string code = "{";
    for (std::size_t i = 0; i < term.args.size(); ++i) {
        const auto argument = value(term.args[i], true);
        code += (i ? ", " : "") + (ground_first && i == 0 ? "rt.root(" + argument + ")" : argument);
    }
    return code + "}";
}

std::string NativeCompiler::body_value(const Rows& body) const {
    if (body.empty()) return "std::nullopt";
    const auto conjunction = number(program_.names_.at(","));
    std::string result = value(body.back(), true);
    for (std::size_t i = body.size() - 1; i > 0; --i) {
        result = "rt.make(" + conjunction + ", " + value(body[i - 1], true) + ", " + result + ")";
    }
    return result;
}

void NativeCompiler::collect_ground() {
    ground_.resize(program_.templates_.size());
    std::unordered_map<std::string, std::size_t> compounds;
    for (Id id = 0; id < program_.templates_.size(); ++id) {
        const auto& term = program_.templates_[id];
        if (term.symbol == none) {
            continue;
        }
        if (term.args.empty()) {
            ground_[id] = constant_value(term.symbol);
            continue;
        }
        std::string signature = number(term.symbol) + ":";
        for (const Id child : term.args) {
            if (ground_[child].empty()) {
                signature.clear();
                break;
            }
            signature += ground_[child] + ";";
        }
        if (!signature.empty()) {
            const auto [it, inserted] = compounds.try_emplace(std::move(signature), ground_initializers_.size());
            if (inserted) {
                ground_initializers_.push_back(id);
            }
            ground_[id] = "rt.ground[" + number(it->second) + "]";
        }
    }
}

void NativeCompiler::count_variables(Id source, Rows& counts) const {
    const auto& term = program_.templates_[source];
    if (term.symbol == none) {
        ++counts[term.variable];
    }
    for (const Id arg : term.args) {
        count_variables(arg, counts);
    }
}

bool NativeCompiler::known_ground(Id source, const std::vector<bool>& known) const {
    const auto& term = program_.templates_[source];
    if (term.symbol == none) {
        return known[term.variable];
    }
    return std::all_of(term.args.begin(), term.args.end(),
                       [&](Id child) { return known_ground(child, known); });
}

void NativeCompiler::mark_ground(Id source, std::vector<bool>& known) const {
    const auto& term = program_.templates_[source];
    if (term.symbol == none) {
        known[term.variable] = true;
    }
    for (const Id child : term.args) {
        mark_ground(child, known);
    }
}

bool NativeCompiler::deterministic_builtin(Id goal) const {
    const auto target = key(goal);
    const auto& symbol = program_.symbols_[target.symbol];
    return (target.arity == 0 && (symbol == "true" || symbol == "fail")) ||
           (target.arity == 2 && (symbol == "=" || symbol == "is" || comparison(symbol))) ||
           (target.arity == 1 && (symbol == "asserta" || symbol == "assertz" || symbol == "retractall"));
}

bool NativeCompiler::transparent_cut(Id goal) const {
    const auto target = key(goal);
    if (target.symbol == none) return false;
    const auto& symbol = program_.symbols_[target.symbol];
    if (target.arity == 0 && symbol == "!") return true;
    if (target.arity != 2) return false;
    const auto& args = program_.templates_[goal].args;
    if (symbol == "->" || symbol == ":") return transparent_cut(args[1]);
    return (symbol == ";" || symbol == ",") && (transparent_cut(args[0]) || transparent_cut(args[1]));
}

std::vector<bool> NativeCompiler::arithmetic_locals(const Clause& clause, Rows seen) const {
    std::vector<bool> direct(clause.variables);
    for (const Id goal : clause.body) {
        const auto& term = program_.templates_[goal];
        if (term.args.size() == 2 && program_.symbols_[term.symbol] == "is") {
            const auto& lhs = program_.templates_[term.args[0]];
            if (lhs.symbol == none && seen[lhs.variable] == 0) {
                Rows right(clause.variables);
                count_variables(term.args[1], right);
                direct[lhs.variable] = right[lhs.variable] == 0;
            }
        }
        count_variables(goal, seen);
    }
    return direct;
}

void NativeCompiler::emit_match(Id source, std::string_view target, const Rows& uses, int indent,
                                bool ground, bool rooted) {
    const auto& term = program_.templates_[source];
    const std::string input(target);
    if (term.symbol == none) {
        if (uses.empty() || uses[term.variable] > 1) {
            line(indent, "if (!rt.capture(" + var(term.variable) + ", " + input + ")) return false;");
        }
        return;
    }
    if (!ground_[source].empty()) {
        if (rooted && term.args.empty()) {
            line(indent, "if (" + input + " != " + ground_[source] + ") return false;");
        } else {
            line(indent, "if (!rt.unify(" + input + ", " + ground_[source] + ")) return false;");
        }
        return;
    }
    const auto id = "t" + number(temporary_++);
    line(indent, "const Word " + id + " = " + (rooted ? input : "rt.root(" + input + ")") + ";");
    if (!ground) {
        line(indent, "if (variable(" + id + ")) {");
        line(indent + 1, "if (!rt.unify(" + id + ", " + value(source, false) + ")) return false;");
        line(indent, "} else {");
    }
    const int nested = ground ? indent : indent + 1;
    line(nested, "if (!rt.shape(" + id + ", header(" + number(term.symbol) + ", " +
         number(term.args.size()) + "))) return false;");
    for (std::size_t i = 0; i < term.args.size(); ++i) {
        emit_match(term.args[i], "rt.field(" + id + ", " + number(i) + ")", uses, nested, ground);
    }
    if (!ground) {
        line(indent, "}");
    }
}

void NativeCompiler::emit_call(const Rows& goals, std::size_t pos, int indent, std::vector<bool> known,
                               bool has_cut, const std::vector<bool>& direct,
                               const std::string& call, std::string_view suffix) {
    if (pos + 1 == goals.size()) {
        line(indent, "return " + call + "next" + std::string(suffix) + ");");
        return;
    }
    const bool crosses_cut = has_cut && std::any_of(goals.begin() + pos + 1, goals.end(), [&](Id goal) {
        return transparent_cut(goal);
    });
    const auto tag = number(pos);
    const auto closure = "rest" + tag;
    if (crosses_cut) {
        line(indent, "const auto cut_before" + tag + " = cuts;");
        line(indent, "bool stop" + tag + " = false;");
    }
    line(indent, "auto " + closure + " = [&]() -> bool {");
    if (crosses_cut) line(indent + 1, "stop" + tag + " = [&]() -> bool {");
    emit_body(goals, pos + 1, indent + (crosses_cut ? 2 : 1), std::move(known), has_cut, direct);
    if (crosses_cut) {
        line(indent + 1, "}();");
        line(indent + 1, "return stop" + tag + " || cuts != cut_before" + tag + ";");
    }
    line(indent, "};");
    const auto invoke = call + "Continuation::from(" + closure + ")" + std::string(suffix) + ");";
    if (crosses_cut) {
        line(indent, invoke);
        line(indent, "return stop" + tag + " || rt.raised();");
    } else {
        line(indent, "return " + invoke);
    }
}

void NativeCompiler::emit_body(const Rows& goals, std::size_t pos, int indent, std::vector<bool> known,
                               bool has_cut, const std::vector<bool>& direct, Tail tail) {
    if (pos == goals.size()) {
        line(indent, "return next();");
        return;
    }
    const Id goal = goals[pos];
    const Key target = key(goal);
    const auto& term = program_.templates_[goal];
    const auto& symbol = program_.symbols_[target.symbol];
    if (symbol == "=" && target.arity == 2) {
        const auto left = term.args[0];
        const auto right = term.args[1];
        const bool left_ground = known_ground(left, known);
        const bool right_ground = known_ground(right, known);
        // A variable may already hold a compound term. Match its fields without building a copy of the pattern.
        if (program_.templates_[left].symbol == none && !program_.templates_[right].args.empty() &&
            ground_[right].empty()) {
            emit_match(right, value(left, true), {}, indent, left_ground);
        } else if (program_.templates_[right].symbol == none && !program_.templates_[left].args.empty() &&
                   ground_[left].empty()) {
            emit_match(left, value(right, true), {}, indent, right_ground);
        } else {
            line(indent, "if (!rt.unify(" + value(left, true) + ", " + value(right, true) + ")) return false;");
        }
        if (left_ground || right_ground) {
            mark_ground(left, known);
            mark_ground(right, known);
        }
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (symbol == "is" && target.arity == 2) {
        const auto& lhs = program_.templates_[term.args[0]];
        const auto computed = expression(term.args[1]);
        if (lhs.symbol == none && direct[lhs.variable] && !known[lhs.variable]) {
            line(indent, var(lhs.variable) + " = " + computed + ";");
        } else {
            line(indent, "if (!rt.unify(" + value(term.args[0], true) + ", " + computed + ")) return false;");
        }
        mark_ground(term.args[0], known);
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (target.arity == 2 && comparison(symbol)) {
        const std::string op = symbol == "=:=" ? "==" : symbol == "=\\=" ? "!=" : symbol == "=<" ? "<=" : symbol;
        line(indent, "if (!(rt.numeric_value(" + expression(term.args[0]) + ") " + op +
             " rt.numeric_value(" + expression(term.args[1]) + "))) return false;");
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if ((target.arity == 3 && (symbol == "functor" || symbol == "arg")) ||
               (target.arity == 2 && (symbol == "=.." || symbol == "atom_length"))) {
        const auto function = symbol == "=.." ? "term_univ" : symbol == "atom_length" ? symbol : "term_" + symbol;
        std::string call = "rt." + function + "(" + value(term.args[0], true);
        for (std::size_t i = 1; i < term.args.size(); ++i) call += ", " + value(term.args[i], true);
        line(indent, "if (!" + call + ")) return false;");
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (target.arity == 3 && symbol == "atom_concat") {
        const auto call = "rt.atom_concat(" + value(term.args[0], true) + ", " + value(term.args[1], true) +
                          ", " + value(term.args[2], true) + ", ";
        emit_call(goals, pos, indent, std::move(known), has_cut, direct, call, "");
    } else if (target.arity == 5 && symbol == "sub_atom") {
        const auto call = "rt.sub_atom(" + array(target.arity) + arguments(goal) + ", ";
        emit_call(goals, pos, indent, std::move(known), has_cut, direct, call, "");
    } else if (symbol == "!" && target.arity == 0) {
        line(indent, "++cuts;");
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (target.arity == 1 && (symbol == "var" || symbol == "integer")) {
        line(indent, "if (!" + std::string(symbol == "var" ? "variable" : "is_integer") +
             "(rt.root(" + value(term.args[0], true) + "))) return false;");
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (target.arity == 0 && (symbol == "nl" || symbol == "flush_output")) {
        line(indent, symbol == "nl" ? "rt.newline();" : "rt.flush_output();");
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (target.arity == 1 && (symbol == "write" || symbol == "writeq" || symbol == "put_code" ||
               symbol == "read" || symbol == "get_code" || symbol == "peek_code")) {
        const auto argument = value(term.args[0], true);
        if (symbol == "write" || symbol == "writeq") {
            line(indent, "rt.write_term(" + argument + (symbol == "writeq" ? ", true" : ", false") +
                 ", absent, " + module_arg(module_) + ");");
        } else if (symbol == "put_code") {
            line(indent, "rt.put_character(" + argument + ");");
        } else if (symbol == "read") {
            line(indent, "if (!rt.unify(" + argument + ", rt.read_term(absent, " + module_arg(module_) + "))) return false;");
        } else {
            line(indent, "if (!rt.match_code(" + argument + (symbol == "peek_code" ? ", true" : ", false") +
                 ")) return false;");
        }
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (control_goal(symbol, target.arity)) {
        if (symbol == ":") {
            const auto& qualifier = program_.templates_[term.args[0]];
            if (qualifier.symbol != none && qualifier.args.empty()) {
                const Id requested = program_.symbols_[qualifier.symbol] == "user" ? none : qualifier.symbol;
                if (const auto actual = resolve(key(term.args[1]), requested)) {
                    if (program_.exports_.contains(requested) || requested == none) {
                        emit_named_call(term.args[1], *actual, goals, pos, indent, std::move(known),
                                        has_cut, direct, Tail::none);
                        return;
                    }
                }
            }
        }
        Id conditional = goal;
        std::optional<Id> otherwise;
        if (symbol == ";" && target.arity == 2) {
            const auto left = key(term.args[0]);
            if (left.symbol != none && left.arity == 2 && program_.symbols_[left.symbol] == "->") {
                conditional = term.args[0];
                otherwise = term.args[1];
            }
        }
        if (symbol == "->" || otherwise) {
            const auto& parts = program_.templates_[conditional].args;
            const auto when = inline_test(parts[0]);
            const auto yes = inline_test(parts[1]);
            const auto no = otherwise ? inline_test(*otherwise) : std::nullopt;
            if (when && yes && (!otherwise || no)) {
                const auto branch = "branch" + number(temporary_++);
                line(indent, "auto " + branch + " = [&](Continuation after_branch) -> bool {");
                line(indent + 1, "const Context::Scope branch_scope(rt);");
                if (no) line(indent + 1, "const auto before_condition = rt.mark();");
                line(indent + 1, "if (" + *when + ") return " + *yes + " && after_branch();");
                if (no) {
                    line(indent + 1, "rt.rewind(before_condition);");
                    line(indent + 1, "return " + *no + " && after_branch();");
                } else {
                    line(indent + 1, "return false;");
                }
                line(indent, "};");
                emit_call(goals, pos, indent, std::move(known), has_cut, direct, branch + "(", "");
                return;
            }
        }
        const auto call = has_cut ? "rt.execute(" + value(goal, true) + ", cuts, "
                                  : "rt.control(" + value(goal, true) + ", ";
        emit_call(goals, pos, indent, std::move(known), has_cut, direct, call, ", " + module_arg(module_));
    } else if (target.arity == 1 && (symbol == "asserta" || symbol == "assertz" ||
               symbol == "retract" || symbol == "retractall")) {
        const Id clause = term.args.front();
        const auto& syntax = program_.templates_[clause];
        Id head = clause;
        std::optional<Id> body;
        if (symbol != "retractall" && syntax.symbol != none && syntax.args.size() == 2 &&
            program_.symbols_[syntax.symbol] == ":-") {
            head = syntax.args[0];
            body = syntax.args[1];
        }
        const auto target_head = resolve(key(head), module_);
        if (target_head && definitions_[symbols_.at(*target_head)].dynamic) {
            const auto id = symbols_.at(*target_head);
            const auto relation = "rt.dynamic[" + number(id) + "]";
            const auto args = array(target_head->arity) + arguments(head);
            const auto body_arg = body ? ", " + value(*body, true) : "";
            if (symbol == "retract") {
                emit_call(goals, pos, indent, std::move(known), has_cut, direct,
                          relation + ".retract(rt, " + args + ", ", body_arg);
                return;
            }
            if (symbol == "retractall") line(indent, relation + ".retract_all(rt, " + args + ");");
            else line(indent, relation + ".insert(rt, " + args +
                      (symbol == "asserta" ? ", true" : ", false") +
                      (body ? body_arg : ", std::nullopt") + ", " + module_arg(definitions_[id].module) + ");");
        } else {
            const auto argument = value(clause, true);
            if (symbol == "retract") {
                emit_call(goals, pos, indent, std::move(known), has_cut, direct,
                          "rt.retract_clause(" + argument + ", ", ", " + module_arg(module_));
                return;
            }
            if (symbol == "retractall") line(indent, "rt.retract_all(" + argument + ", " + module_arg(module_) + ");");
            else line(indent, "rt.assert_clause(" + argument +
                      (symbol == "asserta" ? ", true, " : ", false, ") + module_arg(module_) + ");");
        }
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (symbol == "true" && target.arity == 0) {
        emit_body(goals, pos + 1, indent, std::move(known), has_cut, direct, tail);
    } else if (symbol == "fail" && target.arity == 0) {
        line(indent, "return false;");
    } else if (const auto actual = resolve(target, module_)) {
        emit_named_call(goal, *actual, goals, pos, indent, std::move(known), has_cut, direct, tail);
    } else {
        const auto call = has_cut ? "rt.execute(" + value(goal, true) + ", cuts, "
                                  : "rt.control(" + value(goal, true) + ", ";
        emit_call(goals, pos, indent, std::move(known), has_cut, direct, call, ", " + module_arg(module_));
    }
}

void NativeCompiler::emit_named_call(Id goal, Key target, const Rows& goals, std::size_t pos, int indent,
                                     std::vector<bool> known, bool has_cut,
                                     const std::vector<bool>& direct, Tail tail) {
    const auto& term = program_.templates_[goal];
    const auto& definition = definitions_[symbols_.at(target)];
    const bool bound = target.arity && !definition.table && !definition.dynamic &&
                       known_ground(term.args.front(), known);
    if (tail != Tail::none && pos + 1 == goals.size()) {
        if (tail == Tail::ground_first && !bound) {
            line(indent, "return " + name(target) + "(rt, " + arguments(goal) + ", next);");
        } else {
            line(indent, "a = " + arguments(goal, tail == Tail::ground_first) + ";");
            line(indent, "continue;");
        }
        return;
    }
    const auto call = name(target, bound) + "(rt, " + arguments(goal, bound) + ", ";
    if (definition.ground_facts) {
        for (const Id argument : term.args) {
            mark_ground(argument, known);
        }
    }
    emit_call(goals, pos, indent, std::move(known), has_cut, direct, call, "");
}

std::string NativeCompiler::signature(const Definition& definition, bool ground_first) const {
    return "[[maybe_unused]] static bool " + name(definition.key, ground_first) +
           "([[maybe_unused]] Context& rt, [[maybe_unused]] " + array(definition.key.arity) +
           " a, [[maybe_unused]] Continuation next)";
}

void NativeCompiler::emit_definition(const Definition& definition, bool ground_first) {
    module_ = definition.module;
    line(0, signature(definition, ground_first) + " {");
    if (definition.dynamic) {
        line(1, "return rt.dynamic[" + number(symbols_.at(definition.key)) + "].call(rt, a, next);");
        line(0, "}");
        return;
    }
    line(1, "Context::ProfileScope profile(rt, " + module_arg(module_) + ", predicate_key(" +
         number(definition.logical.symbol) + ", " + number(definition.logical.arity) + "), true);");
    line(1, "next = profile.wrap(next);");
    if (definition.table) {
        line(1, "return rt.relations[" + number(symbols_.at(definition.key)) + "].call(rt, a.data(), next);");
        line(0, "}");
        return;
    }

    const auto& last = program_.clauses_[definition.clauses->back()];
    const bool has_cut = std::any_of(definition.clauses->begin(), definition.clauses->end(), [&](Id row) {
        const auto& body = program_.clauses_[row].body;
        return std::any_of(body.begin(), body.end(), [&](Id goal) {
            return transparent_cut(goal);
        });
    });
    // At the last clause there is no remaining alternative for this call.
    const bool tail_loop = !has_cut && !last.body.empty() && resolve(key(last.body.back()), module_) == definition.key &&
        std::all_of(last.body.begin(), last.body.end() - 1, [&](Id goal) { return deterministic_builtin(goal); });
    line(1, "Context::Scope scope(rt);");
    if (has_cut) line(1, "std::size_t cuts = 0;");
    if (tail_loop) {
        line(1, "for (;;) {");
    }
    const int base = tail_loop ? 2 : 1;
    for (const Id row : *definition.clauses) {
        const auto& clause = program_.clauses_[row];
        const auto& head = program_.templates_[clause.head];
        Rows head_uses(clause.variables);
        count_variables(clause.head, head_uses);
        const auto direct = arithmetic_locals(clause, head_uses);
        Rows all_uses = head_uses;
        for (const Id goal : clause.body) {
            count_variables(goal, all_uses);
        }
        const bool last_clause = row == definition.clauses->back();
        const bool tail = tail_loop && last_clause;
        std::vector<bool> known(clause.variables);
        if (ground_first) {
            mark_ground(head.args.front(), known);
        }
        std::string guard;
        if (!last_clause) {
            for (std::size_t i = 0; i < head.args.size(); ++i) {
                const auto& argument = program_.templates_[head.args[i]];
                if (argument.symbol == none) {
                    continue;
                }
                const auto input = "a[" + number(i) + "], ";
                if (ground_first && i == 0) {
                    guard = argument.args.empty()
                        ? "a[0] == " + constant_value(argument.symbol)
                        : "rt.shape(" + input + "header(" + number(argument.symbol) + ", " +
                          number(argument.args.size()) + "))";
                } else {
                    guard = argument.args.empty()
                        ? "rt.may_be_atom(" + input + constant_value(argument.symbol) + ")"
                        : "rt.may_have_shape(" + input + "header(" + number(argument.symbol) + ", " +
                          number(argument.args.size()) + "))";
                }
                break;
            }
        }
        line(base, guard.empty() ? "{" : "if (" + guard + ") {");
        line(base + 1, "rt.profile_clause();");
        if (!last_clause) {
            line(base + 1, "const auto checkpoint = rt.mark();");
        }
        for (Id i = 0; i < clause.variables; ++i) {
            line(base + 1, "[[maybe_unused]] Word " + var(i) + " = absent;");
        }
        line(base + 1, "if ([&]() {");
        for (std::size_t i = 0; i < head.args.size(); ++i) {
            const bool bound = ground_first && i == 0;
            emit_match(head.args[i], "a[" + number(i) + "]", all_uses, base + 2, bound, bound);
        }
        line(base + 2, "return true;");
        line(base + 1, "}()) {");
        for (Id i = 0; i < clause.variables; ++i) {
            if (!head_uses[i] && !direct[i]) {
                line(base + 2, var(i) + " = rt.fresh();");
            }
        }
        if (last_clause) {
            const auto mode = tail ? (ground_first ? Tail::ground_first : Tail::generic) : Tail::none;
            emit_body(clause.body, 0, base + 2, std::move(known), has_cut, direct, mode);
        } else {
            line(base + 2, "if ([&]() -> bool {");
            emit_body(clause.body, 0, base + 3, std::move(known), has_cut, direct);
            line(base + 2, "}()) return true;");
            if (has_cut) line(base + 2, "if (cuts != 0) return false;");
        }
        line(base + 1, "}");
        if (!last_clause) {
            line(base + 1, "rt.rewind(checkpoint);");
        }
        line(base, "}");
    }
    line(base, "return false;");
    if (tail_loop) {
        line(1, "}");
    }
    line(0, "}");
}

void NativeCompiler::emit_load() {
    line(0, "void load(Context& rt) {");
    line(1, "rt.symbols = {");
    for (const auto& symbol : program_.symbols_) line(2, cpp_string(symbol) + ",");
    line(1, "};");
    line(1, "rt.double_quotes = prolog::DoubleQuotes::" +
         std::string(prolog::double_quotes_names[static_cast<std::size_t>(program_.double_quotes_)]) + ";");
    line(1, "rt.unknown = prolog::Unknown::" +
         std::string(prolog::unknown_names[static_cast<std::size_t>(program_.unknown_)]) + ";");
    if (program_.lexical_.convert) line(1, "rt.lexical.convert = true;");
    if (!program_.lexical_.escapes) line(1, "rt.lexical.escapes = false;");
    for (const auto& [from, to] : program_.lexical_.conversions()) {
        line(1, "rt.lexical.set_conversion(" + std::to_string(from) + ", " + std::to_string(to) + ");");
    }
    if (!program_.numbers_.empty()) {
        std::string ids;
        const bool floats = std::any_of(program_.numbers_.begin(), program_.numbers_.end(), [](const auto& entry) {
            return entry.second.floating;
        });
        if (floats) line(1, "rt.float_literals.resize(" + number(program_.symbols_.size()) + ");");
        for (const auto& [id, literal] : program_.numbers_) {
            ids += number(id) + ", ";
            if (literal.floating) {
                const auto bits = std::to_string(std::bit_cast<std::uint64_t>(literal.value));
                line(1, "rt.float_literals[" + number(id) + "] = rt.float_word(std::bit_cast<double>(Word{" + bits + "ULL}));");
            }
        }
        line(1, "rt.number_symbols = {" + ids + "};");
    }
    for (const auto& declaration : program_.operator_declarations_) {
        line(1, "rt.operators(" + module_arg(declaration.module) + ").set(" +
             cpp_string(program_.symbols_[declaration.name]) + ", " + std::to_string(declaration.priority) +
             ", prolog::Fixity::" + prolog::fixity_names[static_cast<std::size_t>(declaration.fixity)] + ");");
    }
    line(1, "rt.list_symbol = " + number(program_.names_.at(".")) + ";");
    line(1, "rt.unify_symbol = " + number(program_.names_.at("=")) + ";");
    line(1, "rt.conjunction_symbol = " + number(program_.names_.at(",")) + ";");
    line(1, "rt.phrase_symbol = " + number(program_.names_.at("phrase")) + ";");
    line(1, "rt.empty_list = " + constant_value(program_.names_.at("[]")) + ";");
    line(1, "rt.end_of_file = " + constant_value(program_.names_.at("end_of_file")) + ";");
    line(1, "rt.ground.reserve(" + number(ground_initializers_.size()) + ");");
    for (const Id id : ground_initializers_) {
        const auto& term = program_.templates_[id];
        std::string make = "rt.ground.push_back(rt.make(" + number(term.symbol);
        for (const Id child : term.args) {
            make += ", " + ground_[child];
        }
        line(1, make + "));");
    }
    line(1, "rt.seal();");
    line(1, "rt.relations.resize(" + number(definitions_.size()) + ");");
    line(1, "rt.arithmetic.resize(" + number(program_.symbols_.size()) + ");");
    for (Id i = 0; i < program_.symbols_.size(); ++i) {
        const auto op = arithmetic_op(program_.symbols_[i]);
        if (!op.empty()) line(1, "rt.arithmetic[" + number(i) + "] = Arithmetic::" + op + ";");
    }
    {
        line(1, "rt.dynamic.resize(" + number(definitions_.size()) + ");");
        line(1, "rt.operations.resize(" + number(program_.symbols_.size()) + ");");
        line(1, "rt.truth = " + constant_value(program_.names_.at("true")) + ";");
        line(1, "rt.error_symbol = " + number(program_.names_.at("error")) + ";");
        line(1, "rt.evaluation_error_symbol = " + number(program_.names_.at("evaluation_error")) + ";");
        for (const std::string_view fault : {"instantiation_error", "zero_divisor", "int_overflow", "float_overflow", "undefined"}) {
            line(1, "rt." + std::string(fault) + " = " +
                 constant_value(program_.names_.at(std::string(fault))) + ";");
        }
        for (Id i = 0; i < program_.symbols_.size(); ++i) {
            const auto op = dispatch_name(goal_ops, program_.symbols_[i]);
            if (!op.empty()) {
                line(1, "rt.operations[" + number(i) + "] = GoalOp::" + op + ";");
                const auto& text = program_.symbols_[i];
                for (Id arity = 0; arity <= 5; ++arity) {
                    const bool direct =
                        (arity == 0 && (text == "!" || text == "true" || text == "fail" || text == "nl" || text == "flush_output")) ||
                        (arity == 1 && (text == "var" || text == "integer" || text == "asserta" || text == "assertz" ||
                                        text == "retract" || text == "retractall" || text == "write" || text == "writeq" ||
                                        text == "get_code" || text == "peek_code" || text == "put_code")) ||
                        (arity == 2 && (text == "=" || text == "is" || comparison(text)));
                    if (direct || control_goal(text, arity)) {
                        line(1, "rt.builtins.insert(predicate_key(" + number(i) + ", " + number(arity) + "));");
                    }
                }
            }
        }
        for (const auto& definition : definitions_) {
            const auto id = number(symbols_.at(definition.key));
            const auto target = "predicate_key(" + number(definition.key.symbol) + ", " +
                                number(definition.key.arity) + ")";
            line(1, "rt.predicates.emplace(" + target + ",");
            line(2, "+[](Context& rt, [[maybe_unused]] std::span<const Word> a, Continuation next) {");
            std::string args = "{";
            for (Id i = 0; i < definition.key.arity; ++i) {
                args += (i ? ", " : "") + std::string("a[") + number(i) + "]";
            }
            line(3, "return " + name(definition.key) + "(rt, " + args + "}, next);");
            line(2, "});");
            if (definition.dynamic) {
                line(1, "rt.dynamic_ids.emplace(" + target + ", " + id + ");");
                line(1, "rt.dynamic[" + id + "].set_key(predicate_key(" + number(definition.logical.symbol) +
                        ", " + number(definition.logical.arity) + "), " + module_arg(definition.module) + ");");
            }
        }
        for (const auto& [module, scope] : visible_) {
            for (const auto& [raw, actual] : scope) {
                line(1, "rt.module_targets[" + module_arg(module) + "].emplace(predicate_key(" +
                     number(raw.symbol) + ", " + number(raw.arity) + "), predicate_key(" +
                     number(actual.symbol) + ", " + number(actual.arity) + "));");
            }
        }
        for (const auto& [module, exports] : program_.exports_) {
            std::string keys;
            for (const auto key : exports) keys += "predicate_key(" + number(key.symbol) + ", " + number(key.arity) + "), ";
            line(1, "rt.module_exports[" + number(module) + "] = {" + keys + "};");
        }
        for (const auto& [module, specs] : program_.operator_exports_) {
            for (const auto& spec : specs) {
                line(1, "rt.module_operator_exports[" + number(module) + "].push_back({" + cpp_string(spec.name) + ", " +
                     std::to_string(spec.priority) + ", prolog::Fixity::" +
                     prolog::fixity_names[static_cast<std::size_t>(spec.fixity)] + "});");
            }
        }
    }
    for (const auto& definition : definitions_) {
        if (definition.dynamic) {
            for (const Id row : *definition.clauses) {
                const auto& clause = program_.clauses_[row];
                line(1, "{");
                line(2, "Context::Scope temporaries(rt);");
                for (Id i = 0; i < clause.variables; ++i) {
                    line(2, "const Word " + var(i) + " = rt.fresh();");
                }
                line(2, "rt.dynamic[" + number(symbols_.at(definition.key)) + "].insert(rt, " +
                     array(definition.key.arity) + arguments(clause.head) + ", false, " +
                     body_value(clause.body) + ", " + module_arg(definition.module) + ");");
                line(1, "}");
            }
        }
        if (!definition.table) {
            continue;
        }
        line(1, "rt.relations[" + number(symbols_.at(definition.key)) + "].build(rt, " +
             number(definition.key.arity) + ", {");
        for (const Id row : *definition.clauses) {
            std::string entries;
            for (const Id arg : program_.templates_[program_.clauses_[row].head].args) {
                entries += ground_[arg] + ", ";
            }
            line(2, entries);
        }
        line(1, "});");
    }
    for (const auto& initializer : program_.initializers_) {
        line(1, "{");
        line(2, "Context::Scope temporaries(rt);");
        for (Id i = 0; i < initializer.variables; ++i) line(2, "[[maybe_unused]] const Word " + var(i) + " = rt.fresh();");
        line(2, "rt.initialize(" + value(initializer.goal, true) + ", " + module_arg(initializer.module) + ");");
        line(1, "}");
    }
    line(0, "}");
}

void NativeCompiler::emit_interface() {
    line(0, "Entry entry(std::string_view predicate) {");
    for (const auto& definition : definitions_) {
        if (definition.key.arity == 2 && definition.module != none) {
            const auto qualified = program_.symbols_[definition.module] + ":" +
                                   program_.symbols_[definition.logical.symbol];
            line(1, "if (predicate == " + cpp_string(qualified) +
                 ") return " + name(definition.key, true) + ";");
        }
    }
    for (const auto& [raw, actual] : visible_.at(none)) {
        if (raw.arity == 2) {
            line(1, "if (predicate == " + cpp_string(program_.symbols_[raw.symbol]) +
                 ") return " + name(actual, true) + ";");
        }
    }
    line(1, "throw std::runtime_error(\"unknown exported predicate\");");
    line(0, "}");
    line(0, "Word constant(std::string_view selector) {");
    for (Id i = 0; i < program_.symbols_.size(); ++i) {
        const auto literal = program_.numbers_.find(i);
        if (literal != program_.numbers_.end() && literal->second.floating) continue;
        line(1, "if (selector == " + cpp_string(program_.symbols_[i]) + ") return " + constant_value(i) + ";");
    }
    line(1, "throw std::runtime_error(\"unknown query input\");");
    line(0, "}");
}

void NativeCompiler::generate() {
    program_.intern(",");
    program_.intern(":-");
    program_.intern("=");
    program_.intern("phrase");
    program_.intern("end_of_file");
    for (const std::string_view fault : {"error", "evaluation_error", "instantiation_error",
                                          "zero_divisor", "int_overflow", "float_overflow", "undefined"}) {
        program_.intern(fault);
    }
    for (const auto& entry : arithmetic_ops) program_.intern(entry.first);
    for (const auto& entry : goal_ops) program_.intern(entry.first);
    program_.index();
    collect_ground();
    const auto add_definition = [&](Key target, bool dynamic) {
        if (!symbols_.try_emplace(target, definitions_.size()).second) {
            return;
        }
        const auto& rows = program_.predicates_.at(target).clauses;
        bool ground_facts = true;
        for (const Id row : rows) {
            const auto& fact = program_.clauses_[row];
            ground_facts = ground_facts && fact.body.empty() && !ground_[fact.head].empty();
        }
        const auto qualified = program_.qualified_.find(target.symbol);
        const Id module = qualified == program_.qualified_.end() ? none : qualified->second.first;
        const Id logical = module == none ? target.symbol : qualified->second.second;
        definitions_.push_back({target, {logical, target.arity}, module, &rows, !dynamic && ground_facts,
                                !dynamic && ground_facts && target.arity && rows.size() > 4, dynamic});
    };
    for (const Key target : program_.dynamic_) {
        add_definition(target, true);
    }
    for (const auto& clause : program_.clauses_) {
        add_definition(key(clause.head), false);
    }
    resolve_modules();
    line(0, "#include \"native_runtime.h\"");
    line(0, "namespace native {");
    for (const auto& definition : definitions_) {
        line(0, signature(definition, false) + ";");
        if (definition.key.arity && !definition.table && !definition.dynamic) {
            line(0, signature(definition, true) + ";");
        }
    }
    for (const auto& definition : definitions_) {
        emit_definition(definition, false);
        if (definition.key.arity && !definition.table && !definition.dynamic) {
            emit_definition(definition, true);
        }
    }
    emit_load();
    emit_interface();
    line(0, "}");
}
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: native-codegen OUTPUT [INPUT ...]\n";
        return 1;
    }
    try {
        logic::Program program;
        program.load(native_lists);
        std::unordered_set<std::string> loaded;
        const auto load = [&](const std::filesystem::path& path) {
            const auto canonical = std::filesystem::weakly_canonical(path);
            if (loaded.insert(canonical.string()).second) program.load(logic::read(canonical), canonical.string());
        };
        program.import_loader([&](std::string_view reference, std::string_view origin) {
            auto path = std::filesystem::path(origin).parent_path() / std::filesystem::path(reference);
            if (!path.has_extension() && !std::filesystem::exists(path)) path += ".pl";
            if (std::filesystem::exists(path)) load(path);
        });
        for (int i = 2; i < argc; ++i) {
            load(std::filesystem::path(argv[i]));
        }
        std::ofstream output(argv[1]);
        output.exceptions(std::ios::badbit | std::ios::failbit);
        logic::NativeCompiler(program, output).generate();
        output.close();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
