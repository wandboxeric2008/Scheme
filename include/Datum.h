#ifndef SCHEME_PRO_DATUM_H
#define SCHEME_PRO_DATUM_H

#include<iostream>
#include<memory>
#include<string>
#include<vector>

namespace Datum_Utility{
    enum class Datum_Type{
        D_Boolean,//bool
        D_Integer,//int
        D_Rational,//有理数
        D_Character,//字符
        D_String,//string
        D_Symbol,//符号
        D_Pair,//pair
        D_NIL,//空表
        // D_vector,
        D_Primitive,
        D_Closure,
        D_Void,
    };
    class DatumBase{
    public:
        Datum_Type type;
        virtual ~DatumBase() = default;
        virtual void write(std::ostream& out) const ;
        [[nodiscard]]Datum_Type getType() const {return type;}
    protected:
        DatumBase(Datum_Type type): type(type) {}
    };
    class Datum{
    public:
        std::shared_ptr<DatumBase> base;
        //占位用的空构造，只给栈上的数组留位置
        //这样构造出来的Datum是空的，使用前必须赋值，否则base是空指针
        Datum()=default;
        Datum(DatumBase *);
        explicit Datum(std::shared_ptr<DatumBase>);
        Datum* operator->();
        Datum& operator*();
        Datum* get();
        [[nodiscard]]Datum_Type getType() const;
    };
    template<typename T,Datum_Type D>
    struct DatumTemplate:DatumBase{
        T value;
        DatumTemplate(T val):DatumBase(D),value(val){};
        void write(std::ostream&) const override;
    };
    using BooleanDatum = DatumTemplate<bool,Datum_Type::D_Boolean>;
    using CharacterDatum = DatumTemplate<char,Datum_Type::D_Character>;
    using StringDatum = DatumTemplate<std::string,Datum_Type::D_String>;
    using SymbolDatum = DatumTemplate<std::string,Datum_Type::D_Symbol>;
    using IntegerDatum = DatumTemplate<int,Datum_Type::D_Integer>;
    // using InexactNumberDatum = DatumTemplate<double,Datum_Type::D_Number>;
    using RationalNumberDatum = DatumTemplate<std::pair<int,int>,Datum_Type::D_Rational>;
    using PairDatum = DatumTemplate<std::pair<Datum,Datum>,Datum_Type::D_Pair>;

    struct VoidDatum:DatumBase
    {
        VoidDatum():DatumBase(Datum_Type::D_Void){};
        void write(std::ostream&) const override;
    };
    // using VectorDatum = DatumTemplate<std::vector<Datum>,Datum_Type::D_vector>;

    struct NilDatum : DatumBase {
        NilDatum(const NilDatum&) = delete;
        NilDatum& operator=(const NilDatum&) = delete;

        void write(std::ostream& out) const override;

    private:
        NilDatum() : DatumBase(Datum_Type::D_NIL) {}
        friend struct NilAccessor;
    };

    struct NilAccessor {
        static const Datum& nil_datum() {
            static const Datum the_nil = [] {
                static const NilDatum the_obj;
                return Datum(std::shared_ptr<DatumBase>(
                    const_cast<DatumBase*>(static_cast<const DatumBase*>(&the_obj)),
                    [](DatumBase*) {}
                ));
            }();
            return the_nil;
        }
    };
}
#endif //SCHEME_PRO_DATUM_H
