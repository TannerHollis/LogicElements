/**
 * @file le_formula.h
 * @brief Evaluates the arithmetic formulas of variables and element properties.
 */

#ifndef LE_FORMULA_H
#define LE_FORMULA_H

#include <functional>
#include <string>

namespace LogicElements {

/** @brief Returns the value of a variable. Sets @p error if there is no such variable. */
using FormulaLookup = std::function<double(const std::string& name, std::string& error)>;

/**
 * @brief Evaluates a formula such as `"%TRIP_S% * 1000"`, `"max(a, 2) / 3"`, or `"1e-3"`.
 *
 * Variables are written with or without percent signs. The formula has to be correct to its last
 * character: an unknown function, a missing bracket, a division by zero, or text behind the
 * formula is an error.
 *
 * @param[in] text Formula to evaluate.
 * @param[in] lookup Called for each variable.
 * @param[in,out] error Receives the first problem. An error that is already set stays.
 * @return The value, or 0 after an error.
 */
double evaluate_formula(const std::string& text, const FormulaLookup& lookup, std::string& error);

} // namespace LogicElements

#endif /* LE_FORMULA_H */
