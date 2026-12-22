#include "logic.h"
#include "prolog_syntax.h"
#include "prolog_text.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>
#include <span>
#include <iterator>
#include <ostream>
#include <stdexcept>

namespace logic {
namespace {
bool alpha(char ch) { return std::isalpha(static_cast<unsigned char>(ch)) != 0; }
bool digit(char ch) { return std::isdigit(static_cast<unsigned char>(ch)) != 0; }

struct GroundKey {
    Id symbol;
    Rows args;
    bool operator==(const GroundKey&) const = default;
};

struct GroundHash {
    std::size_t operator()(const GroundKey& key) const noexcept {
        std::size_t hash = key.symbol;
        for (const Id child : key.args) {
            hash = hash * 16777619u ^ child;
        }
        return hash;
    }
};
}

class Parser {
public:
    Parser(Program& program, std::string_view text, std::string_view source = {})
        : program_(program), original_(text), text_(text), source_(source) {
        if (text.starts_with("\xef\xbb\xbf")) offset_ = 3;
        convert_remainder();
    }

    void load() {
        while (peek() != '\0') {
            variables_.clear();
            variable_count_ = 0;
            if (take(":-")) {
                directive();
                continue;
            }
            Clause clause{term(), {}, 0};
            if (take("-->")) {
                expand_grammar(clause, term());
            } else if (take(":-")) {
                append_goals(term(), clause.body);
            }
            require(".");
            clause.variables = variable_count_;
            clause.module = module_;
            const auto callable = [&](Id id) {
                const auto symbol = program_.templates_[id].symbol;
                if (symbol == none || program_.numbers_.contains(symbol)) {
                    error("expected a callable goal");
                }
            };
            callable(clause.head);
            auto& head = program_.templates_[clause.head];
            head.symbol = program_.scoped(module_, head.symbol);
            for (const Id goal : clause.body) {
                callable(goal);
            }
            program_.clauses_.push_back(std::move(clause));
        }
        program_.initializers_.insert(program_.initializers_.end(), initializers_.begin(), initializers_.end());
    }

    Query query() {
        Query result;
        take("?-");
        append_goals(term(), result.goals);
        for (const Id id : result.goals) {
            if (program_.templates_[id].symbol == none) {
                error("variable in callable position");
            }
        }
        take(".");
        if (peek() != '\0') {
            error("unexpected text after query");
        }
        for (const auto& [name, id] : variables_) {
            result.names.emplace_back(id, name);
        }
        std::sort(result.names.begin(), result.names.end());
        result.variables = variable_count_;
        return result;
    }

    Id variable(std::string_view name) {
        if (name == "_") return add({none, variable_count_++, {}});
        const auto [it, inserted] = variables_.try_emplace(std::string(name), variable_count_);
        if (inserted) ++variable_count_;
        return add({none, it->second, {}});
    }

    Id number(std::string_view text, bool floating) {
        if (floating) {
            double value;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || !std::isfinite(value)) {
                error("invalid floating-point literal");
            }
            char buffer[48];
            const auto rendered = std::to_chars(buffer, buffer + sizeof(buffer), value);
            std::string canonical(buffer, rendered.ptr);
            if (canonical.find_first_of(".eE") == std::string::npos) canonical += ".0";
            return add({program_.intern_number(canonical, {true, value}), none, {}});
        }
        int value;
        if (prolog::parse_integer(text, value) != std::errc{}) {
            error("integer outside supported range");
        }
        return add({program_.intern_number(std::to_string(value), {false, static_cast<double>(value)}), none, {}});
    }

    Id make(std::string_view name, std::span<const Id> args) {
        if (args.size() > 65535) error("maximum term arity exceeded");
        return add({program_.intern(name), none, {args.begin(), args.end()}});
    }

    Id make(std::string_view name, std::initializer_list<Id> args) {
        return make(name, std::span<const Id>(args.begin(), args.size()));
    }

    Id double_quoted(std::string_view text) {
        if (program_.double_quotes_ == prolog::DoubleQuotes::atom) return make(text, {});
        Rows items;
        while (!text.empty()) {
            const auto code = prolog::decode(text);
            if (!code) error("invalid UTF-8 literal");
            items.push_back(program_.double_quotes_ == prolog::DoubleQuotes::chars ?
                make(text.substr(0, code->width), {}) : number(std::to_string(code->code), false));
            text.remove_prefix(code->width);
        }
        auto tail = make("[]", {});
        for (auto item = items.rbegin(); item != items.rend(); ++item) tail = make(".", {*item, tail});
        return tail;
    }

private:
    void convert_remainder() {
        if (!offsets_.empty()) {
            const auto upper = std::upper_bound(offsets_.begin(), offsets_.end(), offset_,
                [](std::size_t offset, const auto& position) { return offset < position.first; });
            const auto [out, in] = *std::prev(upper);
            offset_ = in + (offset_ - out);
            offsets_.clear();
        }
        if (!program_.lexical_.convert) {
            text_ = original_;
            return;
        }
        converted_.assign(original_.substr(0, offset_));
        prolog::StringSource source{original_, offset_};
        offsets_.emplace_back(offset_, offset_);
        prolog::scan_source(source, converted_, program_.lexical_, false, &offsets_);
        text_ = converted_;
    }

