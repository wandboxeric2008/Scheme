#include "Evaluator.h"
#include "Analyzer.h"
#include "DatumUtil.h"
#include "Exception.h"

#include <cstdint>
#include <iostream>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Evaluator {
    namespace {
        // ------------------------------------------------------------ numbers --

        struct Fraction {
            long long numerator = 0;
            long long denominator = 1;
        };

        Fraction normalize(__int128 numerator, __int128 denominator, const char* who)
        {
            if (denominator == 0)
                throw SchemeException::Evaluator_Error(std::string(who) + ": division by zero");
            if (denominator < 0) {
                numerator = -numerator;
                denominator = -denominator;
            }
            __int128 a = numerator < 0 ? -numerator : numerator;
            __int128 b = denominator;
            while (b != 0) {
                const __int128 remainder = a % b;
                a = b;
                b = remainder;
            }
            if (a != 0) {
                numerator /= a;
                denominator /= a;
            }
            if (numerator < INT32_MIN || numerator > INT32_MAX ||
                denominator < 0 || denominator > INT32_MAX)
                throw SchemeException::Evaluator_Error(
                    std::string(who) + ": numeric result is out of range");
            Fraction result;
            result.numerator = static_cast<long long>(numerator);
            result.denominator = static_cast<long long>(denominator);
            return result;
        }

        Fraction to_fraction(const Datum& value, const char* who)
        {
            if (value.getType() == Datum_Type::D_Integer)
                return Fraction{std::static_pointer_cast<IntegerDatum>(value.base)->value, 1};
            if (value.getType() == Datum_Type::D_Rational) {
                const auto fraction =
                    std::static_pointer_cast<RationalNumberDatum>(value.base)->value;
                return normalize(fraction.first, fraction.second, who);
            }
            throw SchemeException::Unexpected_Type(
                std::string(who) + ": expected a number");
        }

        Datum from_fraction(const Fraction& value)
        {
            if (value.denominator == 1)
                return make_integer(static_cast<int>(value.numerator));
            return Datum(new RationalNumberDatum(
                std::make_pair(static_cast<int>(value.numerator),
                               static_cast<int>(value.denominator))));
        }

        Fraction add(const Fraction& a, const Fraction& b)
        {
            return normalize(static_cast<__int128>(a.numerator) * b.denominator +
                                 static_cast<__int128>(b.numerator) * a.denominator,
                             static_cast<__int128>(a.denominator) * b.denominator, "+");
        }

        Fraction subtract(const Fraction& a, const Fraction& b)
        {
            return normalize(static_cast<__int128>(a.numerator) * b.denominator -
                                 static_cast<__int128>(b.numerator) * a.denominator,
                             static_cast<__int128>(a.denominator) * b.denominator, "-");
        }

        Fraction multiply(const Fraction& a, const Fraction& b)
        {
            return normalize(static_cast<__int128>(a.numerator) * b.numerator,
                             static_cast<__int128>(a.denominator) * b.denominator, "*");
        }

        Fraction divide(const Fraction& a, const Fraction& b)
        {
            if (b.numerator == 0)
                throw SchemeException::Evaluator_Error("/: division by zero");
            return normalize(static_cast<__int128>(a.numerator) * b.denominator,
                             static_cast<__int128>(a.denominator) * b.numerator, "/");
        }

        int compare(const Fraction& a, const Fraction& b)
        {
            const __int128 left = static_cast<__int128>(a.numerator) * b.denominator;
            const __int128 right = static_cast<__int128>(b.numerator) * a.denominator;
            if (left < right) return -1;
            if (left > right) return 1;
            return 0;
        }

        // -------------------------------------------------------------- arity --

        void expect(const std::vector<Datum>& arguments, std::size_t count, const char* who)
        {
            if (arguments.size() != count)
                throw SchemeException::Evaluator_Error(
                    std::string(who) + ": expected " + std::to_string(count) +
                    " argument(s), got " + std::to_string(arguments.size()));
        }

        void expect_at_least(const std::vector<Datum>& arguments, std::size_t count,
                             const char* who)
        {
            if (arguments.size() < count)
                throw SchemeException::Evaluator_Error(
                    std::string(who) + ": expected at least " + std::to_string(count) +
                    " argument(s), got " + std::to_string(arguments.size()));
        }

        // --------------------------------------------------------- procedures --

        EvalResult invoke(const Datum& procedure, const std::vector<Datum>& arguments,
                          Env& environment)
        {
            const Datum_Type type = procedure.getType();
            if (type != Datum_Type::D_Primitive && type != Datum_Type::D_Closure)
                throw SchemeException::Unexpected_Type(
                    "attempt to call a value that is not a procedure");
            const auto callable = std::static_pointer_cast<ProcedureDatum>(procedure.base);
            return callable->apply(arguments, environment);
        }
    }

    EvalResult::EvalResult(Datum value) : result(std::move(value)) {}
    EvalResult::EvalResult(TailCall call) : result(std::move(call)) {}
    EvalResult EvalResult::tail_call(Datum procedure, std::vector<Datum> arguments,
                                     std::shared_ptr<Env> environment)
    {
        return TailCall{std::move(procedure), std::move(arguments), std::move(environment)};
    }

    ProcedureDatum::ProcedureDatum(Datum_Type type) : DatumBase(type) {}
    void ProcedureDatum::write(std::ostream& output) const { output << "#<procedure>"; }

    PrimitiveProcedure::PrimitiveProcedure(
        std::string name, std::function<Datum(const std::vector<Datum>&)> function)
        : ProcedureDatum(Datum_Type::D_Primitive), name(std::move(name)),
          function(std::move(function)) {}

    EvalResult PrimitiveProcedure::apply(const std::vector<Datum>& arguments, Env&) const
    {
        return EvalResult(function(arguments));
    }

    ClosureProcedure::ClosureProcedure(std::vector<std::string> parameters,
                                       std::optional<std::string> rest_parameter,
                                       std::vector<ASTNode> body,
                                       std::shared_ptr<Env> captured_environment)
        : ProcedureDatum(Datum_Type::D_Closure), parameters(std::move(parameters)),
          rest_parameter(std::move(rest_parameter)), body(std::move(body)),
          captured_environment(std::move(captured_environment)) {}

    EvalResult ClosureProcedure::apply(const std::vector<Datum>& arguments, Env&) const
    {
        if (body.empty())
            throw SchemeException::Evaluator_Error("procedure has an empty body");
        if (arguments.size() < parameters.size() ||
            (!rest_parameter && arguments.size() != parameters.size()))
            throw SchemeException::Evaluator_Error(
                "wrong number of arguments: expected " +
                std::to_string(parameters.size()) +
                (rest_parameter ? " or more" : "") + ", got " +
                std::to_string(arguments.size()));

        // A call frame holds the parameters and points at the definition environment,
        // which is exactly the layout CompileEnv::resolve assumed.
        auto frame = std::make_shared<Env>(captured_environment);
        frame->values.reserve(parameters.size() + (rest_parameter ? 1 : 0));
        for (std::size_t i = 0; i < parameters.size(); ++i)
            frame->add(arguments[i]);
        if (rest_parameter) {
            std::vector<Datum> rest(
                arguments.begin() + static_cast<std::ptrdiff_t>(parameters.size()),
                arguments.end());
            frame->add(make_list(rest));
        }

        for (std::size_t i = 0; i + 1 < body.size(); ++i)
            evaluate(*body[i].get(), *frame, false);
        return body.back()->eval(*frame, true);
    }

    Datum evaluate(const ASTNodeBase& node, Env& environment, bool tail_position)
    {
        EvalResult result = node.eval(environment, tail_position);
        // Trampoline: a tail call never grows the C++ stack.
        while (auto* call = std::get_if<TailCall>(&result.result)) {
            result = invoke(call->procedure, call->arguments, *call->environment);
        }
        return std::get<Datum>(result.result);
    }

    Datum apply(const Datum& procedure, const std::vector<Datum>& arguments, Env& environment)
    {
        EvalResult result = invoke(procedure, arguments, environment);
        while (auto* call = std::get_if<TailCall>(&result.result)) {
            result = invoke(call->procedure, call->arguments, *call->environment);
        }
        return std::get<Datum>(result.result);
    }

    std::shared_ptr<Env> make_global_environment(CompileEnv& compile_environment)
    {
        auto environment = std::make_shared<Env>();
        const auto install = [&](const std::string& name,
                                 std::function<Datum(const std::vector<Datum>&)> function) {
            compile_environment.add(name);
            environment->add(Datum(new PrimitiveProcedure(name, std::move(function))));
        };

        install("+", [](const std::vector<Datum>& arguments) -> Datum {
            Fraction total{0, 1};
            for (const auto& argument : arguments)
                total = add(total, to_fraction(argument, "+"));
            return from_fraction(total);
        });

        install("-", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, "-");
            Fraction total = to_fraction(arguments[0], "-");
            if (arguments.size() == 1)
                return from_fraction(normalize(-total.numerator, total.denominator, "-"));
            for (std::size_t i = 1; i < arguments.size(); ++i)
                total = subtract(total, to_fraction(arguments[i], "-"));
            return from_fraction(total);
        });

        install("*", [](const std::vector<Datum>& arguments) -> Datum {
            Fraction total{1, 1};
            for (const auto& argument : arguments)
                total = multiply(total, to_fraction(argument, "*"));
            return from_fraction(total);
        });

        install("/", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, "/");
            Fraction total = to_fraction(arguments[0], "/");
            if (arguments.size() == 1)
                return from_fraction(divide(Fraction{1, 1}, total));
            for (std::size_t i = 1; i < arguments.size(); ++i)
                total = divide(total, to_fraction(arguments[i], "/"));
            return from_fraction(total);
        });

        install("=", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, "=");
            for (std::size_t i = 1; i < arguments.size(); ++i)
                if (compare(to_fraction(arguments[i - 1], "="),
                            to_fraction(arguments[i], "=")) != 0)
                    return make_boolean(false);
            return make_boolean(true);
        });

        install("<", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, "<");
            for (std::size_t i = 1; i < arguments.size(); ++i)
                if (compare(to_fraction(arguments[i - 1], "<"),
                            to_fraction(arguments[i], "<")) >= 0)
                    return make_boolean(false);
            return make_boolean(true);
        });

        install(">", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, ">");
            for (std::size_t i = 1; i < arguments.size(); ++i)
                if (compare(to_fraction(arguments[i - 1], ">"),
                            to_fraction(arguments[i], ">")) <= 0)
                    return make_boolean(false);
            return make_boolean(true);
        });

        install("<=", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, "<=");
            for (std::size_t i = 1; i < arguments.size(); ++i)
                if (compare(to_fraction(arguments[i - 1], "<="),
                            to_fraction(arguments[i], "<=")) > 0)
                    return make_boolean(false);
            return make_boolean(true);
        });

        install(">=", [](const std::vector<Datum>& arguments) -> Datum {
            expect_at_least(arguments, 1, ">=");
            for (std::size_t i = 1; i < arguments.size(); ++i)
                if (compare(to_fraction(arguments[i - 1], ">="),
                            to_fraction(arguments[i], ">=")) < 0)
                    return make_boolean(false);
            return make_boolean(true);
        });

        install("cons", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 2, "cons");
            return make_pair(arguments[0], arguments[1]);
        });

        install("car", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "car");
            if (!is_pair(arguments[0]))
                throw SchemeException::Unexpected_Type("car: expected a pair");
            return car_of(arguments[0]);
        });

        install("cdr", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "cdr");
            if (!is_pair(arguments[0]))
                throw SchemeException::Unexpected_Type("cdr: expected a pair");
            return cdr_of(arguments[0]);
        });

        install("list", [](const std::vector<Datum>& arguments) -> Datum {
            return make_list(arguments);
        });

        install("pair?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "pair?");
            return make_boolean(is_pair(arguments[0]));
        });

        install("null?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "null?");
            return make_boolean(is_nil(arguments[0]));
        });

        install("list?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "list?");
            Datum current = arguments[0];
            while (is_pair(current)) current = cdr_of(current);
            return make_boolean(is_nil(current));
        });

        install("not", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "not");
            return make_boolean(!is_true(arguments[0]));
        });

        install("boolean?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "boolean?");
            return make_boolean(arguments[0].getType() == Datum_Type::D_Boolean);
        });

        install("number?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "number?");
            return make_boolean(is_number(arguments[0]));
        });

        install("symbol?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "symbol?");
            return make_boolean(arguments[0].getType() == Datum_Type::D_Symbol);
        });

        install("eq?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 2, "eq?");
            const Datum& a = arguments[0];
            const Datum& b = arguments[1];
            if (a.base.get() == b.base.get()) return make_boolean(true);
            if (a.getType() == Datum_Type::D_Integer && b.getType() == Datum_Type::D_Integer)
                return make_boolean(
                    std::static_pointer_cast<IntegerDatum>(a.base)->value ==
                    std::static_pointer_cast<IntegerDatum>(b.base)->value);
            if (a.getType() == Datum_Type::D_Boolean && b.getType() == Datum_Type::D_Boolean)
                return make_boolean(
                    std::static_pointer_cast<BooleanDatum>(a.base)->value ==
                    std::static_pointer_cast<BooleanDatum>(b.base)->value);
            if (a.getType() == Datum_Type::D_Symbol && b.getType() == Datum_Type::D_Symbol)
                return make_boolean(symbol_text(a) == symbol_text(b));
            return make_boolean(false);
        });

        install("equal?", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 2, "equal?");
            return make_boolean(datum_equal(arguments[0], arguments[1]));
        });

        install("write", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 1, "write");
            arguments[0].base->write(std::cout);
            return make_void();
        });

        install("newline", [](const std::vector<Datum>& arguments) -> Datum {
            expect(arguments, 0, "newline");
            std::cout << '\n';
            return make_void();
        });

        return environment;
    }
}
