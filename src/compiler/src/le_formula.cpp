/**
 * @file le_formula.cpp
 * @brief Parser for the arithmetic formulas of variables and element properties.
 *
 *   expr   := term (('+' | '-') term)*
 *   term   := factor (('*' | '/') factor)*
 *   factor := ('-' | '+') factor | number | '(' expr ')' | NAME | '%' NAME '%' | NAME '(' expr (',' expr)? ')'
 */

#include "le_formula.h"

#include <cctype>
#include <cmath>
#include <locale>
#include <sstream>

namespace LogicElements {

namespace {

class FormulaParser {
public:
    FormulaParser(const std::string& text, const FormulaLookup& lookup, std::string& error)
        : m_text(text), m_lookup(lookup), m_error(error) {}

    double parse()
    {
        double v = expr();
        skip();
        if (m_pos < m_text.size()) fail("unexpected '" + m_text.substr(m_pos) + "' in the formula '" + m_text + "'");
        if (m_error.empty() && !std::isfinite(v)) fail("the result of '" + m_text + "' isn't a number");
        return m_error.empty() ? v : 0.0;
    }

private:
    const std::string& m_text;
    const FormulaLookup& m_lookup;
    std::string& m_error;
    size_t m_pos = 0;

    void fail(const std::string& message) { if (m_error.empty()) m_error = message; }
    void skip() { while (m_pos < m_text.size() && std::isspace((unsigned char)m_text[m_pos])) m_pos++; }
    bool take(char c)
    {
        skip();
        if (m_pos >= m_text.size() || m_text[m_pos] != c) return false;
        m_pos++;
        return true;
    }

    double expr()
    {
        double v = term();
        while (m_error.empty()) {
            if (take('+')) v += term();
            else if (take('-')) v -= term();
            else break;
        }
        return v;
    }

    double term()
    {
        double v = factor();
        while (m_error.empty()) {
            if (take('*')) v *= factor();
            else if (take('/')) {
                double d = factor();
                if (d == 0.0) fail("division by zero in '" + m_text + "'");
                else v /= d;
            } else break;
        }
        return v;
    }

    double factor()
    {
        if (!m_error.empty()) return 0.0;
        if (take('-')) return -factor();
        if (take('+')) return factor();
        if (take('(')) {
            double v = expr();
            close();
            return v;
        }
        skip();
        if (m_pos >= m_text.size()) { fail("the formula '" + m_text + "' is incomplete"); return 0.0; }
        const char c = m_text[m_pos];
        if (c == '%') {
            size_t end = m_text.find('%', m_pos + 1);
            if (end == std::string::npos) { fail("missing '%' in '" + m_text + "'"); return 0.0; }
            std::string name = m_text.substr(m_pos + 1, end - m_pos - 1);
            m_pos = end + 1;
            return m_lookup(name, m_error);
        }
        if (std::isdigit((unsigned char)c) || c == '.') return number();
        if (std::isalpha((unsigned char)c) || c == '_') return name();
        fail("unexpected '" + m_text.substr(m_pos) + "' in the formula '" + m_text + "'");
        return 0.0;
    }

    void close() { if (!take(')')) fail("missing ')' in '" + m_text + "'"); }

    double number()
    {
        const size_t start = m_pos;
        auto digits = [&] { while (m_pos < m_text.size() && std::isdigit((unsigned char)m_text[m_pos])) m_pos++; };
        if (m_text[m_pos] == '0' && m_pos + 2 < m_text.size() && (m_text[m_pos + 1] == 'x' || m_text[m_pos + 1] == 'X') &&
            std::isxdigit((unsigned char)m_text[m_pos + 2])) {
            double v = 0.0;
            for (m_pos += 2; m_pos < m_text.size() && std::isxdigit((unsigned char)m_text[m_pos]); m_pos++) {
                const char h = (char)std::tolower((unsigned char)m_text[m_pos]);
                v = v * 16.0 + (h <= '9' ? h - '0' : h - 'a' + 10);
            }
            return v;
        }
        digits();
        if (m_pos < m_text.size() && m_text[m_pos] == '.') { m_pos++; digits(); }
        if (m_pos < m_text.size() && (m_text[m_pos] == 'e' || m_text[m_pos] == 'E')) {
            size_t p = m_pos + 1;
            if (p < m_text.size() && (m_text[p] == '+' || m_text[p] == '-')) p++;
            if (p < m_text.size() && std::isdigit((unsigned char)m_text[p])) { m_pos = p; digits(); }
        }
        std::istringstream in(m_text.substr(start, m_pos - start));
        in.imbue(std::locale::classic());
        double v = 0.0;
        if (!(in >> v)) fail("'" + m_text.substr(start, m_pos - start) + "' isn't a number");
        return v;
    }

    double name()
    {
        const size_t start = m_pos;
        while (m_pos < m_text.size() && (std::isalnum((unsigned char)m_text[m_pos]) || m_text[m_pos] == '_' || m_text[m_pos] == '.')) m_pos++;
        const std::string id = m_text.substr(start, m_pos - start);
        if (!take('(')) {
            if (id == "true" || id == "True") return 1.0;
            if (id == "false" || id == "False") return 0.0;
            return m_lookup(id, m_error);
        }
        const double a = expr();
        const bool two = take(',');
        const double b = two ? expr() : 0.0;
        close();
        return m_error.empty() ? call(id, a, b, two) : 0.0;
    }

    double call(const std::string& id, double a, double b, bool two)
    {
        std::string fn;
        for (char c : id) fn += (char)std::tolower((unsigned char)c);

        static const struct { const char* name; double (*f)(double); } ONE[] = {
            {"sin", [](double x) { return std::sin(x); }},     {"cos", [](double x) { return std::cos(x); }},
            {"tan", [](double x) { return std::tan(x); }},     {"asin", [](double x) { return std::asin(x); }},
            {"acos", [](double x) { return std::acos(x); }},   {"atan", [](double x) { return std::atan(x); }},
            {"sqrt", [](double x) { return std::sqrt(x); }},   {"cbrt", [](double x) { return std::cbrt(x); }},
            {"exp", [](double x) { return std::exp(x); }},     {"ln", [](double x) { return std::log(x); }},
            {"log", [](double x) { return std::log(x); }},     {"log10", [](double x) { return std::log10(x); }},
            {"log2", [](double x) { return std::log2(x); }},   {"abs", [](double x) { return std::fabs(x); }},
            {"floor", [](double x) { return std::floor(x); }}, {"ceil", [](double x) { return std::ceil(x); }},
            {"round", [](double x) { return std::round(x); }}};
        static const struct { const char* name; double (*f)(double, double); } TWO[] = {
            {"atan", [](double x, double y) { return std::atan2(x, y); }}, {"atan2", [](double x, double y) { return std::atan2(x, y); }},
            {"pow", [](double x, double y) { return std::pow(x, y); }},    {"min", [](double x, double y) { return std::fmin(x, y); }},
            {"max", [](double x, double y) { return std::fmax(x, y); }},   {"fmod", [](double x, double y) { return std::fmod(x, y); }}};

        bool known = false;
        for (const auto& f : ONE) if (fn == f.name) { known = true; if (!two) return f.f(a); }
        for (const auto& f : TWO) if (fn == f.name) { known = true; if (two) return f.f(a, b); }
        fail(known ? "'" + id + "' needs " + (two ? "one argument" : "two arguments") : "unknown function '" + id + "'");
        return 0.0;
    }
};

} // namespace

double evaluate_formula(const std::string& text, const FormulaLookup& lookup, std::string& error)
{
    return FormulaParser(text, lookup, error).parse();
}

} // namespace LogicElements