    [[noreturn]] void error(std::string_view message) const {
        throw std::runtime_error(std::string(message) + " at byte " + std::to_string(offset_));
    }

    char peek() {
        prolog::skip_layout(text_, offset_);
        return offset_ < text_.size() ? text_[offset_] : '\0';
    }

    bool take(std::string_view token) {
        peek();
        if (text_.substr(offset_).starts_with(token)) {
            offset_ += token.size();
            return true;
        }
        return false;
    }

    void require(std::string_view token) {
        if (!take(token)) {
            error("expected " + std::string(token));
        }
    }

    bool take_word(std::string_view token) {
        peek();
        const auto end = offset_ + token.size();
        if (!text_.substr(offset_).starts_with(token) ||
            (end < text_.size() && (alpha(text_[end]) || digit(text_[end]) || text_[end] == '_'))) {
            return false;
        }
        offset_ = end;
        return true;
    }

    Key indicator() {
        const auto first = peek();
        const Id symbol_id = term(399);
        const auto& symbol = program_.templates_[symbol_id];
        if (symbol.symbol == none || !symbol.args.empty() || !(alpha(first) || first == '\'')) {
            error("expected a predicate name");
        }
        const Id name = symbol.symbol;
        const bool grammar = take("//");
        if (!grammar) require("/");
        const Id arity_id = term(399);
        const auto& arity = program_.templates_[arity_id];
        if (arity.symbol == none || !arity.args.empty()) error("expected predicate arity");
        const auto width_term = program_.numbers_.find(arity.symbol);
        if (width_term == program_.numbers_.end() || width_term->second.floating || width_term->second.value < 0) {
            error("expected predicate arity");
        }
        const auto width = static_cast<Id>(width_term->second.value);
        return {name, width + (grammar ? 2 : 0)};
    }

    Id literal_atom(Id id) {
        const auto& term = program_.templates_[id];
        if (term.symbol == none || !term.args.empty() || program_.numbers_.contains(term.symbol)) error("expected an atom");
        return term.symbol;
    }

    Rows elements(Id id) {
        Rows result;
        const auto nil = program_.intern("[]"), cons = program_.intern(".");
        for (;;) {
            const auto& term = program_.templates_[id];
            if (term.symbol == nil && term.args.empty()) return result;
            if (term.symbol != cons || term.args.size() != 2) error("expected a proper list");
            result.push_back(term.args[0]);
            id = term.args[1];
        }
    }

    int integer_literal(Id id) const {
        const auto& term = program_.templates_[id];
        const auto value = program_.numbers_.find(term.symbol);
        if (!term.args.empty() || value == program_.numbers_.end() || value->second.floating) error("expected an integer");
        return static_cast<int>(value->second.value);
    }

    std::vector<prolog::OperatorSpec> operator_specs(Id priority, Id fixity, Id names) {
        const int precedence = integer_literal(priority);
        if (precedence < 0 || precedence > 1200) error("invalid operator priority");
        const auto& specifier = program_.symbols_[literal_atom(fixity)];
        const auto form = std::find(prolog::fixity_names.begin(), prolog::fixity_names.end(), specifier);
        if (form == prolog::fixity_names.end()) error("invalid operator specifier");
        const auto fix = static_cast<prolog::Fixity>(form - prolog::fixity_names.begin());
        const auto nil = program_.intern("[]"), cons = program_.intern(".");
        const auto principal = program_.templates_[names].symbol;
        const auto items = principal == nil || principal == cons ? elements(names) : Rows{names};
        std::vector<prolog::OperatorSpec> result;
        for (auto item : items) result.push_back({program_.symbols_[literal_atom(item)], precedence, fix});
        return result;
    }

    ModuleItems module_items(Id list) {
        ModuleItems result;
        for (const auto item : elements(list)) {
            const auto& term = program_.templates_[item];
            if (term.symbol == none) error("expected a predicate or operator indicator");
            const auto& name = program_.symbols_[term.symbol];
            if (name == "op" && term.args.size() == 3) {
                const auto specs = operator_specs(term.args[0], term.args[1], term.args[2]);
                result.operators.insert(result.operators.end(), specs.begin(), specs.end());
                continue;
            }
            if ((name != "/" && name != "//") || term.args.size() != 2) error("expected a predicate or operator indicator");
            const auto arity = integer_literal(term.args[1]);
            const auto extra = name == "//" ? 2 : 0;
            if (arity < 0 || arity > 65535 - extra) error("unsupported predicate arity");
            result.predicates.push_back({literal_atom(term.args[0]), static_cast<Id>(arity + extra)});
        }
        return result;
    }

