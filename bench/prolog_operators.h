#pragma once

#include <array>
#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prolog {
enum class Fixity { fx, fy, xf, yf, xfx, xfy, yfx };
enum class DoubleQuotes { codes, chars, atom };
enum class Unknown { error, fail, warning };
inline constexpr std::array double_quotes_names{"codes", "chars", "atom"};
inline constexpr std::array unknown_names{"error", "fail", "warning"};

struct Operator {
    int priority = 0;
    Fixity fixity = Fixity::fx;
    bool prefix() const { return fixity == Fixity::fx || fixity == Fixity::fy; }
    bool postfix() const { return fixity == Fixity::xf || fixity == Fixity::yf; }
    bool left_associative() const { return fixity == Fixity::yf || fixity == Fixity::yfx; }
    bool right_associative() const { return fixity == Fixity::fy || fixity == Fixity::xfy; }
};

struct OperatorSpec {
    std::string name;
    int priority;
    Fixity fixity;
    bool operator==(const OperatorSpec&) const = default;
};

inline void publish_operator(std::vector<OperatorSpec>& operators, const OperatorSpec& definition) {
    const Operator form{definition.priority, definition.fixity};
    const auto existing = std::find_if(operators.begin(), operators.end(), [&](const auto& entry) {
        const Operator candidate{entry.priority, entry.fixity};
        return entry.name == definition.name && candidate.prefix() == form.prefix() && candidate.postfix() == form.postfix();
    });
    if (existing == operators.end()) operators.push_back(definition);
    else *existing = definition;
}

inline constexpr std::array fixity_names{"fx", "fy", "xf", "yf", "xfx", "xfy", "yfx"};

class OperatorTable {
public:
    using Forms = std::array<Operator, 3>;

    OperatorTable() {
        using enum Fixity;
        const auto group = [&](int priority, Fixity fixity, std::initializer_list<std::string_view> names) {
            for (const auto name : names) set(name, priority, fixity);
        };
        group(1200, xfx, {":-", "-->"});
        group(1200, fx, {":-", "?-"});
        group(1150, fx, {"dynamic"});
        group(1100, xfy, {";"});
        group(1050, xfy, {"->"});
        group(1000, xfy, {","});
        group(900, fy, {"\\+"});
        group(700, xfx, {"=", "\\=", "==", "\\==", "@<", "@=<", "@>", "@>=", "=..", "is",
                          "<", "=<", ">", ">=", "=:=", "=\\="});
        group(600, xfy, {":"});
        group(500, yfx, {"+", "-", "/\\", "\\/", "xor"});
        group(400, yfx, {"*", "/", "//", "div", "mod", "rem", "<<", ">>"});
        group(200, xfy, {"^"});
        group(200, xfx, {"**"});
        group(200, fy, {"+", "-", "\\"});
    }

    const Forms* find(const std::string& name) const {
        const auto it = operators_.find(name);
        return it == operators_.end() ? nullptr : &it->second;
    }

    bool conflicts(const std::string& name, int priority, Fixity fixity) const {
        const auto* forms = find(name);
        const Operator value{priority, fixity};
        if (!forms || priority == 0 || value.prefix()) return false;
        return (*forms)[value.postfix() ? 2 : 1].priority != 0;
    }

    void set(std::string_view name, int priority, Fixity fixity) {
        const Operator value{priority, fixity};
        auto& forms = operators_[std::string(name)];
        forms[value.prefix() ? 0 : value.postfix() ? 1 : 2] = value;
    }

    const auto& entries() const { return operators_; }

private:
    std::unordered_map<std::string, Forms> operators_;
};

inline bool reserved_operator(std::string_view name) {
    return name == "," || name == "[]" || name == "{}";
}

inline bool invalid_bar_operator(const OperatorSpec& spec) {
    if (spec.name != "|" || spec.priority == 0) return false;
    const Operator form{spec.priority, spec.fixity};
    return form.prefix() || form.postfix() || spec.priority <= 1000;
}
}
