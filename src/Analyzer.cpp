#include "Analyzer.h"
#include "DatumUtil.h"
#include "Exception.h"

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AST {
    ASTNode::ASTNode(ASTNodeBase* value) : root(value) {}
    ASTNode::ASTNode(std::shared_ptr<ASTNodeBase> value) : root(std::move(value)) {}
    ASTNodeBase* ASTNode::operator->() const { return root.get(); }
    ASTNodeBase& ASTNode::operator*() const { return *root; }
    ASTNodeBase* ASTNode::get() const { return root.get(); }
}

namespace {
    using namespace Datum_Utility;
    using namespace Frame;
    using namespace Evaluator;

    [[noreturn]] void bad(const std::string& message)
    {
        throw SchemeException::Incorrect_Form(message);
    }

    std::vector<Datum> require_list(const Datum& datum, const char* form)
    {
        std::vector<Datum> items;
        if (!list_to_vector(datum, items))
            bad(std::string(form) + ": expected a proper list");
        return items;
    }

    // ---------------------------------------------------------------- nodes --

    class LiteralNode : public AST::ASTNodeBase {
        Datum value_;
    public:
        explicit LiteralNode(Datum value) : value_(std::move(value)) {}
        EvalResult eval(Env&, bool) const override { return EvalResult(value_); }
    };

    class VariableNode : public AST::ASTNodeBase {
        std::string name_;
        int depth_;
        int index_;
    public:
        VariableNode(std::string name, int depth, int index)
            : name_(std::move(name)), depth_(depth), index_(index) {}
        EvalResult eval(Env& environment, bool) const override
        {
            try {
                return EvalResult(environment.get(depth_, index_));
            } catch (const std::exception&) {
                throw SchemeException::Evaluator_Error("unbound variable: " + name_);
            }
        }
    };

    class IfNode : public AST::ASTNodeBase {
        AST::ASTNode test_;
        AST::ASTNode consequent_;
        std::optional<AST::ASTNode> alternative_;
    public:
        IfNode(AST::ASTNode test, AST::ASTNode consequent,
               std::optional<AST::ASTNode> alternative)
            : test_(std::move(test)), consequent_(std::move(consequent)),
              alternative_(std::move(alternative)) {}
        EvalResult eval(Env& environment, bool tail_position) const override
        {
            const Datum test = evaluate(*test_.get(), environment, false);
            if (is_true(test))
                return consequent_->eval(environment, tail_position);
            if (alternative_)
                return (*alternative_)->eval(environment, tail_position);
            return EvalResult(make_void());
        }
    };

    class BeginNode : public AST::ASTNodeBase {
        std::vector<AST::ASTNode> body_;
    public:
        explicit BeginNode(std::vector<AST::ASTNode> body) : body_(std::move(body)) {}
        EvalResult eval(Env& environment, bool tail_position) const override
        {
            for (std::size_t i = 0; i + 1 < body_.size(); ++i)
                evaluate(*body_[i].get(), environment, false);
            return body_.back()->eval(environment, tail_position);
        }
    };

    class DefineNode : public AST::ASTNodeBase {
        std::string name_;
        int index_;
        AST::ASTNode value_;
    public:
        DefineNode(std::string name, int index, AST::ASTNode value)
            : name_(std::move(name)), index_(index), value_(std::move(value)) {}
        EvalResult eval(Env& environment, bool) const override
        {
            // The slot must be appended exactly where CompileEnv reserved it, otherwise
            // every later top-level name would read the wrong slot.
            if (static_cast<int>(environment.size()) != index_)
                throw SchemeException::Evaluator_Error(
                    "global environment is out of sync while defining " + name_);
            environment.add(make_void());
            const Datum value = evaluate(*value_.get(), environment, false);
            environment.set(0, index_, value);
            return EvalResult(make_void());
        }
    };

    class SetNode : public AST::ASTNodeBase {
        std::string name_;
        int depth_;
        int index_;
        AST::ASTNode value_;
    public:
        SetNode(std::string name, int depth, int index, AST::ASTNode value)
            : name_(std::move(name)), depth_(depth), index_(index), value_(std::move(value)) {}
        EvalResult eval(Env& environment, bool) const override
        {
            const Datum value = evaluate(*value_.get(), environment, false);
            try {
                environment.set(depth_, index_, value);
            } catch (const std::exception&) {
                throw SchemeException::Evaluator_Error("set!: unbound variable " + name_);
            }
            return EvalResult(make_void());
        }
    };