    void install_operator(const prolog::OperatorSpec& spec, bool publish = false) {
        if (prolog::reserved_operator(spec.name)) error("cannot redefine reserved operator");
        if (prolog::invalid_bar_operator(spec)) error("invalid bar operator declaration");
        auto& table = program_.operator_tables_[module_];
        if (table.conflicts(spec.name, spec.priority, spec.fixity)) error("operator cannot be both infix and postfix");
        table.set(spec.name, spec.priority, spec.fixity);
        program_.operator_declarations_.push_back({module_, program_.intern(spec.name), spec.priority, spec.fixity});
        if (publish) prolog::publish_operator(program_.operator_exports_[module_], spec);
    }

    void directive() {
        if (take_word("initialization")) {
            require("(");
            const auto goal = term(999);
            if (take(",") && program_.symbols_[literal_atom(term(999))] != "after_load") error("unsupported initialization phase");
            require(")");
            require(".");
            initializers_.push_back({module_, goal, variable_count_});
            return;
        }
        if (take_word("char_conversion")) {
            require("(");
            const auto from = term(999);
            require(",");
            const auto to = term(999);
            require(")");
            require(".");
            const auto character = [&](Id id) {
                const auto& term = program_.templates_[id];
                if (term.symbol == none || !term.args.empty() || program_.numbers_.contains(term.symbol)) error("expected a character atom");
                const auto& name = program_.symbols_[term.symbol];
                const auto decoded = prolog::decode(name);
                if (!decoded || decoded->width != name.size()) error("expected a single Unicode character");
                return decoded->code;
            };
            const auto in = character(from);
            const auto out = character(to);
            program_.lexical_.set_conversion(in, out);
            convert_remainder();
            return;
        }
        if (take_word("set_prolog_flag")) {
            require("(");
            const auto name = term(999);
            require(",");
            const auto value = term(999);
            require(")");
            require(".");
            const auto atom = [&](Id id) -> std::string_view {
                const auto& term = program_.templates_[id];
                if (term.symbol == none || !term.args.empty() || program_.numbers_.contains(term.symbol)) error("expected flag atom");
                return program_.symbols_[term.symbol];
            };
            const auto flag = atom(name);
            const auto setting = atom(value);
            if (flag == "double_quotes") {
                const auto found = std::find(prolog::double_quotes_names.begin(), prolog::double_quotes_names.end(), setting);
                if (found == prolog::double_quotes_names.end()) error("invalid double_quotes setting");
                program_.double_quotes_ = static_cast<prolog::DoubleQuotes>(found - prolog::double_quotes_names.begin());
            } else if (flag == "unknown") {
                const auto found = std::find(prolog::unknown_names.begin(), prolog::unknown_names.end(), setting);
                if (found == prolog::unknown_names.end()) error("invalid unknown setting");
                program_.unknown_ = static_cast<prolog::Unknown>(found - prolog::unknown_names.begin());
            } else if (flag == "char_conversion" || flag == "character_escapes") {
                if (setting != "on" && setting != "off" && setting != "true" && setting != "false") error("invalid lexical flag setting");
                const bool enabled = setting == "on" || setting == "true";
                if (flag == "char_conversion") program_.lexical_.convert = enabled;
                else program_.lexical_.escapes = enabled;
                convert_remainder();
            } else if (flag == "debug" && (setting == "off" || setting == "false")) {
                return;
            } else error("unsupported Prolog flag");
            return;
        }
        if (take_word("op")) {
            require("(");
            const Id priority = term(999);
            require(",");
            const Id fixity = term(999);
            require(",");
            const Id names = term(999);
            require(")");
            require(".");
            for (const auto& spec : operator_specs(priority, fixity, names)) install_operator(spec);
            return;
        }
        if (take_word("module")) {
            require("(");
            const auto name = literal_atom(term(999));
            if (module_ != none || program_.symbols_[name] == "user") error("invalid module declaration");
            module_ = name;
            require(",");
            const auto published = module_items(term(999));
            if (!program_.exports_.try_emplace(module_, published.predicates).second) error("module already declared");
            require(")");
            require(".");
            for (const auto& spec : published.operators) install_operator(spec, true);
            if (!source_.empty()) {
                program_.module_paths_.try_emplace(std::string(source_), module_);
                program_.module_files_.try_emplace(std::filesystem::path(source_).stem().string(), module_);
            }
            return;
        }
        const bool reexport = take_word("reexport");
        if (reexport || take_word("use_module")) {
            if (reexport && module_ == none) error("reexport requires a module declaration");
            require("(");
            const auto source = term(999);
            const auto& term = program_.templates_[source];
            if (term.symbol == none) error("invalid module reference");
            std::string file = program_.symbols_[term.symbol];
            if (!term.args.empty()) {
                if (file != "library" || term.args.size() != 1) error("unsupported module reference");
                const auto& library = program_.templates_[term.args[0]];
                if (library.symbol == none || !library.args.empty() || program_.symbols_[library.symbol] != "lists") {
                    error("only library(lists) is bundled");
                }
                file = "native_lists";
            }
            auto requested = take(",") ? std::optional(module_items(this->term(999))) : std::nullopt;
            require(")");
            require(".");
            auto provider = program_.imported_module(file, source_);
            if (provider == none && program_.import_loader_) {
                program_.import_loader_(file, source_);
                provider = program_.imported_module(file, source_);
            }
            if (provider != none) {
                const auto published = program_.operator_exports_[provider];
                const auto& selected = requested ? requested->operators : published;
                for (const auto& spec : selected) {
                    if (std::find(published.begin(), published.end(), spec) == published.end()) error("operator is not exported");
                    install_operator(spec, reexport);
                }
            }
            program_.imports_.push_back({module_, std::move(file), provider, std::move(requested), reexport});
            return;
        }
        if (!take_word("dynamic")) error("unsupported directive");
        const bool grouped = take("(");
        do {
            auto key = indicator();
            key.symbol = program_.scoped(module_, key.symbol);
            if (std::find(program_.dynamic_.begin(), program_.dynamic_.end(), key) ==
                program_.dynamic_.end()) {
                program_.dynamic_.push_back(key);
            }
        } while (take(","));
        if (grouped) {
            require(")");
        }
        require(".");
    }

