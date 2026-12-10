#ifndef SCHEME_PRO_DATUM_UTIL_H
#define SCHEME_PRO_DATUM_UTIL_H

#include "Datum.h"

#include <string>
#include <utility>
#include <vector>

namespace Datum_Utility
{
    inline Datum make_boolean(bool value) { return Datum(new BooleanDatum(value)); }
    inline Datum make_integer(int value) { return Datum(new IntegerDatum(value)); }
    inline Datum make_character(char value) { return Datum(new CharacterDatum(value)); }
    inline Datum make_string(std::string value) { return Datum(new StringDatum(std::move(value))); }
    inline Datum make_symbol(std::string value) { return Datum(new SymbolDatum(std::move(value))); }
    inline Datum make_void() { return Datum(new VoidDatum()); }
    inline Datum make_nil() { return NilAccessor::nil_datum(); }

    inline Datum make_pair(const Datum& first, const Datum& second)
    {
        return Datum(new PairDatum(std::make_pair(first, second)));
    }

    inline bool is_nil(const Datum& value) { return value.getType() == Datum_Type::D_NIL; }
    inline bool is_pair(const Datum& value) { return value.getType() == Datum_Type::D_Pair; }
    inline bool is_symbol(const Datum& value) { return value.getType() == Datum_Type::D_Symbol; }

    inline const std::string& symbol_text(const Datum& value)
    {
        return std::static_pointer_cast<SymbolDatum>(value.base)->value;
    }

    inline Datum car_of(const Datum& value)
    {
        return std::static_pointer_cast<PairDatum>(value.base)->value.first;
    }

    inline Datum cdr_of(const Datum& value)
    {
        return std::static_pointer_cast<PairDatum>(value.base)->value.second;
    }

    inline Datum make_list(const std::vector<Datum>& items)
    {
        Datum result = make_nil();
        for (auto it = items.rbegin(); it != items.rend(); ++it)
            result = make_pair(*it, result);
        return result;
    }

    /** Build ((car . cdr) ...) ending with tail. */
    inline Datum make_list_with_tail(const std::vector<Datum>& items, const Datum& tail)
    {
        Datum result = tail;
        for (auto it = items.rbegin(); it != items.rend(); ++it)
            result = make_pair(*it, result);
        return result;
    }

    /** Collect the spine of a proper list; returns false when the tail is not (). */
    inline bool list_to_vector(const Datum& value, std::vector<Datum>& out)
    {
        Datum current = value;
        while (is_pair(current)) {
            out.push_back(car_of(current));
            current = cdr_of(current);
        }
        return is_nil(current);
    }

    inline bool is_true(const Datum& value)
    {
        if (value.getType() != Datum_Type::D_Boolean) return true;
        return std::static_pointer_cast<BooleanDatum>(value.base)->value;
    }

    inline bool is_number(const Datum& value)
    {
        return value.getType() == Datum_Type::D_Integer || value.getType() == Datum_Type::D_Rational;
    }

    inline bool number_to_fraction(const Datum& value, long long& numerator, long long& denominator)
    {
        if (value.getType() == Datum_Type::D_Integer) {
            numerator = std::static_pointer_cast<IntegerDatum>(value.base)->value;
            denominator = 1;
            return true;
        }
        if (value.getType() == Datum_Type::D_Rational) {
            const auto fraction = std::static_pointer_cast<RationalNumberDatum>(value.base)->value;
            numerator = fraction.first;
            denominator = fraction.second;
            if (denominator < 0) {
                numerator = -numerator;
                denominator = -denominator;
            }
            return true;
        }
        return false;
    }

    inline bool number_equal(const Datum& a, const Datum& b)
    {
        long long an = 0, ad = 1, bn = 0, bd = 1;
        if (!number_to_fraction(a, an, ad) || !number_to_fraction(b, bn, bd)) return false;
        return an * bd == bn * ad;
    }

    inline bool datum_equal(const Datum& a, const Datum& b)
    {
        if (a.base.get() == b.base.get()) return true;
        if (is_number(a) && is_number(b)) return number_equal(a, b);
        if (a.getType() != b.getType()) return false;
        switch (a.getType()) {
            case Datum_Type::D_Boolean:
                return std::static_pointer_cast<BooleanDatum>(a.base)->value ==
                       std::static_pointer_cast<BooleanDatum>(b.base)->value;
            case Datum_Type::D_Character:
                return std::static_pointer_cast<CharacterDatum>(a.base)->value ==
                       std::static_pointer_cast<CharacterDatum>(b.base)->value;
            case Datum_Type::D_String:
                return std::static_pointer_cast<StringDatum>(a.base)->value ==
                       std::static_pointer_cast<StringDatum>(b.base)->value;
            case Datum_Type::D_Symbol:
                return std::static_pointer_cast<SymbolDatum>(a.base)->value ==
                       std::static_pointer_cast<SymbolDatum>(b.base)->value;
            case Datum_Type::D_Pair:
                return datum_equal(car_of(a), car_of(b)) && datum_equal(cdr_of(a), cdr_of(b));
            case Datum_Type::D_NIL:
                return true;
            default:
                return false;
        }
    }
}

#endif //SCHEME_PRO_DATUM_UTIL_H
