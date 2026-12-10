// Bonus choice: A — proper tail recursion.
// Tail calls are returned as EvalResult::TailCall and consumed by the trampoline in
// Evaluator::evaluate / Evaluator::apply, so tail recursion does not grow the C++ stack.
#include "Analyzer.h"
#include "DatumUtil.h"
#include "Evaluator.h"
#include "Expander.h"
#include "Reader.h"

#include <iostream>
#include <memory>
#include <string>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace {
    using namespace Datum_Utility;

    bool stdin_is_interactive()
    {
#if defined(__unix__) || defined(__APPLE__)
        return ::isatty(::fileno(stdin)) != 0;
#else
        return false;
#endif
    }

    void report(const std::exception& error)
    {
        std::cerr << "Error: " << error.what() << '\n';
    }
}

int main()
{
    // Bonus A (proper tail recursion) is implemented by the Evaluator trampoline.
    Frame::CompileEnv compile_environment;
    std::shared_ptr<Frame::Env> environment;
    try {
        environment = Evaluator::make_global_environment(compile_environment);
    } catch (const std::exception& error) {
        report(error);
        return 1;
    }

    Expander::Expander expander;
    Reader::CharStream input(std::cin);
    const bool interactive = stdin_is_interactive();

    while (true) {
        if (interactive) std::cout << "> " << std::flush;
        if (!Reader::skip_space_and_comments(input)) break;

        Datum datum = make_nil();
        try {
            datum = Reader::read_datum(input);
        } catch (const std::exception& error) {
            report(error);
            // One malformed datum must not end an interactive session: drop the rest
            // of the line and keep reading.
            int character = -1;
            while ((character = input.peek()) != -1 && character != '\n') input.get();
            if (character == '\n') input.get();
            continue;
        }

        try {
            const auto expanded = expander.expand_top_level(datum);
            if (!expanded) continue;              // define-syntax produces no value
            expander.register_aliases(compile_environment);

            const auto ast = Analyzer::analyze(*expanded, compile_environment);
            const Datum value = Evaluator::evaluate(*ast.get(), *environment, true);
            if (value.getType() != Datum_Type::D_Void) {
                value.base->write(std::cout);
                std::cout << '\n';
            }
        } catch (const std::exception& error) {
            report(error);
        }
    }
    return 0;
}