    Id add(TemplateTerm term) {
        const auto id = static_cast<Id>(program_.templates_.size());
        program_.templates_.push_back(std::move(term));
        return id;
    }

    void append_goals(Id source, Rows& goals) const {
        const auto& term = program_.templates_[source];
        if (term.symbol != none && program_.symbols_[term.symbol] == "," && term.args.size() == 2) {
            append_goals(term.args[0], goals);
            append_goals(term.args[1], goals);
        } else {
            goals.push_back(source);
        }
    }

    Id fresh_grammar_variable() { return add({none, variable_count_++, {}}); }

    Id binary(std::string_view name, Id left, Id right) {
        return add({program_.intern(name), none, {left, right}});
    }

    bool grammar_list(Id source) const {
        const auto& term = program_.templates_[source];
        if (term.symbol == none) return false;
        const auto& symbol = program_.symbols_[term.symbol];
        return (symbol == "[]" && term.args.empty()) || (symbol == "." && term.args.size() == 2);
    }

    Id grammar_tail(Id source, Id tail) {
        Rows items;
        while (grammar_list(source)) {
            const auto& term = program_.templates_[source];
            if (term.args.empty()) {
                for (auto item = items.rbegin(); item != items.rend(); ++item) {
                    tail = binary(".", *item, tail);
                }
                return tail;
            }
            items.push_back(term.args[0]);
            source = term.args[1];
        }
        error("grammar terminals must be a proper list");
    }

    Id grammar_call(Id source, Id input, Id output) {
        auto term = program_.templates_[source];
        if (term.symbol == none) {
            return add({program_.intern("phrase"), none, {source, input, output}});
        }
        if (program_.symbols_[term.symbol] == ":" && term.args.size() == 2) {
            const Id inner = grammar_call(term.args[1], input, output);
            return binary(":", term.args[0], inner);
        }
        term.args.push_back(input);
        term.args.push_back(output);
        return add(std::move(term));
    }

    Id grammar_goal(Id source, Id input, Id output) {
        if (grammar_list(source)) return binary("=", input, grammar_tail(source, output));
        const auto term = program_.templates_[source];
        if (term.symbol != none) {
            const auto symbol = program_.symbols_[term.symbol];
            if (term.args.size() == 2 && (symbol == "," || symbol == "->")) {
                const Id middle = fresh_grammar_variable();
                const Id left = grammar_goal(term.args[0], input, middle);
                const Id right = grammar_goal(term.args[1], middle, output);
                return binary(symbol, left, right);
            }
            if (symbol == ";" && term.args.size() == 2) {
                const Id left = grammar_goal(term.args[0], input, output);
                const Id right = grammar_goal(term.args[1], input, output);
                return binary(";", left, right);
            }
            if (symbol == ":" && term.args.size() == 2) {
                const Id call = grammar_goal(term.args[1], input, output);
                return binary(":", term.args[0], call);
            }
            if ((symbol == "!" && term.args.empty()) || (symbol == "{}" && term.args.size() == 1)) {
                const Id state = binary("=", input, output);
                return binary(",", symbol == "!" ? source : term.args[0], state);
            }
            if (symbol == "\\+" && term.args.size() == 1) {
                const Id probe = grammar_goal(term.args[0], input, fresh_grammar_variable());
                const Id negated = add({term.symbol, none, {probe}});
                return binary(",", negated, binary("=", input, output));
            }
        }
        return grammar_call(source, input, output);
    }

