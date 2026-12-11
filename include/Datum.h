#ifndef SCHEME_PRO_DATUM_H
#define SCHEME_PRO_DATUM_H

#include<iostream>
#include<memory>
#include<string>
#include<vector>

namespace Datum_Utility{
    //成员为token的类型
    enum class Datum_Type{
        D_Boolean,
        D_Integer,
        D_Rational,
        D_Character,
        D_String,
        D_Symbol,
        D_Pair,
        D_NIL,
        D_Primitive,//可直接由c++实现
        D_Closure,//闭包：自定义的函数+当时的环境
        D_Void//无意义的返回值
    };
    //各个token类型的封装的基类
    class DatumBase{
        public:
            Datum_Type type;//token类型
            virtual void write(std::ostream& out) const;
            //本类指针delete时允许调用其对应的子类的析构函数
            virtual ~DatumBase()=default;
            //返回token类型
            [[nodiscard]]Datum_Type getType() const{
                return type;
            }
        protected:
            //DatumBase的构造函数，根据token类型type_构造
            DatumBase(Datum_Type type_):type(type_){}
    };
    //一个token的封装    
    class Datum{
        public:
            std::shared_ptr<DatumBase> base;//指向对应的token类型的封装
            Datum(DatumBase*);
            explicit Datum(std::shared_ptr<DatumBase>);
            Datum* operator->();
            Datum& operator*();
            Datum* get();
            [[nodiscard]]Datum_Type getType() const;
            //Datum的默认构造函数，使用前必须赋值，否则成员base为空指针
            Datum()=default;
    };
    //一个类模板，用以高效创建所有token类型的封装类
    template<typename T,Datum_Type D> struct DatumTemplate:DatumBase{
        public:
            T value;//token内容
            //覆写基类
            void write(std::ostream&) const override;
            //DatumTemplate的构造函数，根据token类型D、token内容val构造
            DatumTemplate(T val):DatumBase(D),value(val){};
    };
    //利用类模板高效创建所有token类型的封装类
    using BooleanDatum=DatumTemplate<bool,Datum_Type::D_Boolean>;
    using CharacterDatum=DatumTemplate<char,Datum_Type::D_Character>;
    using StringDatum=DatumTemplate<std::string,Datum_Type::D_String>;
    using SymbolDatum=DatumTemplate<std::string,Datum_Type::D_Symbol>;
    using IntegerDatum=DatumTemplate<int,Datum_Type::D_Integer>;
    using RationalNumberDatum=DatumTemplate<std::pair<int,int>,Datum_Type::D_Rational>;
    using PairDatum=DatumTemplate<std::pair<Datum,Datum>,Datum_Type::D_Pair>;
    struct VoidDatum:DatumBase{
        public:
            void write(std::ostream&) const override;
            //VoidDatum的构造函数
            VoidDatum():DatumBase(Datum_Type::D_Void){};
    };
    struct NilDatum:DatumBase{
        public:
            void write(std::ostream& out) const override;
            //Nil代表空，是唯一的存在，因此要删除拷贝构造和移动构造函数
            NilDatum(const NilDatum&)=delete;
            NilDatum& operator=(const NilDatum&)=delete;
        private:
            //NilDatum的构造函数，private防止外部构造它打破唯一性
            NilDatum():DatumBase(Datum_Type::D_NIL){}
            //只允许NilAccessor调用NilDatum的构造函数，保证唯一性
            friend struct NilAccessor;
    };
    struct NilAccessor{
        //返回全场唯一真Nil的引用
        //static保证全场均可直接调用，const保证不修改
        static const Datum& nil_datum(){
            /*
            T x=[]{<函数体>};//lambda表达式，相当于临时定义了一个函数
            T x=[]{<函数体>}();//()表示立即调用临时定义的函数，并用它的返回值将x初始化
            */
            static const Datum the_nil=[]{
                static const NilDatum the_obj;//全场唯一真Nil，static保证其活到最后
                /*
                sharedptr(指针,删除器);//正常构造智慧指针，且删除时调用删除器而非默认程序
                [](DatumBase*){};//指向对象为static静态周期而非new，无需sharedptr通过delete释放，因此
                                 //删除器什么都不干
                */
                return Datum(std::shared_ptr<DatumBase>(((DatumBase*)&the_obj),[](DatumBase*){}));
            }();
            return the_nil;
        }
    };
}

#endif //SCHEME_PRO_DATUM_H