    class LambdaNode : public AST::ASTNodeBase {
        std::vector<std::string> parameters_;
        std::optional<std::string> rest_;
        std::vector<AST::ASTNode> body_;
    public:
        LambdaNode(std::vector<std::string> parameters, std::optional<std::string> rest,
                   std::vector<AST::ASTNode> body)
            : parameters_(std::move(parameters)), rest_(std::move(rest)),
              body_(std::move(body)) {}
        EvalResult eval(Env& environment, bool) const override
        {
            return EvalResult(Datum(new ClosureProcedure(
                parameters_, rest_, body_, environment.shared_from_this())));
        }
    };

    class ApplyNode : public AST::ASTNodeBase {
        AST::ASTNode procedure_;
        std::vector<AST::ASTNode> arguments_;
    public:
        ApplyNode(AST::ASTNode procedure, std::vector<AST::ASTNode> arguments)
            : procedure_(std::move(procedure)), arguments_(std::move(arguments)) {}
        EvalResult eval(Env& environment, bool tail_position) const override
        {
            const Datum procedure = evaluate(*procedure_.get(), environment, false);
            std::vector<Datum> arguments;
            arguments.reserve(arguments_.size());
            for (const auto& argument : arguments_) {
                arguments.push_back(evaluate(*argument.get(), environment, false));
            }
            if (tail_position)
                return EvalResult::tail_call(procedure, std::move(arguments),
                                             environment.shared_from_this());
            return EvalResult(Evaluator::apply(procedure, arguments, environment));
        }
    };
}

namespace Analyzer {
    namespace {
        bool global_has(const Frame::CompileEnv& environment, const std::string& name)
        {
            const Frame::CompileEnv* root = &environment;
            while (root->parent) root = root->parent;
            return std::find(root->local_vars.begin(), root->local_vars.end(), name) !=
                   root->local_vars.end();
        }

        AST::ASTNode analyze_define(const std::vector<Datum>& items,
                                    Frame::CompileEnv& environment)
        {
            if (!environment.is_global())
                bad("define is only allowed at the top level");
            if (items.size() < 3)
                bad("define needs a name and a value");

            std::string name;
            Datum value_datum = make_nil();
            if (items[1].getType() == Datum_Type::D_Symbol) {
                if (items.size() != 3)
                    bad("(define name value) takes exactly two operands");
                name = symbol_text(items[1]);
                value_datum = items[2];
            } else if (items[1].getType() == Datum_Type::D_Pair) {
                const Datum target = items[1];
                if (car_of(target).getType() != Datum_Type::D_Symbol)
                    bad("define: the procedure name must be a symbol");
                name = symbol_text(car_of(target));
                std::vector<Datum> lambda_items;
                lambda_items.push_back(make_symbol("lambda"));
                lambda_items.push_back(cdr_of(target));
                for (std::size_t i = 2; i < items.size(); ++i)
                    lambda_items.push_back(items[i]);
                value_datum = make_list(lambda_items);
            } else {
                bad("define: invalid definition target");
            }

            if (global_has(environment, name))
                throw SchemeException::Double_Definition("duplicate definition: " + name);

            // Reserve the name first so the initializer can refer to the procedure itself.
            const std::pair<int, int> slot = environment.add(name);
            try {
                AST::ASTNode value = analyze(value_datum, environment);
                return AST::ASTNode(new DefineNode(name, slot.second, std::move(value)));
            } catch (...) {
                environment.remove_last();
                throw;
            }
        }

        AST::ASTNode analyze_lambda(const std::vector<Datum>& items,
                                    Frame::CompileEnv& environment)
        {
            if (items.size() < 3)
                bad("lambda needs a parameter list and at least one body expression");

            const Datum formals = items[1];
            std::vector<std::string> parameters;
            std::optional<std::string> rest;
            std::unordered_set<std::string> seen;

            if (formals.getType() == Datum_Type::D_Symbol) {
                rest = symbol_text(formals);
            } else if (formals.getType() == Datum_Type::D_Pair ||
                       formals.getType() == Datum_Type::D_NIL) {
                Datum current = formals;
                while (current.getType() == Datum_Type::D_Pair) {
                    const Datum parameter = car_of(current);
                    if (parameter.getType() != Datum_Type::D_Symbol)
                        bad("lambda: a parameter must be a symbol");
                    const std::string name = symbol_text(parameter);
                    if (!seen.insert(name).second)
                        bad("lambda: duplicate parameter " + name);
                    parameters.push_back(name);
                    current = cdr_of(current);
                }
                if (current.getType() == Datum_Type::D_Symbol) {
                    const std::string name = symbol_text(current);
                    if (!seen.insert(name).second)
                        bad("lambda: duplicate rest parameter " + name);
                    rest = name;
                } else if (!is_nil(current)) {
                    bad("lambda: malformed parameter list");
                }
            } else {
                bad("lambda: malformed parameter list");
            }

            Frame::CompileEnv child(&environment, {});
            for (const auto& parameter : parameters) child.add(parameter);
            if (rest) child.add(*rest);

            std::vector<AST::ASTNode> body;
            body.reserve(items.size() - 2);
            for (std::size_t i = 2; i < items.size(); ++i)
                body.push_back(analyze(items[i], child));
            return AST::ASTNode(new LambdaNode(std::move(parameters), std::move(rest),
                                               std::move(body)));
        }