    void expand_grammar(Clause& clause, Id body) {
        const Id output = fresh_grammar_variable();
        if (grammar_list(body)) {
            const Id pattern = grammar_tail(body, output);
            clause.head = grammar_call(clause.head, pattern, output);
            return;
        }
        const Id input = fresh_grammar_variable();
        const auto& rule = program_.templates_[body];
        if (rule.symbol != none && program_.symbols_[rule.symbol] == "," && rule.args.size() == 2 &&
            grammar_list(rule.args[0])) {
            const Id first = rule.args[0];
            const Id rest = rule.args[1];
            const Id pattern = grammar_tail(first, input);
            clause.head = grammar_call(clause.head, pattern, output);
            append_goals(grammar_goal(rest, input, output), clause.body);
        } else {
            clause.head = grammar_call(clause.head, input, output);
            append_goals(grammar_goal(body, input, output), clause.body);
        }
    }

    Id term(int maximum = 1199) {
        return prolog::TermParser<Id, Parser>(text_, offset_, program_.operator_tables_[module_], *this,
                                              program_.lexical_.escapes).term(maximum);
    }
    Program& program_;
    std::string_view original_;
    std::string converted_;
    prolog::SourceOffsets offsets_;
    std::vector<Initializer> initializers_;
    std::string_view text_;
    std::string_view source_;
    Id module_ = none;
    std::size_t offset_ = 0;
    Id variable_count_ = 0;
    std::unordered_map<std::string, Id> variables_;
};

Id Program::imported_module(std::string_view reference, std::string_view origin) const {
    if (!origin.empty()) {
        std::error_code error;
        auto candidate = std::filesystem::path(origin).parent_path() / std::filesystem::path(reference);
        if (!candidate.has_extension() && !std::filesystem::exists(candidate, error)) candidate += ".pl";
        const auto canonical = std::filesystem::weakly_canonical(candidate, error);
        if (!error) {
            if (const auto path = module_paths_.find(canonical.string()); path != module_paths_.end()) return path->second;
        }
    }
    if (const auto name = names_.find(std::string(reference)); name != names_.end() && exports_.contains(name->second)) return name->second;
    const auto file = module_files_.find(std::filesystem::path(reference).stem().string());
    return file == module_files_.end() ? none : file->second;
}

Id Program::intern(std::string_view name) {
    const auto [it, inserted] = names_.try_emplace(std::string(name), static_cast<Id>(symbols_.size()));
    if (inserted) {
        symbols_.push_back(it->first);
    }
    return it->second;
}

Id Program::intern_number(std::string_view text, NumberLiteral literal) {
    const auto [it, inserted] = number_names_.try_emplace(std::string(text), static_cast<Id>(symbols_.size()));
    if (inserted) {
        symbols_.push_back(it->first);
        numbers_.emplace(it->second, literal);
    }
    return it->second;
}

Id Program::scoped(Id module, Id name) {
    if (module == none) return name;
    const auto symbol = intern("$module$" + std::to_string(module) + "$" + std::to_string(name));
    qualified_.try_emplace(symbol, module, name);
    return symbol;
}

void Program::load(std::string_view text, std::string_view source) {
    Parser(*this, text, source).load();
}

Query Program::parse_query(std::string_view text) {
    return Parser(*this, text).query();
}

void Program::index() {
    intern("=");
    intern("true");
    intern("fail");
    predicates_.clear();
    for (const auto key : dynamic_) {
        predicates_.try_emplace(key);
    }
    for (Id row = 0; row < clauses_.size(); ++row) {
        const auto& head = templates_[clauses_[row].head];
        auto& predicate = predicates_[{head.symbol, static_cast<Id>(head.args.size())}];
        predicate.clauses.push_back(row);
        predicate.columns.resize(head.args.size());
        for (std::size_t i = 0; i < head.args.size(); ++i) {
            const auto& arg = templates_[head.args[i]];
            auto& column = predicate.columns[i];
            if (arg.symbol == none) {
                column.variable.push_back(row);
            } else {
                column.rows[{arg.symbol, static_cast<Id>(arg.args.size())}].push_back(row);
            }
        }
    }
    for (auto& [key, predicate] : predicates_) {
        for (auto& column : predicate.columns) {
            if (column.variable.empty()) {
                continue;
            }
            for (auto& [term, rows] : column.rows) {
                Rows joined;
                joined.reserve(rows.size() + column.variable.size());
                std::merge(rows.begin(), rows.end(), column.variable.begin(), column.variable.end(),
                           std::back_inserter(joined));
                rows = std::move(joined);
            }
        }
        if (predicate.clauses.size() <= 4) {
            std::size_t best = predicate.clauses.size();
            for (Id i = 0; i < predicate.columns.size(); ++i) {
                const auto& column = predicate.columns[i];
                if (column.rows.size() < 2) {
                    continue;
                }
                std::size_t largest = column.variable.size();
                for (const auto& entry : column.rows) {
                    largest = std::max(largest, entry.second.size());
                }
                if (largest < best) {
                    best = largest;
                    predicate.small_column = i;
                }
            }
            if (predicate.small_column != none) {
                const auto& rows = predicate.columns[predicate.small_column].rows;
                predicate.small_keys.assign(rows.begin(), rows.end());
            }
        }
    }
}

