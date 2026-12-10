#include "Expander.h"
#include "DatumUtil.h"
#include "Exception.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Expander {
    namespace {
        using namespace Datum_Utility;

        [[noreturn]] void bad(const std::string& message)
        {
            throw SchemeException::Expander_Error(message);
        }

        bool is_named(const Datum& datum, const std::string& name)
        {
            return datum.getType() == Datum_Type::D_Symbol && symbol_text(datum) == name;
        }

        bool is_ellipsis(const Datum& datum) { return is_named(datum, "..."); }

        /** A macro binding: one value, or one binding per repetition for ellipses. */
        struct Binding {
            Datum value = make_nil();
            std::vector<Binding> items;
            bool sequence = false;
        };

        using Bindings = std::map<std::string, Binding>;

        struct Rule {
            Datum pattern;
            Datum templ;
        };

        struct Macro {
            std::string name;
            std::vector<std::string> literals;
            std::vector<Rule> rules;
        };

        struct Sequence {
            std::vector<Datum> elements;
            Datum tail = make_nil();
            bool dotted = false;
        };

        Sequence split_sequence(const Datum& datum)
        {
            Sequence sequence;
            sequence.tail = make_nil();
            Datum current = datum;
            while (current.getType() == Datum_Type::D_Pair) {
                sequence.elements.push_back(car_of(current));
                current = cdr_of(current);
            }
            sequence.tail = current;
            sequence.dotted = current.getType() != Datum_Type::D_NIL;
            return sequence;
        }

        Datum rebuild(const std::vector<Datum>& elements, const Datum& tail)
        {
            return make_list_with_tail(elements, tail);
        }

        void collect_names(const Datum& pattern, const std::set<std::string>& variables,
                           std::set<std::string>& out)
        {
            if (pattern.getType() == Datum_Type::D_Symbol) {
                const std::string name = symbol_text(pattern);
                if (variables.count(name)) out.insert(name);
                return;
            }
            if (pattern.getType() == Datum_Type::D_Pair) {
                const Sequence sequence = split_sequence(pattern);
                for (const auto& element : sequence.elements) collect_names(element, variables, out);
                if (sequence.dotted) collect_names(sequence.tail, variables, out);
            }
        }

        // ------------------------------------------------------------- matching --

        bool matches(const Datum& pattern, const Datum& form, Bindings& bindings,
                     const std::set<std::string>& variables,
                     const std::set<std::string>& literals);

        bool matches_sequence(const Sequence& pattern, const Sequence& form, std::size_t index,
                              std::size_t position, Bindings& bindings,
                              const std::set<std::string>& variables,
                              const std::set<std::string>& literals)
        {
            if (index == pattern.elements.size()) {
                Datum rest = form.tail;
                for (std::size_t i = form.elements.size(); i > position; --i)
                    rest = make_pair(form.elements[i - 1], rest);
                if (pattern.dotted)
                    return matches(pattern.tail, rest, bindings, variables, literals);
                return is_nil(rest);
            }

            const bool repeated = index + 1 < pattern.elements.size() &&
                                  is_ellipsis(pattern.elements[index + 1]);

            if (!repeated) {
                if (position >= form.elements.size()) return false;
                if (!matches(pattern.elements[index], form.elements[position], bindings,
                             variables, literals))
                    return false;
                return matches_sequence(pattern, form, index + 1, position + 1, bindings,
                                        variables, literals);
            }

            // Greedy with backtracking: try the longest repetition first.
            const std::size_t maximum = form.elements.size() - position;
            for (std::size_t count = maximum + 1; count-- > 0;) {
                Bindings base = bindings;
                std::vector<Bindings> iterations;
                iterations.reserve(count);
                bool okay = true;
                for (std::size_t i = 0; i < count; ++i) {
                    Bindings one = base;
                    if (!matches(pattern.elements[index], form.elements[position + i], one,
                                 variables, literals)) {
                        okay = false;
                        break;
                    }
                    iterations.push_back(std::move(one));
                }
                if (!okay) continue;

                std::set<std::string> fresh;
                for (const auto& iteration : iterations)
                    for (const auto& entry : iteration)
                        if (!base.count(entry.first)) fresh.insert(entry.first);

                // Zero repetitions still need an (empty) binding for every variable of
                // the repeated sub-pattern, so the template can compute its length.
                std::set<std::string> repeated_variables;
                collect_names(pattern.elements[index], variables, repeated_variables);
                for (const auto& name : repeated_variables) {
                    if (base.count(name) || fresh.count(name)) continue;
                    Binding empty;
                    empty.sequence = true;
                    base[name] = std::move(empty);
                }

                for (const auto& name : fresh) {
                    Binding repeated_binding;
                    repeated_binding.sequence = true;
                    for (const auto& iteration : iterations) {
                        const auto found = iteration.find(name);
                        if (found == iteration.end()) continue;
                        repeated_binding.items.push_back(found->second);
                    }
                    base[name] = std::move(repeated_binding);
                }

                if (matches_sequence(pattern, form, index + 2, position + count, base, variables,
                                     literals)) {
                    bindings = std::move(base);
                    return true;
                }
            }
            return false;
        }

        bool matches(const Datum& pattern, const Datum& form, Bindings& bindings,
                     const std::set<std::string>& variables,
                     const std::set<std::string>& literals)
        {
            if (pattern.getType() == Datum_Type::D_Symbol) {
                const std::string name = symbol_text(pattern);
                if (name == "_") return true;
                if (literals.count(name) || !variables.count(name))
                    return is_named(form, name);
                const auto found = bindings.find(name);
                if (found != bindings.end()) {
                    if (found->second.sequence) return false;
                    return datum_equal(found->second.value, form);
                }
                Binding binding;
                binding.value = form;
                bindings[name] = std::move(binding);
                return true;
            }

            if (pattern.getType() == Datum_Type::D_Pair ||
                pattern.getType() == Datum_Type::D_NIL) {
                if (form.getType() != Datum_Type::D_Pair && form.getType() != Datum_Type::D_NIL)
                    return false;
                const Sequence pattern_sequence = split_sequence(pattern);
                const Sequence form_sequence = split_sequence(form);
                return matches_sequence(pattern_sequence, form_sequence, 0, 0, bindings,
                                        variables, literals);
            }

            return datum_equal(pattern, form);
        }

        std::set<std::string> collect_variables(const Datum& pattern,
                                                const std::set<std::string>& literals)
        {
            std::set<std::string> variables;
            std::function<void(const Datum&)> walk = [&](const Datum& datum) {
                if (datum.getType() == Datum_Type::D_Symbol) {
                    const std::string name = symbol_text(datum);
                    if (name == "_" || name == "...") return;
                    if (literals.count(name)) return;
                    variables.insert(name);
                    return;
                }
                if (datum.getType() == Datum_Type::D_Pair) {
                    const Sequence sequence = split_sequence(datum);
                    for (const auto& element : sequence.elements) walk(element);
                    if (sequence.dotted) walk(sequence.tail);
                }
            };
            walk(pattern);
            return variables;
        }

        // ---------------------------------------------------------- templates --

        bool is_keyword(const std::string& name)
        {
            static const std::set<std::string> keywords = {
                "quote", "if", "begin", "define", "set!", "lambda", "let", "letrec",
                "cond", "and", "or", "else", "=>", "define-syntax", "syntax-rules",
                "unquote", "unquote-splicing", "quasiquote", "..."};
            return keywords.count(name) != 0;
        }

        int repetition_count(const Datum& templ, const Bindings& bindings,
                             const std::set<std::string>& variables,
                             const std::vector<int>& indices)
        {
            std::vector<int> counts;
            std::function<void(const Datum&)> walk = [&](const Datum& datum) {
                if (datum.getType() == Datum_Type::D_Symbol) {
                    const std::string name = symbol_text(datum);
                    if (!variables.count(name)) return;
                    const auto found = bindings.find(name);
                    if (found == bindings.end()) return;
                    const Binding* current = &found->second;
                    for (const int index : indices) {
                        if (!current->sequence ||
                            index >= static_cast<int>(current->items.size()))
                            return;
                        current = &current->items[static_cast<std::size_t>(index)];
                    }
                    if (current->sequence)
                        counts.push_back(static_cast<int>(current->items.size()));
                    return;
                }
                if (datum.getType() == Datum_Type::D_Pair) {
                    const Sequence sequence = split_sequence(datum);
                    for (const auto& element : sequence.elements) walk(element);
                    if (sequence.dotted) walk(sequence.tail);
                }
            };
            walk(templ);
            if (counts.empty())
                bad("template ellipsis has no pattern variable to repeat");
            for (const int count : counts)
                if (count != counts[0]) bad("template ellipsis repeats at inconsistent lengths");
            return counts[0];
        }

        Datum instantiate(const Datum& templ, const Bindings& bindings,
                          const std::set<std::string>& variables,
                          const std::vector<int>& indices,
                          std::map<std::string, std::string>& renames,
                          std::vector<std::pair<std::string, std::string>>& aliases,
                          const std::string& self,
                          const std::unordered_map<std::string, Macro>& defined_macros,
                          long long& counter, int depth)
        {
            if (depth > 400) bad("macro expansion is too deep");

            if (templ.getType() == Datum_Type::D_Symbol) {
                const std::string name = symbol_text(templ);
                if (variables.count(name)) {
                    const auto found = bindings.find(name);
                    if (found == bindings.end())
                        bad("pattern variable " + name + " is not bound");
                    const Binding* current = &found->second;
                    for (const int index : indices) {
                        if (!current->sequence ||
                            index >= static_cast<int>(current->items.size()))
                            bad("pattern variable " + name +
                                " is used at the wrong ellipsis depth");
                        current = &current->items[static_cast<std::size_t>(index)];
                    }
                    if (current->sequence)
                        bad("pattern variable " + name + " needs more ellipses in the template");
                    return current->value;
                }
                if (is_keyword(name)) return templ;
                // A macro may refer to itself or to another macro to expand recursively;
                // keep those names so the expander recognises the next macro use.
                if (name == self || defined_macros.count(name)) return templ;
                const auto renamed = renames.find(name);
                if (renamed != renames.end()) return make_symbol(renamed->second);
                const std::string fresh = name + "#" + std::to_string(++counter);
                renames[name] = fresh;
                aliases.emplace_back(fresh, name);
                return make_symbol(fresh);
            }

            if (templ.getType() == Datum_Type::D_Pair) {
                const Sequence sequence = split_sequence(templ);
                std::vector<Datum> result;
                for (std::size_t i = 0; i < sequence.elements.size();) {
                    if (i + 1 < sequence.elements.size() && is_ellipsis(sequence.elements[i + 1])) {
                        const int count = repetition_count(sequence.elements[i], bindings,
                                                           variables, indices);
                        for (int repeat = 0; repeat < count; ++repeat) {
                            std::vector<int> next = indices;
                            next.push_back(repeat);
                            result.push_back(instantiate(sequence.elements[i], bindings,
                                                         variables, next, renames, aliases, self,
                                                         defined_macros, counter, depth + 1));
                        }
                        i += 2;
                    } else {
                        result.push_back(instantiate(sequence.elements[i], bindings, variables,
                                                     indices, renames, aliases, self,
                                                     defined_macros, counter, depth + 1));
                        ++i;
                    }
                }
                Datum tail = sequence.dotted
                                 ? instantiate(sequence.tail, bindings, variables, indices,
                                               renames, aliases, self, defined_macros, counter,
                                               depth + 1)
                                 : make_nil();
                return rebuild(result, tail);
            }

            return templ;
        }

        // --------------------------------------------------------- the context --

        struct Context {
            std::unordered_map<std::string, Macro>& macros;
            std::vector<std::pair<std::string, std::string>>& aliases;
            long long& counter;
        };

        Datum expand_form(Context& context, const Datum& datum, int depth);

        Datum fresh_name(Context& context, const std::string& hint)
        {
            return make_symbol(hint + "#" + std::to_string(++context.counter));
        }

        Datum expand_macro(Context& context, const Macro& macro, const Datum& form)
        {
            std::set<std::string> literals(macro.literals.begin(), macro.literals.end());
            literals.insert(macro.name);
            for (const auto& rule : macro.rules) {
                Bindings bindings;
                const std::set<std::string> variables = collect_variables(rule.pattern, literals);
                if (!matches(rule.pattern, form, bindings, variables, literals)) continue;
                std::map<std::string, std::string> renames;
                return instantiate(rule.templ, bindings, variables, {}, renames, context.aliases,
                                   macro.name, context.macros, context.counter, 0);
            }
            bad("no syntax rule matches " + macro.name);
        }

        Datum expand_let(Context& context, const Datum& datum)
        {
            const Sequence form = split_sequence(datum);
            if (form.elements.size() < 3) bad("let needs bindings and a body");
            const Sequence bindings = split_sequence(form.elements[1]);
            if (bindings.dotted) bad("let: malformed binding list");

            std::vector<Datum> names;
            std::vector<Datum> initializers;
            for (const auto& binding : bindings.elements) {
                const Sequence entry = split_sequence(binding);
                if (entry.dotted || entry.elements.size() != 2)
                    bad("let: each binding must be (name value)");
                if (entry.elements[0].getType() != Datum_Type::D_Symbol)
                    bad("let: a binding name must be a symbol");
                names.push_back(entry.elements[0]);
                initializers.push_back(entry.elements[1]);
            }

            std::vector<Datum> lambda;
            lambda.push_back(make_symbol("lambda"));
            lambda.push_back(make_list(names));
            for (std::size_t i = 2; i < form.elements.size(); ++i)
                lambda.push_back(form.elements[i]);

            std::vector<Datum> call;
            call.push_back(make_list(lambda));
            for (const auto& initializer : initializers) call.push_back(initializer);
            (void)context;
            return make_list(call);
        }

        Datum expand_letrec(Context& context, const Datum& datum)
        {
            const Sequence form = split_sequence(datum);
            if (form.elements.size() < 3) bad("letrec needs bindings and a body");
            const Sequence bindings = split_sequence(form.elements[1]);
            if (bindings.dotted) bad("letrec: malformed binding list");

            std::vector<Datum> names;
            std::vector<Datum> initializers;
            for (const auto& binding : bindings.elements) {
                const Sequence entry = split_sequence(binding);
                if (entry.dotted || entry.elements.size() != 2)
                    bad("letrec: each binding must be (name value)");
                if (entry.elements[0].getType() != Datum_Type::D_Symbol)
                    bad("letrec: a binding name must be a symbol");
                names.push_back(entry.elements[0]);
                initializers.push_back(entry.elements[1]);
            }

            // (let ((n1 #f) (n2 #f)) (set! n1 init1) ... body ...)
            std::vector<Datum> placeholders;
            for (const auto& name : names)
                placeholders.push_back(make_list({name, make_boolean(false)}));

            std::vector<Datum> body;
            for (std::size_t i = 0; i < names.size(); ++i)
                body.push_back(make_list({make_symbol("set!"), names[i], initializers[i]}));
            for (std::size_t i = 2; i < form.elements.size(); ++i)
                body.push_back(form.elements[i]);

            std::vector<Datum> let;
            let.push_back(make_symbol("let"));
            let.push_back(make_list(placeholders));
            for (const auto& expression : body) let.push_back(expression);
            (void)context;
            return make_list(let);
        }

        Datum make_cond_clause(Context& context, const std::vector<Datum>& clauses);

        Datum expand_cond(Context& context, const Datum& datum)
        {
            const Sequence form = split_sequence(datum);
            std::vector<Datum> clauses(form.elements.begin() + 1, form.elements.end());
            return make_cond_clause(context, clauses);
        }
        Datum make_cond_clause(Context& context, const std::vector<Datum>& clauses)
        {
            if (clauses.empty())
                return make_list({make_symbol("if"), make_boolean(false), make_boolean(false)});

            const Sequence clause = split_sequence(clauses[0]);
            if (clause.dotted || clause.elements.empty())
                bad("cond: malformed clause");
            const Datum test = clause.elements[0];

            std::vector<Datum> remaining;
            remaining.push_back(make_symbol("cond"));
            for (std::size_t i = 1; i < clauses.size(); ++i) remaining.push_back(clauses[i]);
            const Datum rest = make_list(remaining);

            if (is_named(test, "else")) {
                if (clauses.size() != 1) bad("cond: else must be the last clause");
                if (clause.elements.size() < 2) bad("cond: else needs at least one expression");
                std::vector<Datum> body;
                body.push_back(make_symbol("begin"));
                for (std::size_t i = 1; i < clause.elements.size(); ++i)
                    body.push_back(clause.elements[i]);
                return make_list(body);
            }

            if (clause.elements.size() == 1) {
                // test-only clause: evaluate the test once and return its value.
                const Datum temporary = fresh_name(context, "tmp");
                return make_list(
                    {make_symbol("let"),
                     make_list({make_list({temporary, test})}),
                     make_list({make_symbol("if"), temporary, temporary, rest})});
            }

            if (clause.elements.size() == 3 && is_named(clause.elements[1], "=>")) {
                const Datum temporary = fresh_name(context, "tmp");
                const Datum receiver = clause.elements[2];
                return make_list(
                    {make_symbol("let"),
                     make_list({make_list({temporary, test})}),
                     make_list({make_symbol("if"), temporary,
                                make_list({receiver, temporary}), rest})});
            }

            std::vector<Datum> body;
            body.push_back(make_symbol("begin"));
            for (std::size_t i = 1; i < clause.elements.size(); ++i)
                body.push_back(clause.elements[i]);
            return make_list({make_symbol("if"), test, make_list(body), rest});
        }

        Datum expand_and(Context& context, const Datum& datum)
        {
            const Sequence form = split_sequence(datum);
            (void)context;
            if (form.elements.size() == 1) return make_boolean(true);
            if (form.elements.size() == 2) return form.elements[1];
            std::vector<Datum> rest;
            rest.push_back(make_symbol("and"));
            for (std::size_t i = 2; i < form.elements.size(); ++i) rest.push_back(form.elements[i]);
            return make_list({make_symbol("if"), form.elements[1], make_list(rest),
                              make_boolean(false)});
        }

        Datum expand_or(Context& context, const Datum& datum)
        {
            const Sequence form = split_sequence(datum);
            if (form.elements.size() == 1) return make_boolean(false);
            if (form.elements.size() == 2) return form.elements[1];
            std::vector<Datum> rest;
            rest.push_back(make_symbol("or"));
            for (std::size_t i = 2; i < form.elements.size(); ++i) rest.push_back(form.elements[i]);
            const Datum temporary = fresh_name(context, "tmp");
            return make_list({make_symbol("let"),
                              make_list({make_list({temporary, form.elements[1]})}),
                              make_list({make_symbol("if"), temporary, temporary,
                                         make_list(rest)})});
        }

        /** Expand one datum until it only contains core forms. */
        Datum expand_form(Context& context, const Datum& datum, int depth)
        {
            if (depth > 500) bad("expression expands too deeply");

            if (datum.getType() != Datum_Type::D_Pair) return datum;

            const Datum head = car_of(datum);
            if (head.getType() == Datum_Type::D_Symbol) {
                const std::string name = symbol_text(head);

                const auto macro = context.macros.find(name);
                if (macro != context.macros.end())
                    return expand_form(context, expand_macro(context, macro->second, datum),
                                       depth + 1);

                if (name == "quote") return datum;
                if (name == "let") return expand_form(context, expand_let(context, datum), depth + 1);
                if (name == "letrec")
                    return expand_form(context, expand_letrec(context, datum), depth + 1);
                if (name == "cond")
                    return expand_form(context, expand_cond(context, datum), depth + 1);
                if (name == "and")
                    return expand_form(context, expand_and(context, datum), depth + 1);
                if (name == "or")
                    return expand_form(context, expand_or(context, datum), depth + 1);
                if (name == "define-syntax")
                    bad("define-syntax is only allowed at the top level");

                const Sequence form = split_sequence(datum);

                // Never expand the parameter list of a lambda or the target of a define:
                // (define (f x) ...) is not a call to f.
                if (name == "lambda" || name == "define") {
                    std::vector<Datum> result;
                    const std::size_t first_body = 2;   // skip the keyword and the header
                    for (std::size_t i = 0; i < form.elements.size() && i < first_body; ++i)
                        result.push_back(form.elements[i]);
                    for (std::size_t i = first_body; i < form.elements.size(); ++i)
                        result.push_back(expand_form(context, form.elements[i], depth + 1));
                    return rebuild(result, form.dotted ? form.tail : make_nil());
                }
            }

            const Sequence form = split_sequence(datum);
            std::vector<Datum> result;
            result.reserve(form.elements.size());
            for (const auto& element : form.elements)
                result.push_back(expand_form(context, element, depth + 1));
            const Datum tail = form.dotted ? expand_form(context, form.tail, depth + 1)
                                           : make_nil();
            return rebuild(result, tail);
        }

        Macro parse_macro(const Datum& datum)
        {
            const Sequence form = split_sequence(datum);
            if (form.dotted || form.elements.size() != 3)
                bad("define-syntax needs a name and a syntax-rules form");
            if (form.elements[1].getType() != Datum_Type::D_Symbol)
                bad("define-syntax: the macro name must be a symbol");

            Macro macro;
            macro.name = symbol_text(form.elements[1]);

            const Sequence specification = split_sequence(form.elements[2]);
            if (specification.dotted || specification.elements.size() < 3 ||
                !is_named(specification.elements[0], "syntax-rules"))
                bad("define-syntax: expected (syntax-rules (literals) (pattern template) ...)");

            const Sequence literals = split_sequence(specification.elements[1]);
            if (literals.dotted) bad("syntax-rules: malformed literal list");
            for (const auto& literal : literals.elements) {
                if (literal.getType() != Datum_Type::D_Symbol)
                    bad("syntax-rules: literals must be identifiers");
                macro.literals.push_back(symbol_text(literal));
            }

            for (std::size_t i = 2; i < specification.elements.size(); ++i) {
                const Sequence rule = split_sequence(specification.elements[i]);
                if (rule.dotted || rule.elements.size() != 2)
                    bad("syntax-rules: each rule must be (pattern template)");
                if (rule.elements[0].getType() != Datum_Type::D_Pair)
                    bad("syntax-rules: a pattern must be a list");
                if (!is_named(car_of(rule.elements[0]), macro.name))
                    bad("syntax-rules: a pattern must start with the macro name");
                macro.rules.push_back(Rule{rule.elements[0], rule.elements[1]});
            }
            return macro;
        }
    }

    struct Expander::Impl {
        std::unordered_map<std::string, Macro> macros;
        std::vector<std::pair<std::string, std::string>> aliases;
        bool definition_section_open = true;
        long long counter = 0;
    };

    Expander::Expander() : impl_(std::make_unique<Impl>()) {}
    Expander::~Expander() = default;
    Expander::Expander(Expander&&) noexcept = default;
    Expander& Expander::operator=(Expander&&) noexcept = default;

    std::optional<Datum_Utility::Datum>
    Expander::expand_top_level(const Datum_Utility::Datum& datum)
    {
        if (datum.getType() == Datum_Type::D_Pair && is_named(car_of(datum), "define-syntax")) {
            if (!impl_->definition_section_open)
                bad("macro definitions must appear before the first expression");
            Macro macro = parse_macro(datum);
            impl_->macros[macro.name] = std::move(macro);
            return std::nullopt;
        }

        impl_->definition_section_open = false;
        Context context{impl_->macros, impl_->aliases, impl_->counter};
        return expand_form(context, datum, 0);
    }

    void Expander::register_aliases(Frame::CompileEnv& environment) const
    {
        for (const auto& alias : impl_->aliases)
            environment.add_alias(alias.first, alias.second);
    }
}