        AST::ASTNode analyze_atom(const Datum& datum, Frame::CompileEnv& environment)
        {
            switch (datum.getType()) {
                case Datum_Type::D_Boolean:
                case Datum_Type::D_Integer:
                case Datum_Type::D_Rational:
                case Datum_Type::D_Character:
                case Datum_Type::D_String:
                case Datum_Type::D_NIL:
                    return AST::ASTNode(new LiteralNode(datum));
                case Datum_Type::D_Symbol: {
                    const std::string& name = symbol_text(datum);
                    const std::pair<int, int> address = environment.resolve(name);
                    if (address.first < 0)
                        bad("unbound variable: " + name);
                    return AST::ASTNode(new VariableNode(name, address.first, address.second));
                }
                default:
                    bad("this datum cannot be used as an expression");
            }
        }
    }

    AST::ASTNode analyze(const Datum_Utility::Datum& datum, Frame::CompileEnv& environment)
    {
        if (datum.getType() != Datum_Type::D_Pair)
            return analyze_atom(datum, environment);

        const Datum head = car_of(datum);
        if (head.getType() == Datum_Type::D_Symbol) {
            const std::string& keyword = symbol_text(head);

            if (keyword == "quote") {
                const std::vector<Datum> items = require_list(datum, "quote");
                if (items.size() != 2)
                    bad("quote takes exactly one datum");
                return AST::ASTNode(new LiteralNode(items[1]));
            }
            if (keyword == "if") {
                const std::vector<Datum> items = require_list(datum, "if");
                if (items.size() != 3 && items.size() != 4)
                    bad("if takes a test, a consequent and an optional alternative");
                AST::ASTNode test = analyze(items[1], environment);
                AST::ASTNode consequent = analyze(items[2], environment);
                std::optional<AST::ASTNode> alternative;
                if (items.size() == 4)
                    alternative = analyze(items[3], environment);
                return AST::ASTNode(new IfNode(std::move(test), std::move(consequent),
                                               std::move(alternative)));
            }
            if (keyword == "begin") {
                const std::vector<Datum> items = require_list(datum, "begin");
                if (items.size() < 2)
                    bad("begin needs at least one expression");
                std::vector<AST::ASTNode> body;
                body.reserve(items.size() - 1);
                for (std::size_t i = 1; i < items.size(); ++i)
                    body.push_back(analyze(items[i], environment));
                return AST::ASTNode(new BeginNode(std::move(body)));
            }
            if (keyword == "define")
                return analyze_define(require_list(datum, "define"), environment);
            if (keyword == "set!") {
                const std::vector<Datum> items = require_list(datum, "set!");
                if (items.size() != 3)
                    bad("set! takes a variable and a value");
                if (items[1].getType() != Datum_Type::D_Symbol)
                    bad("set!: the target must be a variable");
                const std::string name = symbol_text(items[1]);
                const std::pair<int, int> address = environment.resolve(name);
                if (address.first < 0)
                    bad("set!: unbound variable " + name);
                return AST::ASTNode(new SetNode(name, address.first, address.second,
                                                analyze(items[2], environment)));
            }
            if (keyword == "lambda")
                return analyze_lambda(require_list(datum, "lambda"), environment);
        }

        // Everything else is a procedure call: ((if #t + -) 3 4) is legal.
        const std::vector<Datum> items = require_list(datum, "application");
        AST::ASTNode procedure = analyze(items[0], environment);
        std::vector<AST::ASTNode> arguments;
        arguments.reserve(items.size() - 1);
        for (std::size_t i = 1; i < items.size(); ++i)
            arguments.push_back(analyze(items[i], environment));
        return AST::ASTNode(new ApplyNode(std::move(procedure), std::move(arguments)));
    }
}