Engine::Engine(const Program& program, bool indexed)
    : program_(program), indexed_(indexed), equals_(program.names_.at("=")),
      true_(program.names_.at("true")), fail_(program.names_.at("fail")),
      ground_(program.templates_.size(), none), body_targets_(program.templates_.size()) {
    std::vector<Id> atoms(program.symbols_.size(), none);
    std::unordered_map<GroundKey, Id, GroundHash> compounds;
    // The parser appends a template only after all of its children.
    for (Id id = 0; id < program.templates_.size(); ++id) {
        const auto& term = program.templates_[id];
        if (term.symbol == none) {
            continue;
        }
        if (term.args.empty()) {
            auto& atom = atoms[term.symbol];
            if (atom == none) {
                atom = node(term.symbol);
            }
            ground_[id] = atom;
        } else if (std::all_of(term.args.begin(), term.args.end(),
                               [&](Id child) { return ground_[child] != none; })) {
            GroundKey key{term.symbol, {}};
            key.args.reserve(term.args.size());
            for (const Id child : term.args) {
                key.args.push_back(ground_[child]);
            }
            const auto [it, inserted] = compounds.try_emplace(std::move(key), none);
            if (inserted) {
                it->second = node(term.symbol, static_cast<Id>(term.args.size()));
                const Id args = terms_[it->second].args;
                std::copy(it->first.args.begin(), it->first.args.end(), args_.begin() + args);
            }
            ground_[id] = it->second;
        }
    }
    for (const auto& clause : program.clauses_) {
        for (const Id call : clause.body) {
            const auto& term = program.templates_[call];
            const auto arity = static_cast<Id>(term.args.size());
            body_targets_[call] = {term.symbol, arity, resolve(term.symbol, arity)};
        }
    }
    permanent_ = mark();
}

const Predicate* Engine::resolve(Id symbol, Id arity) const {
    const auto predicate = program_.predicates_.find({symbol, arity});
    return predicate == program_.predicates_.end() ? nullptr : &predicate->second;
}

Id Engine::node(Id symbol, Id arity) {
    const auto id = static_cast<Id>(terms_.size());
    terms_.push_back({symbol, arity, allocate_args(arity), none});
    return id;
}

Id Engine::allocate_args(Id arity) {
    const auto start = static_cast<Id>(args_.size());
    args_.resize(args_.size() + arity);
    return start;
}

Id Engine::instantiate(Id source) {
    if (source < ground_.size() && ground_[source] != none) {
        return ground_[source];
    }
    const auto& term = program_.templates_[source];
    if (term.symbol == none) {
        auto& id = variables_[term.variable];
        if (id == none) {
            id = node(none);
        }
        return id;
    }
    const auto id = node(term.symbol, static_cast<Id>(term.args.size()));
    const Id args = terms_[id].args;
    for (Id i = 0; i < term.args.size(); ++i) {
        args_[args + i] = instantiate(term.args[i]);
    }
    return id;
}

Id Engine::root(Id id) const {
    while (terms_[id].binding != none) {
        id = terms_[id].binding;
    }
    return id;
}

Engine::Unification Engine::unify_pair(Id& left, Id& right) {
    left = root(left);
    right = root(right);
    if (left == right) {
        return Unification::done;
    }
    if (left < permanent_.terms && right < permanent_.terms) {
        return Unification::failure;
    }
    if (terms_[right].symbol == none &&
        (terms_[left].symbol != none || right > left)) {
        std::swap(left, right);
    }
    if (terms_[left].symbol == none) {
        terms_[left].binding = right;
        if (left < trail_limit_) {
            trail_.push_back(left);
        }
        return Unification::done;
    }
    const auto& x = terms_[left];
    const auto& y = terms_[right];
    if (x.symbol != y.symbol || x.arity != y.arity) {
        return Unification::failure;
    }
    return x.arity == 0 ? Unification::done : Unification::compound;
}

bool Engine::unify(Id left, Id right) {
    auto step = unify_pair(left, right);
    if (step != Unification::compound) {
        return step == Unification::done;
    }
    equations_.clear();
    compared_.clear();
    for (;;) {
        if (step == Unification::compound) {
            // Remember compound pairs so independently created rational trees can unify.
            const auto pair = std::make_pair(std::min(left, right), std::max(left, right));
            if (std::find(compared_.begin(), compared_.end(), pair) == compared_.end()) {
                compared_.push_back(pair);
                const auto& x = terms_[left];
                const auto& y = terms_[right];
                for (Id i = x.arity; i > 0; --i) {
                    equations_.emplace_back(args_[x.args + i - 1], args_[y.args + i - 1]);
                }
            }
        }
        if (equations_.empty()) {
            return true;
        }
        const auto [a, b] = equations_.back();
        equations_.pop_back();
        left = a;
        right = b;
        step = unify_pair(left, right);
        if (step == Unification::failure) {
            return false;
        }
    }
}

bool Engine::match_head(Id target, Id pattern) {
    target = root(target);
    const auto& syntax = program_.templates_[pattern];
    if (syntax.symbol == none) {
        auto& variable = variables_[syntax.variable];
        if (variable == none) {
            variable = target;
            return true;
        }
        return unify(variable, target);
    }

    const auto call = terms_[target];
    if (call.symbol == none) {
        return unify(target, instantiate(pattern));
    }
    if (call.symbol != syntax.symbol || call.arity != syntax.args.size()) {
        return false;
    }
    for (Id i = 0; i < call.arity; ++i) {
        if (!match_head(args_[call.args + i], syntax.args[i])) {
            return false;
        }
    }
    return true;
}

const Rows* Engine::candidates(const Goal& goal) const {
    const auto* predicate = goal.target->predicate;
    if (!predicate) {
        throw std::runtime_error("undefined predicate " + program_.symbols_[goal.target->symbol]);
    }
    const Rows* rows = &predicate->clauses;
    if (!indexed_) {
        return rows;
    }
    if (predicate->small_column != none) {
        const auto i = predicate->small_column;
        const auto& arg = terms_[root(args_[goal.args + i])];
        if (arg.symbol == none) {
            return rows;
        }
        for (const auto& [key, matches] : predicate->small_keys) {
            if (key == Key{arg.symbol, arg.arity}) {
                return &matches;
            }
        }
        return &predicate->columns[i].variable;
    }
    if (rows->size() > 4) {
        for (Id i = 0; i < goal.target->arity; ++i) {
            const auto& arg = terms_[root(args_[goal.args + i])];
            if (arg.symbol == none) {
                continue;
            }
            const auto& column = predicate->columns[i];
            const auto found = column.rows.find({arg.symbol, arg.arity});
            const auto& matches = found == column.rows.end() ? column.variable : found->second;
            if (matches.size() < rows->size()) {
                rows = &matches;
            }
            if (rows->empty()) {
                break;
            }
        }
    }
    return rows;
}

Engine::Mark Engine::mark() const {
    return {terms_.size(), args_.size(), goals_.size(), trail_.size()};
}

void Engine::restore(Mark mark) {
    while (trail_.size() > mark.trail) {
        terms_[trail_.back()].binding = none;
        trail_.pop_back();
    }
    terms_.resize(mark.terms);
    args_.resize(mark.args);
    goals_.resize(mark.goals);
}

bool Engine::advance(Choice& choice, Id& next) {
    const Goal goal = goals_[choice.goal];
    const Id arity = goal.target->arity;
    // Younger variables disappear when this attempt's arena is rewound.
    trail_limit_ = choice.mark.terms;
    while (choice.offset < choice.rows->size()) {
        const auto& clause = program_.clauses_[(*choice.rows)[choice.offset++]];
        variables_.assign(clause.variables, none);
        const auto& head = program_.templates_[clause.head];
        Id i = 0;
        while (i < arity && match_head(args_[goal.args + i], head.args[i])) {
            ++i;
        }
        if (i == arity) {
            next = goal.next;
            for (auto it = clause.body.rbegin(); it != clause.body.rend(); ++it) {
                next = prepend(*it, next, body_targets_[*it]);
            }
            return true;
        }
        if (choice.offset < choice.rows->size()) {
            restore(choice.mark);
        }
    }
    return false;
}

int Engine::integer(Id id) const {
    const auto& term = terms_[root(id)];
    if (term.symbol == none || term.arity != 0) {
        throw std::runtime_error("answer is not a ground integer");
    }
    const auto& name = program_.symbols_[term.symbol];
    int value;
    const auto result = std::from_chars(name.data(), name.data() + name.size(), value);
    if (result.ec != std::errc{} || result.ptr != name.data() + name.size()) {
        throw std::runtime_error("answer is not a ground integer");
    }
    return value;
}

Id Engine::push_goal(Goal goal) {
    const auto id = static_cast<Id>(goals_.size());
    goals_.push_back(goal);
    return id;
}

Id Engine::prepend(Id source, Id next, const CallTarget& target) {
    const auto& term = program_.templates_[source];
    if (source < ground_.size() && ground_[source] != none) {
        return push_goal({terms_[ground_[source]].args, next, &target});
    }
    const Id args = allocate_args(target.arity);
    for (Id i = 0; i < target.arity; ++i) {
        args_[args + i] = instantiate(term.args[i]);
    }
    return push_goal({args, next, &target});
}

void Engine::solve(Id current, const std::function<void()>& answer) {
    for (;;) {
        if (current == none) {
            answer();
        } else {
            const Goal goal = goals_[current];
            const auto& target = *goal.target;
            if (target.symbol == equals_ && target.arity == 2) {
                trail_limit_ = choices_.empty() ? permanent_.terms : choices_.back().mark.terms;
                if (unify(args_[goal.args], args_[goal.args + 1])) {
                    current = goal.next;
                    continue;
                }
            } else if (target.symbol == true_ && target.arity == 0) {
                current = goal.next;
                continue;
            } else if (target.symbol != fail_ || target.arity != 0) {
                Choice choice{mark(), current, candidates(goal), 0};
                if (advance(choice, current)) {
                    if (choice.offset < choice.rows->size()) {
                        choices_.push_back(choice);
                    }
                    continue;
                }
            }
        }

        bool resumed = false;
        while (!choices_.empty()) {
            auto& choice = choices_.back();
            restore(choice.mark);
            resumed = advance(choice, current);
            if (choice.offset == choice.rows->size()) {
                choices_.pop_back();
            }
            if (resumed) {
                break;
            }
        }
        if (!resumed) {
            return;
        }
    }
}

void Engine::reset() {
    restore(permanent_);
    choices_.clear();
}

Engine::IntegerQuery Engine::prepare_integer_query(std::string_view predicate,
                                                    std::string_view selector) const {
    const Id symbol = program_.names_.at(std::string(predicate));
    return {symbol, program_.names_.at(std::string(selector)), resolve(symbol, 2)};
}

void Engine::query(IntegerQuery query, std::vector<int>& answers) {
    reset();
    answers.clear();
    const Id input = node(query.selector);
    const Id output = node(none);
    const Id args = allocate_args(2);
    args_[args] = input;
    args_[args + 1] = output;
    const CallTarget target{query.predicate, 2, query.dispatch};
    const Id goal = push_goal({args, none, &target});
    solve(goal, [&] { answers.push_back(integer(output)); });
}

void Engine::query(std::string_view predicate, std::string_view selector, std::vector<int>& answers) {
    query(prepare_integer_query(predicate, selector), answers);
}

std::string Engine::render(Id id, Rows& active, Rows& cycles) const {
    id = root(id);
    const auto& term = terms_[id];
    if (term.symbol == none) {
        return "_G" + std::to_string(id);
    }
    if (std::find(active.begin(), active.end(), id) != active.end()) {
        cycles.push_back(id);
        return "@" + std::to_string(id);
    }
    std::string result = program_.symbols_[term.symbol];
    if (term.arity != 0) {
        active.push_back(id);
        result += '(';
        for (Id i = 0; i < term.arity; ++i) {
            if (i != 0) {
                result += ", ";
            }
            result += render(args_[term.args + i], active, cycles);
        }
        result += ')';
        active.pop_back();
        if (std::find(cycles.begin(), cycles.end(), id) != cycles.end()) {
            result = "@" + std::to_string(id) + ":" + result;
        }
    }
    return result;
}

void Engine::query(const Query& query, std::ostream& output) {
    reset();
    variables_.assign(query.variables, none);
    std::vector<CallTarget> targets(query.goals.size());
    Id current = none;
    for (std::size_t i = query.goals.size(); i > 0; --i) {
        const Id source = query.goals[i - 1];
        const auto& term = program_.templates_[source];
        const auto arity = static_cast<Id>(term.args.size());
        auto& target = targets[i - 1];
        target = {term.symbol, arity, resolve(term.symbol, arity)};
        current = prepend(source, current, target);
    }
    // Applying a clause reuses the variable scratch space. Keep the query's handles.
    const auto bindings = variables_;
    bool found = false;
    solve(current, [&] {
        found = true;
        if (query.names.empty()) {
            output << "true";
        }
        bool first = true;
        Rows active;
        Rows cycles;
        for (const auto& [id, name] : query.names) {
            if (!first) {
                output << ", ";
            }
            cycles.clear();
            output << name << " = " << render(bindings[id], active, cycles);
            first = false;
        }
        output << '\n';
    });
    if (!found) {
        output << "false\n";
    }
}
}
